/* Production photo alerts. Filename retained so old build instructions still work. */
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <limits.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "esp_task_wdt.h"
#include "jsmn.h"
#include "camera_access.h"
#include "telegram_alert.h"
#include "secrets.h"
#ifndef TELEGRAM_BOT_TOKEN
#define TELEGRAM_BOT_TOKEN ""
#endif
#ifndef TELEGRAM_CHAT_ID
#define TELEGRAM_CHAT_ID ""
#endif
#define PHOTO_BYTES (96U*1024U)
#define REPLY_BYTES 8192U
#define REPLY_TOKENS 512U
#define LEDGER_MAGIC 0x4C413031U
/* Limit how long an upload waits for optional clock synchronization. */
#define CLOCK_SERVER_WAIT_MS 3000U
#define CLOCK_IDLE_RETRY_US 30000000LL
#define ALERT_NETWORK_WAIT_US 20000000LL
typedef struct { uint32_t magic; ll_alert_book_t book; } receipt_store_t;
#define LEGACY_LEDGER_BYTES (offsetof(receipt_store_t, book) + offsetof(ll_alert_book_t, retired_through))
enum {
    ALERT_STAGE_CONFIG = 0,
    ALERT_STAGE_CLOCK,
    ALERT_STAGE_OPEN,
    ALERT_STAGE_RECEIPT,
    ALERT_STAGE_BODY,
    ALERT_STAGE_RESPONSE,
    ALERT_STAGE_NETWORK,
};
typedef struct {
    uint32_t episode;
    uint32_t photo_bytes;
    int32_t error;
    int32_t http_status;
    uint8_t status;
    uint8_t stage;
    uint8_t photo_request;
    uint8_t reserved;
} alert_diagnostic_t;

static receipt_store_t store;
static SemaphoreHandle_t ledger_lock;
static QueueHandle_t photo_q,send_q;
static nvs_handle_t receipt_nvs;
static bool receipt_ready,service_ready;
static uint8_t *photos;
static size_t photo_len[LL_ALERT_SLOTS];
/* FR26: slot holds a session summary (text, summary caption). RAM only, so
 * the saved receipt format is unchanged: after a reset only terminal
 * receipts are loaded, and the Pico re-sends anything still to do with its
 * message type.
 */
static bool summary_slot[LL_ALERT_SLOTS];
static uint8_t request_id[LL_ALERT_SLOTS];
static char *reply;
static jsmntok_t *tokens;
static uint32_t sends,uncertain;
static size_t heap_low=SIZE_MAX;
static volatile uint8_t wifi_last_reason; /* 0 = no disconnect seen since boot */
void telegram_alert_note_wifi_reason(uint8_t reason)
{
    wifi_last_reason = reason;
}
static bool network_ready(void)
{
    esp_netif_t *net=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    return net && esp_netif_is_netif_up(net) && esp_netif_get_ip_info(net,&ip)==ESP_OK && ip.ip.addr!=0U;
}

static bool wait_for_network(void)
{
    const int64_t deadline = esp_timer_get_time() + ALERT_NETWORK_WAIT_US;
    while (!network_ready()) {
        if (esp_timer_get_time() >= deadline) {
            return false;
        }
        (void)esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    return true;
}

static bool clock_ready(void)
{
    return time(NULL) > 1704067200;
}

static esp_err_t sync_clock(void)
{
    if (clock_ready()) {
        return ESP_OK;
    }

    static const char *const servers[] = {"pool.ntp.org", "time.google.com"};
    esp_err_t result = ESP_ERR_TIMEOUT;
    for (size_t i = 0; i < sizeof(servers) / sizeof(servers[0]); ++i) {
        (void)esp_task_wdt_reset();
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(servers[i]);
        result = esp_netif_sntp_init(&config);
        if (result == ESP_OK) {
            result = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(CLOCK_SERVER_WAIT_MS));
            esp_netif_sntp_deinit();
        }
        if (result == ESP_OK) {
            printf("Telegram: clock synchronized via %s\n", servers[i]);
            return ESP_OK;
        }
        printf("Telegram: clock sync via %s failed (0x%x)\n", servers[i], (unsigned)result);
    }
    return result;
}

static bool read_alert_diagnostic(alert_diagnostic_t *record)
{
    size_t size = sizeof(*record);
    return receipt_ready &&
           nvs_get_blob(receipt_nvs, "last_alert", record, &size) == ESP_OK &&
           size == sizeof(*record);
}

void telegram_alert_log_last_result(void)
{
    static const char *const stages[] = {
        "config", "clock", "https_open", "receipt", "body", "response", "network"
    };
    alert_diagnostic_t record;
    if (!read_alert_diagnostic(&record) ||
        record.stage >= sizeof(stages) / sizeof(stages[0])) {
        return;
    }
    printf("TELEGRAM_LAST episode=%" PRIu32 " status=%u stage=%s error=0x%x"
           " http=%" PRId32 " photo_bytes=%" PRIu32 " photo_request=%u wifi_reason=%u\n",
           record.episode, record.status, stages[record.stage], (unsigned)record.error,
           record.http_status, record.photo_bytes, record.photo_request, record.reserved);
}

static void save_alert_diagnostic(const alert_diagnostic_t *record)
{
    alert_diagnostic_t previous;
    if (read_alert_diagnostic(&previous) &&
        memcmp(&previous, record, sizeof(previous)) == 0) {
        return;
    }
    if (nvs_set_blob(receipt_nvs, "last_alert", record, sizeof(*record)) != ESP_OK ||
        nvs_commit(receipt_nvs) != ESP_OK) {
        puts("Telegram: last alert diagnostic not saved");
    }
}
static bool persist_book(void)
{
    /* Queued-but-unattempted jobs are not uncertain deliveries after a reboot. */
    receipt_store_t durable=store;
    for(unsigned i=0;i<LL_ALERT_SLOTS;i++)
        if(durable.book.entry[i].status==LL_NOTIFY_QUEUED) durable.book.entry[i].used=false;
    return receipt_ready && nvs_set_blob(receipt_nvs,"receipts",&durable,sizeof durable)==ESP_OK && nvs_commit(receipt_nvs)==ESP_OK;
}

static bool load_alert_book(void)
{
    size_t size = sizeof(store);
    const esp_err_t error = nvs_get_blob(receipt_nvs, "receipts", &store, &size);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        store.magic = LEDGER_MAGIC;
        return true;
    }
    if (error != ESP_OK || store.magic != LEDGER_MAGIC ||
        (size != LEGACY_LEDGER_BYTES && size != sizeof(store))) {
        puts("Telegram: saved receipt ledger could not be loaded");
        return false;
    }
    if (size == LEGACY_LEDGER_BYTES) {
        store.book.retired_through = 0U;
        store.book.have_retired = false;
    }
    return true;
}
static int reply_status(size_t length)
{
    jsmn_parser parser;jsmn_init(&parser);
    int n=jsmn_parse(&parser,reply,length,tokens,REPLY_TOKENS);
    if(n<3 || tokens[0].type!=JSMN_OBJECT) return -1;
    int i=1;
    while(i+1<n && tokens[i].start<tokens[0].end) {
        const jsmntok_t *key=&tokens[i],*v=&tokens[i+1];
        if(key->type!=JSMN_STRING) return -1;
        if(key->end-key->start==2 && memcmp(reply+key->start,"ok",2)==0) {
            if(v->type!=JSMN_PRIMITIVE) return -1;
            if(v->end-v->start==4 && memcmp(reply+v->start,"true",4)==0) return 1;
            if(v->end-v->start==5 && memcmp(reply+v->start,"false",5)==0) return 0;
            return -1;
        }
        i+=2;while(i<n && tokens[i].start<v->end) ++i;
    }
    return -1;
}
static bool write_all(esp_http_client_handle_t c,const void *data,size_t length)
{
    const char *p=data;
    while(length) {
        size_t part=length>4096U ? 4096U : length;
        int n=esp_http_client_write(c,p,(int)part);
        if(n<=0) return false;
        p+=n;length-=(size_t)n;
        (void)esp_task_wdt_reset();vTaskDelay(1);
    }
    return true;
}

static esp_err_t read_reply(esp_http_client_handle_t client, size_t *received)
{
    *received = 0U;
    const int64_t deadline = esp_timer_get_time() + 15000000LL;
    /* fetch_headers can mark the response complete while the JSON is cached
     * inside the client. Drain the cache before consulting completion. */
    while (*received < REPLY_BYTES - 1U && esp_timer_get_time() < deadline) {
        (void)esp_task_wdt_reset();
        const int got = esp_http_client_read(client, reply + *received,
                                             (int)(REPLY_BYTES - 1U - *received));
        if (got < 0) {
            return ESP_FAIL;
        }
        *received += (size_t)got;
        if (got == 0 || esp_http_client_is_complete_data_received(client)) {
            break;
        }
    }
    reply[*received] = '\0';
    return ESP_OK;
}

/* The durable UNKNOWN receipt is written before a request can reach Telegram.
 * On an ambiguous timeout we stop rather than repeatedly sending a photo.
 */
static uint8_t upload(unsigned slot, bool photo, alert_diagnostic_t *diagnostic)
{
    diagnostic->stage = ALERT_STAGE_CONFIG;
    diagnostic->error = ESP_OK;
    diagnostic->http_status = 0;
    diagnostic->photo_request = photo;
    ll_progress_t p=store.book.entry[slot].progress;
    char caption[512],url[256],head[1152];
    bool made=summary_slot[slot] ? ll_summary_caption(caption,sizeof caption,&p)
                                 : ll_progress_caption(caption,sizeof caption,&p,photo);
    if(!made) return LL_NOTIFY_FAILED;
    int u=snprintf(url,sizeof url,"https://api.telegram.org/bot%s/%s",TELEGRAM_BOT_TOKEN,photo ? "sendPhoto" : "sendMessage");
    if(u<0 || (size_t)u>=sizeof url) return LL_NOTIFY_FAILED;
    const char *boundary="LOCKINA_6D41B72A";
    int n=snprintf(head,sizeof head,
        "--%s\r\nContent-Disposition: form-data; name=\"chat_id\"\r\n\r\n%s\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\n\r\n%s\r\n",
        boundary,TELEGRAM_CHAT_ID,boundary,photo ? "caption" : "text",caption);
    if(n<0 || (size_t)n>=sizeof head) return LL_NOTIFY_FAILED;
    size_t used=(size_t)n;
    if(photo) {
        n=snprintf(head+used,sizeof head-used,
            "--%s\r\nContent-Disposition: form-data; name=\"photo\"; filename=\"desk.jpg\"\r\nContent-Type: image/jpeg\r\n\r\n",boundary);
        if(n<0 || (size_t)n>=sizeof head-used) return LL_NOTIFY_FAILED;
        used+=(size_t)n;
    }
    char tail[64];int tail_n=snprintf(tail,sizeof tail,"%s--%s--\r\n",photo ? "\r\n" : "",boundary);
    size_t length=used+(photo ? photo_len[slot] : 0U)+(size_t)tail_n;
    esp_http_client_config_t config={.url=url,.method=HTTP_METHOD_POST,.timeout_ms=10000,
        .disable_auto_redirect=true,.crt_bundle_attach=esp_crt_bundle_attach};
    esp_http_client_handle_t c=esp_http_client_init(&config);
    if(!c) return LL_NOTIFY_FAILED;
    uint8_t result=LL_NOTIFY_FAILED;
    char content_type[96];snprintf(content_type,sizeof content_type,"multipart/form-data; boundary=%s",boundary);
    diagnostic->error = esp_http_client_set_header(c, "Content-Type", content_type);
    if (diagnostic->error != ESP_OK) goto done;
    /* Opening sends headers but not the body. A failure here is safe to retry. */
    (void)esp_task_wdt_reset();
    diagnostic->stage = ALERT_STAGE_OPEN;
    diagnostic->error = esp_http_client_open(c, (int)length);
    if (diagnostic->error != ESP_OK) goto done;
    diagnostic->stage = ALERT_STAGE_RECEIPT;
    xSemaphoreTake(ledger_lock,portMAX_DELAY);
    store.book.entry[slot].status=LL_NOTIFY_UNKNOWN;
    bool saved=persist_book();
    store.book.entry[slot].status=LL_NOTIFY_QUEUED;
    xSemaphoreGive(ledger_lock);
    if(!saved) {
        diagnostic->error = ESP_FAIL;
        puts("Telegram: receipt write failed, upload stopped");
        goto done;
    }
    result=LL_NOTIFY_UNKNOWN;
    diagnostic->stage = ALERT_STAGE_BODY;
    if(!write_all(c,head,used) || (photo && !write_all(c,photos+slot*PHOTO_BYTES,photo_len[slot])) ||
       !write_all(c,tail,(size_t)tail_n)) {
        diagnostic->error = ESP_FAIL;
        goto done;
    }
    diagnostic->stage = ALERT_STAGE_RESPONSE;
    if (esp_http_client_fetch_headers(c) < 0) {
        diagnostic->error = ESP_FAIL;
        goto done;
    }
    (void)esp_task_wdt_reset();
    int http=esp_http_client_get_status_code(c);
    diagnostic->http_status = http;
    size_t count=0U;
    diagnostic->error = read_reply(c, &count);
    if (diagnostic->error != ESP_OK) {
        goto done;
    }
    bool complete=esp_http_client_is_complete_data_received(c);
    int parsed=complete ? reply_status(count) : -1;
    if(http==200 && parsed==1) result=LL_NOTIFY_SENT;
    else if(complete && http==200 && parsed==0) result=LL_NOTIFY_FAILED;
    else if(complete && http>=400 && http<500 && http!=408) result=LL_NOTIFY_FAILED;
    /* A 200 response we could not parse is uncertain, never falsely SENT. */
    printf("Telegram: episode %" PRIu32 " HTTP=%d status=%u bytes=%u\n",p.episode_id,http,result,(unsigned)count);
done:
    esp_http_client_cleanup(c);return result;
}
static void photo_worker(void *arg)
{
    (void)arg;unsigned slot;
    for(;;) if(xQueueReceive(photo_q,&slot,portMAX_DELAY)==pdTRUE) {
        bool got=camera_snapshot(photos ? photos+slot*PHOTO_BYTES : NULL,PHOTO_BYTES,&photo_len[slot]);
        /* FR27: the alert photo is also the web page's "last photo". */
        if(got && !last_capture_store(photos+slot*PHOTO_BYTES,photo_len[slot]))
            puts("Telegram: photo not copied to /last.jpg (browser busy)");
        printf("Telegram: episode %" PRIu32 " photo=%s bytes=%u\n",store.book.entry[slot].progress.episode_id,got ? "ready" : "unavailable",(unsigned)photo_len[slot]);
        (void)xQueueSend(send_q,&slot,portMAX_DELAY);
    }
}
static void alert_worker(void *arg)
{
    (void)arg;
    const bool configured = TELEGRAM_BOT_TOKEN[0] && TELEGRAM_CHAT_ID[0];
    int64_t next_idle_sync_us = 0;
    unsigned slot;
    for (;;) {
        const TickType_t wait = configured && !clock_ready() ? pdMS_TO_TICKS(500) : portMAX_DELAY;
        if (xQueueReceive(send_q, &slot, wait) != pdTRUE) {
            if (esp_timer_get_time() >= next_idle_sync_us && network_ready()) {
                (void)esp_task_wdt_add(NULL);
                (void)sync_clock();
                (void)esp_task_wdt_delete(NULL);
                next_idle_sync_us = esp_timer_get_time() + CLOCK_IDLE_RETRY_US;
            }
            continue;
        }

        (void)esp_task_wdt_add(NULL);
        int64_t began=esp_timer_get_time();uint8_t status=LL_NOTIFY_FAILED;
        alert_diagnostic_t diagnostic = {
            .episode = store.book.entry[slot].progress.episode_id,
            .photo_bytes = (uint32_t)photo_len[slot],
            .stage = ALERT_STAGE_CONFIG,
        };
        if (!configured) {
            diagnostic.error = ESP_ERR_INVALID_ARG;
            puts("Telegram: credentials not configured");
        } else if (!wait_for_network()) {
            diagnostic.stage = ALERT_STAGE_NETWORK;
            diagnostic.error = ESP_ERR_TIMEOUT;
            diagnostic.reserved = wifi_last_reason;
            puts("Telegram: Wi-Fi wait timed out");
        } else {
            diagnostic.stage = ALERT_STAGE_CLOCK;
            diagnostic.error = sync_clock();
            bool can_upload = diagnostic.error == ESP_OK;
#ifndef CONFIG_MBEDTLS_HAVE_TIME_DATE
            /* This build verifies the certificate chain and hostname without a clock. */
            if (!can_upload) {
                printf("Telegram: no clock (0x%x), uploading anyway\n",
                       (unsigned)diagnostic.error);
                can_upload = true;
            }
#endif
            if (can_upload) {
                status = upload(slot, photo_len[slot] > 0U, &diagnostic);
                if (status == LL_NOTIFY_FAILED && photo_len[slot] > 0U) {
                    status = upload(slot, false, &diagnostic);
                }
            }
        }
        (void)esp_task_wdt_reset();
        xSemaphoreTake(ledger_lock,portMAX_DELAY);
        store.book.entry[slot].status=status;
        if(!persist_book()) puts("Telegram: result receipt not saved");
        diagnostic.status = status;
        save_alert_diagnostic(&diagnostic);
        ll_progress_t p=store.book.entry[slot].progress;uint8_t req=request_id[slot];
        xSemaphoreGive(ledger_lock);
        link_post_notify_status(p.episode_id,req,status);
        if(status==LL_NOTIFY_SENT) ++sends;
        if(status==LL_NOTIFY_UNKNOWN) ++uncertain;
        size_t low=heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
        if(low<heap_low) heap_low=low;
        printf("TELEGRAM_METRICS episode=%" PRIu32 " status=%u elapsed_ms=%lld sent=%" PRIu32
               " uncertain=%" PRIu32 " heap_min=%u internal_now=%u psram_now=%u stack_free=%u\n",
               p.episode_id,status,(long long)((esp_timer_get_time()-began)/1000),sends,uncertain,(unsigned)heap_low,
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),(unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
               (unsigned)uxTaskGetStackHighWaterMark(NULL));
        (void)esp_task_wdt_delete(NULL);
    }
}
uint8_t telegram_alert_submit(const ll_progress_t *p,uint8_t req,bool summary)
{
    if(!service_ready || !ledger_lock || !receipt_ready || xSemaphoreTake(ledger_lock,0)!=pdTRUE) return LL_NOTIFY_FAILED;
    int slot=ll_alert_find(&store.book,p->episode_id);
    if(slot>=0) {
        ll_alert_entry_t *e=&store.book.entry[(unsigned)slot];
        if(!ll_progress_equal(&e->progress,p)) { xSemaphoreGive(ledger_lock);return LL_NOTIFY_FAILED; }
        uint8_t status=e->status;
        if(status!=LL_NOTIFY_FAILED) { request_id[slot]=req;xSemaphoreGive(ledger_lock);return status; }
    } else {
        if (ll_alert_is_retired(&store.book, p->episode_id)) {
            xSemaphoreGive(ledger_lock);
            return LL_NOTIFY_UNKNOWN;
        }
        slot = ll_alert_slot(&store.book);
    }
    if(slot<0) { xSemaphoreGive(ledger_lock);return LL_NOTIFY_FAILED; }
    unsigned index=(unsigned)slot;
    bool reuse=store.book.entry[index].used && ll_progress_equal(&store.book.entry[index].progress,p) && photo_len[index]>0U;
    ll_alert_retire(&store.book, index);
    store.book.entry[index]=(ll_alert_entry_t){true,*p,LL_NOTIFY_QUEUED,++store.book.order};
    request_id[index]=req;
    summary_slot[index]=summary;
    if(!reuse) photo_len[index]=0U;
    /* A summary has no photo: straight to the sender, as text. */
    bool queued=xQueueSend((reuse || summary) ? send_q : photo_q,&index,0)==pdTRUE;
    if(!queued) store.book.entry[index].status=LL_NOTIFY_FAILED;
    xSemaphoreGive(ledger_lock);return queued ? LL_NOTIFY_QUEUED : LL_NOTIFY_FAILED;
}
bool telegram_alert_start(void)
{
    ledger_lock=xSemaphoreCreateMutex();photo_q=xQueueCreate(LL_ALERT_SLOTS,sizeof(unsigned));send_q=xQueueCreate(LL_ALERT_SLOTS,sizeof(unsigned));
    photos=heap_caps_malloc(LL_ALERT_SLOTS*PHOTO_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    reply=malloc(REPLY_BYTES);tokens=malloc(REPLY_TOKENS*sizeof *tokens);
    if(!ledger_lock || !photo_q || !send_q || !reply || !tokens) return false;
    receipt_ready=nvs_open("lockina_alert",NVS_READWRITE,&receipt_nvs)==ESP_OK;
    if (!receipt_ready || !load_alert_book()) {
        return false;
    }
    /* Any durable QUEUED receipt from a crash is conservatively uncertain. */
    for(unsigned i=0;i<LL_ALERT_SLOTS;i++)
        if(store.book.entry[i].used && store.book.entry[i].status==LL_NOTIFY_QUEUED) store.book.entry[i].status=LL_NOTIFY_UNKNOWN;
    service_ready=receipt_ready && xTaskCreate(photo_worker,"alert_photo",4096,NULL,3,NULL)==pdPASS &&
           xTaskCreate(alert_worker,"telegram_alert",16384,NULL,1,NULL)==pdPASS;
    return service_ready;
}
bool telegram_alert_enqueue(uint32_t episode_id)
{
    ll_progress_t p={episode_id,0U,0U,0U};return telegram_alert_submit(&p,0U,false)==LL_NOTIFY_QUEUED;
}
