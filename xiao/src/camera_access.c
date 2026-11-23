#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "camera_access.h"
#include "app.h"
static SemaphoreHandle_t camera_lock;
bool camera_access_init(void)
{
    camera_lock=xSemaphoreCreateMutex();return camera_lock!=NULL;
}
camera_fb_t *camera_frame_take(uint32_t wait_ms)
{
    if(camera_lock==NULL || xSemaphoreTake(camera_lock,pdMS_TO_TICKS(wait_ms))!=pdTRUE) return NULL;
    camera_fb_t *fb=esp_camera_fb_get();
    if(fb==NULL) xSemaphoreGive(camera_lock);
    return fb;
}
void camera_frame_put(camera_fb_t *fb)
{
    if(fb) { esp_camera_fb_return(fb);xSemaphoreGive(camera_lock); }
}
bool camera_snapshot(uint8_t *out,size_t capacity,size_t *length)
{
    *length=0U;
    if(!out || !camera_lock || !camera_ok) return false;
    int64_t after=esp_timer_get_time();
    for(unsigned tries=0;tries<5U;tries++) {
        camera_fb_t *fb=camera_frame_take(400U);
        if(!fb) return false;
        int64_t stamp=(int64_t)fb->timestamp.tv_sec*1000000LL+fb->timestamp.tv_usec;
        bool fresh=stamp>=after;
        bool ok=fresh && fb->format==PIXFORMAT_JPEG && fb->len<=capacity;
        if(ok) { memcpy(out,fb->buf,fb->len);*length=fb->len; }
        camera_frame_put(fb);
        if(fresh) return ok;
    }
    return false;
}
