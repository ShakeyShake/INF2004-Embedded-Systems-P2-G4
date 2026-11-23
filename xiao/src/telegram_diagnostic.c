/* Used only by the standalone PlatformIO telegram-test environment. */
#ifdef LOCKINA_TELEGRAM_DIAGNOSTIC
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define JSMN_HEADER
#include "jsmn.h"
#include "secrets.h"

static char reply[2048];
static size_t reply_used;

static esp_err_t collect_reply(esp_http_client_event_t *event)
{
    if (event->event_id == HTTP_EVENT_ON_DATA && event->data_len > 0) {
        const size_t length = (size_t)event->data_len;
        if (length > sizeof(reply) - reply_used) {
            return ESP_FAIL;
        }
        memcpy(reply + reply_used, event->data, length);
        reply_used += length;
    }
    return ESP_OK;
}

static bool telegram_accepted(void)
{
    static jsmntok_t tokens[128];
    jsmn_parser parser;
    jsmn_init(&parser);
    const int count = jsmn_parse(&parser, reply, reply_used, tokens,
                                 sizeof(tokens) / sizeof(tokens[0]));
    if (count < 3 || tokens[0].type != JSMN_OBJECT) {
        return false;
    }
    for (int i = 1; i + 1 < count && tokens[i].start < tokens[0].end;) {
        const jsmntok_t *key = &tokens[i];
        const jsmntok_t *value = &tokens[i + 1];
        if (key->type == JSMN_STRING && key->end - key->start == 2 &&
            memcmp(reply + key->start, "ok", 2) == 0) {
            return value->type == JSMN_PRIMITIVE && value->end - value->start == 4 &&
                   memcmp(reply + value->start, "true", 4) == 0;
        }
        i += 2;
        while (i < count && tokens[i].start < value->end) {
            ++i;
        }
    }
    return false;
}

static bool wifi_ready(void)
{
    esp_netif_t *net = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    return net && esp_netif_is_netif_up(net) &&
           esp_netif_get_ip_info(net, &ip) == ESP_OK && ip.ip.addr != 0U;
}

static bool parse_time(const char *line, time_t *utc)
{
    if (strncmp(line, "TEST ", 5) != 0 || line[5] < '0' || line[5] > '9') {
        return false;
    }
    char *end;
    errno = 0;
    const long long seconds = strtoll(line + 5, &end, 10);
    if (errno != 0 || *end != '\0' || seconds < 1704067200LL || seconds >= 4102444800LL) {
        return false;
    }
    *utc = (time_t)seconds;
    return true;
}

static const char *send_text(void)
{
    char url[256];
    char body[256];
    /* The configured chat is either a signed decimal ID or a Telegram @name. */
    const char *chat = TELEGRAM_CHAT_ID;
    const char *alphabet = chat[0] == '@'
        ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_"
        : "0123456789";
    const char *id = (chat[0] == '@' || chat[0] == '-') ? chat + 1 : chat;
    if (!TELEGRAM_BOT_TOKEN[0] || !id[0] || id[strspn(id, alphabet)] != '\0') {
        return "CONFIG_INVALID";
    }
    const int url_length = snprintf(url, sizeof(url),
                                    "https://api.telegram.org/bot%s/sendMessage",
                                    TELEGRAM_BOT_TOKEN);
    const int body_length = snprintf(body, sizeof(body),
        "{\"chat_id\":\"%s\",\"text\":\"LOCKINA standalone Telegram test from XIAO.\","
        "\"disable_notification\":true}", chat);
    if (url_length < 0 || (size_t)url_length >= sizeof(url) ||
        body_length < 0 || (size_t)body_length >= sizeof(body)) {
        return "CONFIG_INVALID";
    }

    const esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 10000,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = collect_reply,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) {
        return "HTTP_INIT_FAILED";
    }
    const char *outcome = "REQUEST_SETUP_FAILED";
    if (esp_http_client_set_header(client, "Content-Type", "application/json") == ESP_OK &&
        esp_http_client_set_post_field(client, body, body_length) == ESP_OK) {
        puts("TG_TEST SENDING");
        const esp_err_t error = esp_http_client_perform(client);
        const int http = esp_http_client_get_status_code(client);
        printf("TG_TEST HTTP %d ERROR 0x%x\n", http, (unsigned)error);
        if (error == ESP_OK && http == 200 && telegram_accepted()) {
            outcome = "TELEGRAM_ACCEPTED";
        } else if (error == ESP_OK && http >= 400 && http < 500 && http != 408) {
            outcome = "TELEGRAM_REJECTED";
        } else {
            outcome = "DELIVERY_UNCONFIRMED";
        }
    }
    esp_http_client_cleanup(client);
    return outcome;
}

void telegram_diagnostic_task(void *context)
{
    (void)context;
    usb_serial_jtag_driver_config_t usb = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    if (usb_serial_jtag_driver_install(&usb) != ESP_OK) {
        puts("TG_TEST RESULT USB_DRIVER_FAILED");
        vTaskDelete(NULL);
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    int64_t next_status = 0;
    char command[32];
    size_t used = 0;
    bool overflow = false;

    for (;;) {
        if (esp_timer_get_time() >= next_status) {
            puts(wifi_ready() ? "TG_TEST READY" : "TG_TEST WAITING_FOR_IPV4");
            fflush(stdout);
            next_status = esp_timer_get_time() + 2000000LL;
        }
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, pdMS_TO_TICKS(100)) != 1) {
            continue;
        }
        if (ch == '\r') {
            continue;
        }
        if (ch != '\n') {
            if (used < sizeof(command) - 1U) {
                command[used++] = ch;
            } else {
                overflow = true;
            }
            continue;
        }
        command[used] = '\0';
        time_t utc;
        const bool valid = used != 0U && !overflow && parse_time(command, &utc);
        used = 0;
        overflow = false;
        if (!valid || !wifi_ready()) {
            continue;
        }
        const struct timeval now = { .tv_sec = utc };
        const char *result = settimeofday(&now, NULL) == 0 ? send_text() : "CLOCK_SET_FAILED";
        printf("TG_TEST RESULT %s\n", result);
        fflush(stdout);
        vTaskDelete(NULL);
        return;
    }
}
#endif
