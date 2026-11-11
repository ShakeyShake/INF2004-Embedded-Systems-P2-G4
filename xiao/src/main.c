/* LOCKINA XIAO ESP32-S3 Sense firmware, based on Belle's camera test.
 * The Pico link uses shared/lockina_link instead of the old ASCII
 * "FRAME <len>" lines. See app.h for the task structure.
 */
#include <stdio.h>
#include <stdbool.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_camera.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"

#include "app.h"
#include "secrets.h"   /* WIFI_SSID and WIFI_PASS: gitignored */

bool telegram_alert_start(void);
bool telegram_alert_enqueue(uint32_t episode_id);

// XIAO ESP32S3 Sense camera pins (Belle)
static camera_config_t cam_cfg = {
    .pin_pwdn = -1,  .pin_reset = -1, .pin_xclk = 10,
    .pin_sccb_sda = 40, .pin_sccb_scl = 39,
    .pin_d7 = 48, .pin_d6 = 11, .pin_d5 = 12, .pin_d4 = 14,
    .pin_d3 = 16, .pin_d2 = 18, .pin_d1 = 17, .pin_d0 = 15,
    .pin_vsync = 38, .pin_href = 47, .pin_pclk = 13,
    .xclk_freq_hz = 20000000,
    .ledc_timer = LEDC_TIMER_0,
    .ledc_channel = LEDC_CHANNEL_0,
    .pixel_format = PIXFORMAT_JPEG,
    .frame_size = FRAMESIZE_VGA,
    .jpeg_quality = 12,
    .fb_count = 2,
    .fb_location = CAMERA_FB_IN_PSRAM,
    .grab_mode = CAMERA_GRAB_LATEST,
};

static char stream_url[48] = "(not connected yet)";

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *e = data;
        printf("Wi-Fi disconnected (reason %d, signal %d dBm), retrying...\n",
               e->reason, e->rssi);
        vTaskDelay(pdMS_TO_TICKS(2000));
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(stream_url, sizeof stream_url, "http://" IPSTR "/",
                 IP2STR(&e->ip_info.ip));
        printf("Wi-Fi connected! Open %s in your browser\n", stream_url);
        #if defined(TELEGRAM_QUEUE_TEST) && TELEGRAM_QUEUE_TEST
                static bool test_queued = false;

                if (!test_queued) {
                    test_queued = telegram_alert_enqueue(42U);
                    puts(test_queued
                        ? "Telegram queue test: queued episode 42."
                        : "Telegram queue test: could not queue episode 42.");
                }
        #endif
    }
}

static void wifi_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&init);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL);

    wifi_config_t wc = {0};
    strncpy((char *)wc.sta.ssid, WIFI_SSID, sizeof wc.sta.ssid);
    strncpy((char *)wc.sta.password, WIFI_PASS, sizeof wc.sta.password);
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_NONE);

    /* Print the network name, but never the password. */
    printf("Connecting to Wi-Fi \"%s\"...\n", WIFI_SSID);
}

void app_main(void)
{
    /* Have the alert queue ready before the Pico can send requests. */
    if (!telegram_alert_start()) {
        puts("Telegram: could not start alert worker.");
    }

    /* Start the Pico link while the rest of the board boots. */
    link_start();
    vTaskDelay(pdMS_TO_TICKS(2000));

    printf("LOCKINA XIAO. PSRAM: %u bytes\n",
           (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM));

    esp_err_t err = esp_camera_init(&cam_cfg);
    camera_ok = (err == ESP_OK);
    printf("Camera init: %s (0x%x)\n", camera_ok ? "OK" : "FAILED", err);
    camera_start();
    if (camera_ok) {
        vision_start();
    }

    wifi_init();
    if (camera_ok) {
        web_start();
    }

    for (;;) {
        printf("Web: %s  free heap %u (PSRAM %u)\n", stream_url,
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        vTaskDelay(pdMS_TO_TICKS(30000));
    }
}