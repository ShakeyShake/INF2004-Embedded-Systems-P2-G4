#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_netif_sntp.h"
#include "jsmn.h"

#include "secrets.h"

#ifndef TELEGRAM_BOT_TOKEN
#define TELEGRAM_BOT_TOKEN ""
#endif

#ifndef TELEGRAM_CHAT_ID
#define TELEGRAM_CHAT_ID ""
#endif

#define TELEGRAM_REPLY_CAPACITY 1536U

typedef struct {
    char data[TELEGRAM_REPLY_CAPACITY];
    size_t used;
    bool overflow;
} telegram_reply_t;

typedef struct {
    uint32_t episode_id;
    uint8_t req_id; /* Zero means a local test with no Pico reply. */
} telegram_alert_t;

static QueueHandle_t telegram_alert_queue;

bool telegram_alert_start(void);
bool telegram_alert_enqueue(uint32_t episode_id);
bool telegram_alert_enqueue_from_pico(uint32_t episode_id, uint8_t req_id);
void link_post_notify_result(uint32_t episode_id, uint8_t req_id, bool accepted);

static esp_err_t collect_telegram_reply(esp_http_client_event_t *event)
{
    telegram_reply_t *reply = event->user_data;

    if (event->event_id == HTTP_EVENT_ON_DATA && event->data_len > 0) {
        size_t count = (size_t)event->data_len;

        if (count > sizeof reply->data - reply->used) {
            reply->overflow = true;
        } else if (!reply->overflow) {
            memcpy(reply->data + reply->used, event->data, count);
            reply->used += count;
        }
    }

    return ESP_OK;
}

static bool telegram_reply_is_ok(const telegram_reply_t *reply)
{
    if (reply->overflow || reply->used == 0U) {
        return false;
    }

    jsmn_parser parser;
    jsmntok_t tokens[96];
    jsmn_init(&parser);

    int count = jsmn_parse(&parser, reply->data, reply->used,
                           tokens, sizeof tokens / sizeof tokens[0]);

    if (count < 3 || tokens[0].type != JSMN_OBJECT) {
        return false;
    }

    int i = 1;
    while (i + 1 < count && tokens[i].start < tokens[0].end) {
        const jsmntok_t *key = &tokens[i];
        const jsmntok_t *value = &tokens[i + 1];

        if (key->type != JSMN_STRING) {
            return false;
        }

        if (key->end - key->start == 2 &&
            memcmp(reply->data + key->start, "ok", 2) == 0) {
            return value->type == JSMN_PRIMITIVE &&
                   value->end - value->start == 4 &&
                   memcmp(reply->data + value->start, "true", 4) == 0;
        }

        i += 2;
        while (i < count && tokens[i].start < value->end) {
            ++i;
        }
    }

    return false;
}

static bool telegram_send_episode(uint32_t episode_id)
{
    if (TELEGRAM_BOT_TOKEN[0] == '\0' || TELEGRAM_CHAT_ID[0] == '\0') {
        puts("Telegram: bot token or chat ID is not configured.");
        return false;
    }

    esp_sntp_config_t clock_config =
        ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");

    if (esp_netif_sntp_init(&clock_config) != ESP_OK) {
        puts("Telegram: could not start clock sync.");
        return false;
    }

    esp_err_t clock_result =
        esp_netif_sntp_sync_wait(pdMS_TO_TICKS(15000));
    esp_netif_sntp_deinit();

    if (clock_result != ESP_OK) {
        puts("Telegram: clock sync timed out.");
        return false;
    }

    char body[192];
    int body_len = snprintf(
        body, sizeof body,
        "{\"chat_id\":\"" TELEGRAM_CHAT_ID "\","
        "\"text\":\"LOCKINA test alert: absence episode %" PRIu32 ".\"}",
        episode_id);

    if (body_len < 0 || (size_t)body_len >= sizeof body) {
        puts("Telegram: message is too long.");
        return false;
    }

    telegram_reply_t reply = {0};

    const esp_http_client_config_t config = {
        .url = "https://api.telegram.org/bot" TELEGRAM_BOT_TOKEN "/sendMessage",
        .method = HTTP_METHOD_POST,
        .timeout_ms = 10000,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = collect_telegram_reply,
        .user_data = &reply,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        puts("Telegram: could not create HTTPS client.");
        return false;
    }

    esp_err_t result = esp_http_client_set_header(
        client, "Content-Type", "application/json");
    if (result == ESP_OK) {
        result = esp_http_client_set_post_field(client, body, body_len);
    }
    if (result == ESP_OK) {
        result = esp_http_client_perform(client);
    }

    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (result != ESP_OK) {
        printf("Telegram: request failed (%s).\n", esp_err_to_name(result));
        return false;
    }

    bool accepted = status == 200 && telegram_reply_is_ok(&reply);
    printf("Telegram: episode %" PRIu32 " %s (HTTP %d).\n",
           episode_id, accepted ? "accepted" : "not confirmed", status);

    return accepted;
}

static void telegram_alert_worker(void *arg)
{
    (void)arg;
    telegram_alert_t alert;

    for (;;) {
        if (xQueueReceive(telegram_alert_queue, &alert,
                          portMAX_DELAY) == pdTRUE) {
            const bool accepted = telegram_send_episode(alert.episode_id);
            if (alert.req_id != 0U) {
                link_post_notify_result(alert.episode_id, alert.req_id,
                                        accepted);
            }
        }
    }
}

bool telegram_alert_start(void)
{
    telegram_alert_queue = xQueueCreate(4, sizeof(telegram_alert_t));
    if (telegram_alert_queue == NULL) {
        return false;
    }

    if (xTaskCreate(telegram_alert_worker, "telegram_alert",
                    8192, NULL, 1, NULL) != pdPASS) {
        vQueueDelete(telegram_alert_queue);
        telegram_alert_queue = NULL;
        return false;
    }

    return true;
}

bool telegram_alert_enqueue_from_pico(uint32_t episode_id, uint8_t req_id)
{
    const telegram_alert_t alert = {episode_id, req_id};
    return telegram_alert_queue != NULL &&
           xQueueSend(telegram_alert_queue, &alert, 0) == pdTRUE;
}

bool telegram_alert_enqueue(uint32_t episode_id)
{
    return telegram_alert_enqueue_from_pico(episode_id, 0U);
}
