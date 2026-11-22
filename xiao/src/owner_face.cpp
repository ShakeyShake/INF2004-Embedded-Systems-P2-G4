/* Library boundary, like person_model.cpp. ESP-DL owns floating point internally.
 * Owner identity is optional and never used as a security/authentication boundary.
 *
 * Two tasks (Belle, FR10): vision_task only runs the face detector, so it can
 * send PRESENCE every second. Enrolment and recognition (the slow part, which
 * pushed a vision cycle to about 1.3 s) run in owner_task, at a lower
 * priority, on a private copy of the newest frame. A frame that arrives while
 * owner_task is still busy is not queued; it simply gets the next one.
 */
#include <atomic>
#include <cstdio>
#include <cstring>
#include <list>
#include <new>
#include <string>
#include <sys/stat.h>
#include "human_face_detect.hpp"
#include "human_face_recognition.hpp"
#include "esp_spiffs.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "owner_face.h"
#include "lockina_progress.h"

#define OWNER_TASK_PRIORITY 1      /* below vision_task (2) */
#define OWNER_STACK         12288
#define OWNER_TICK_MS       200U   /* commands and the enrolment timeout */
#define OWNER_MAX_PIXELS    (320U * 240U)  /* vision frame, VGA at 1/2 */

static HumanFaceDetect *detector;           /* vision_task only */
static HumanFaceRecognizer *active,*candidate;  /* owner_task only */
static SemaphoreHandle_t state_lock;
static QueueHandle_t commands;
static owner_face_state_t state={LL_OWNER_UNKNOWN,0,false};
static nvs_handle_t metadata;
static uint8_t bank;
static int64_t deadline,status_hold_until;
static unsigned hits;
static bool ready;
/* Hand-over from vision_task to owner_task. vision_task writes the job only
 * while job_busy is false; owner_task reads it only while it is true.
 */
static uint16_t *job_pixels;                /* PSRAM, OWNER_MAX_PIXELS */
static uint16_t job_width,job_height;
static std::list<dl::detect::result_t> job_faces;
static std::atomic<bool> job_busy{false};
static SemaphoreHandle_t job_ready;
static void owner_task(void *arg);
static std::string bank_path(unsigned b) { return b==0 ? "/faces/owner0.bin" : "/faces/owner1.bin"; }
static void publish(uint8_t status,uint8_t samples,bool enrolled)
{
    if(state_lock && xSemaphoreTake(state_lock,portMAX_DELAY)==pdTRUE) {
        state={status,samples,enrolled};xSemaphoreGive(state_lock);
    }
}
extern "C" owner_face_state_t owner_face_state(void)
{
    owner_face_state_t result={LL_OWNER_UNKNOWN,0,false};
    if(state_lock && xSemaphoreTake(state_lock,0)==pdTRUE) {
        result=state;xSemaphoreGive(state_lock);
    }
    return result;
}
extern "C" bool owner_face_request(uint8_t command)
{
    return commands && xQueueSend(commands,&command,0)==pdTRUE;
}
extern "C" bool owner_face_init(void)
{
    state_lock=xSemaphoreCreateMutex();commands=xQueueCreate(4,sizeof(uint8_t));
    if(!state_lock || !commands) return false;
    esp_vfs_spiffs_conf_t config={};config.base_path="/faces";config.partition_label="faces";
    config.max_files=5;config.format_if_mount_failed=false;
    esp_err_t mounted=esp_vfs_spiffs_register(&config);
    if(mounted!=ESP_OK) {
        /* Initial partition is blank. Only format if no committed owner exists. */
        nvs_handle_t n;uint8_t known=0;
        bool existing=nvs_open("lockina_owner",NVS_READONLY,&n)==ESP_OK;
        if(existing) { existing=nvs_get_u8(n,"committed",&known)==ESP_OK && known==1U;nvs_close(n); }
        if(existing || esp_spiffs_format("faces")!=ESP_OK || esp_vfs_spiffs_register(&config)!=ESP_OK) {
            publish(LL_OWNER_UNAVAILABLE,0,false);return false;
        }
    }
    if(nvs_open("lockina_owner",NVS_READWRITE,&metadata)!=ESP_OK) { publish(LL_OWNER_UNAVAILABLE,0,false);return false; }
    (void)nvs_get_u8(metadata,"bank",&bank);bank=bank ? 1U : 0U;
    if(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)<3U*1024U*1024U) {
        publish(LL_OWNER_UNAVAILABLE,0,false);puts("IDENTITY: insufficient PSRAM, generic greeting enabled");return false;
    }
    detector=new(std::nothrow) HumanFaceDetect(HumanFaceDetect::MSRMNP_S8_V1,false);
    active=new(std::nothrow) HumanFaceRecognizer(bank_path(bank),HumanFaceFeat::MFN_S8_V1,false);
    job_pixels=static_cast<uint16_t *>(heap_caps_malloc(OWNER_MAX_PIXELS*2U,MALLOC_CAP_SPIRAM));
    job_ready=xSemaphoreCreateBinary();
    ready=detector && active && job_pixels && job_ready;
    /* Same core as vision_task, so it only uses the time between cycles. */
    if(ready && xTaskCreatePinnedToCore(owner_task,"owner",OWNER_STACK,nullptr,
                                        OWNER_TASK_PRIORITY,nullptr,1)!=pdPASS) ready=false;
    bool enrolled=ready && active->get_num_feats()>=5;
    publish(ready ? (enrolled ? LL_OWNER_OTHER : LL_OWNER_NONE) : LL_OWNER_UNAVAILABLE,0,enrolled);
    return ready;
}
static void cancel_enrol(void)
{
    delete candidate;candidate=nullptr;deadline=0;status_hold_until=esp_timer_get_time()+5000000LL;
    publish(LL_OWNER_RETRY,0,active && active->get_num_feats()>=5);
}
/* Enrolment commands from the Pico and the enrolment timeout (owner_task). */
static void owner_tick(void)
{
    uint8_t command;
    if(commands && xQueueReceive(commands,&command,0)==pdTRUE) {
        if(command==LL_FACE_CANCEL && candidate) cancel_enrol();
        if(command==LL_FACE_ENROL) {
            if(!ready) { publish(LL_OWNER_UNAVAILABLE,0,false);return; }
            delete candidate;candidate=nullptr;
            std::string path=bank_path(1U-bank);
            std::remove(path.c_str());
            candidate=new(std::nothrow) HumanFaceRecognizer(path,HumanFaceFeat::MFN_S8_V1,false);
            if(!candidate) { cancel_enrol();return; }
            deadline=esp_timer_get_time()+20000000LL;status_hold_until=0;hits=0;
            publish(LL_OWNER_ENROLLING,0,active->get_num_feats()>=5);
        }
    }
    if(candidate && esp_timer_get_time()>=deadline) cancel_enrol();
}
/* Enrolment or recognition on one frame (owner_task). Unchanged from the
 * single-task version, apart from running here.
 */
static void identify(dl::image::img_t &image,std::list<dl::detect::result_t> &faces)
{
    if(candidate) {
        if(faces.size()!=1U) return;
        /* Subsequent samples must match the first sample, not a different person. */
        if(candidate->get_num_feats()>0 && candidate->recognize(image,faces).empty()) return;
        if(candidate->enroll(image,faces)!=ESP_OK) { cancel_enrol();return; }
        unsigned samples=(unsigned)candidate->get_num_feats();
        publish(LL_OWNER_ENROLLING,(uint8_t)samples,active->get_num_feats()>=5);
        if(samples>=5U) {
            uint8_t next=(uint8_t)(1U-bank);
            /* Commit bank pointer after five durable samples. Old bank survives failure. */
            bool ok=nvs_set_u8(metadata,"bank",next)==ESP_OK &&
                    nvs_set_u8(metadata,"committed",1U)==ESP_OK && nvs_commit(metadata)==ESP_OK;
            if(ok) {
                delete active;active=candidate;candidate=nullptr;bank=next;deadline=0;
                status_hold_until=esp_timer_get_time()+5000000LL;
                publish(LL_OWNER_SAVED,5,true);puts("IDENTITY: owner saved (five samples)");
            } else cancel_enrol();
        }
        return;
    }
    if(esp_timer_get_time()<status_hold_until) return;
    if(active->get_num_feats()<5) { publish(LL_OWNER_NONE,0,false);return; }
    if(faces.size()!=1U) { hits=0;publish(LL_OWNER_OTHER,0,true);return; }
    bool match=!active->recognize(image,faces).empty();
    hits=match ? hits+1U : 0U;
    publish(hits>=2U ? LL_OWNER_MATCH : LL_OWNER_OTHER,0,true);
}
static void owner_task(void *arg)
{
    (void)arg;
    for(;;) {
        bool got=xSemaphoreTake(job_ready,pdMS_TO_TICKS(OWNER_TICK_MS))==pdTRUE;
        owner_tick();
        if(!got) continue;
        dl::image::img_t image={};image.data=job_pixels;
        image.width=job_width;image.height=job_height;image.pix_type=dl::image::DL_IMAGE_PIX_TYPE_RGB565LE;
        identify(image,job_faces);
        job_busy.store(false);
        /* Recognition is long; let IDLE1 feed the task watchdog. */
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
/* Face detection only (vision_task): returns the face count straight away
 * and passes the frame to owner_task if it is free.
 */
extern "C" int owner_face_process(const uint16_t *pixels,uint16_t width,uint16_t height)
{
    if(!ready) return -1;
    dl::image::img_t image={};image.data=const_cast<uint16_t *>(pixels);
    image.width=width;image.height=height;image.pix_type=dl::image::DL_IMAGE_PIX_TYPE_RGB565LE;
    auto &faces=detector->run(image);
    const int face_count=(int)faces.size();
    const uint32_t pixel_count=(uint32_t)width*(uint32_t)height;
    if(!job_busy.load() && pixel_count<=OWNER_MAX_PIXELS) {
        std::memcpy(job_pixels,pixels,pixel_count*2U);
        job_width=width;job_height=height;
        job_faces=faces;
        job_busy.store(true);
        xSemaphoreGive(job_ready);
    }
    return face_count;
}
