#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_camera.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "nvs_flash.h"

// Your Wi-Fi (must be 2.4 GHz)
#define WIFI_SSID "Shu En\xE2\x80\x99s iPhone (2)"   // iPhone uses a curly ’ in its name
#define WIFI_PASS "FUCKINGgayCB123"

#define PICO_UART UART_NUM_1
#define PICO_TX   43   // XIAO D6 -> Pico GP17
#define PICO_RX   44   // XIAO D7 <- Pico GP16

#define BOUNDARY "frame"

// XIAO ESP32S3 Sense camera pins
static camera_config_t cam_cfg = {
    .pin_pwdn = -1,  .pin_reset = -1,  .pin_xclk = 10,
    .pin_sccb_sda = 40, .pin_sccb_scl = 39,
    .pin_d7 = 48, .pin_d6 = 11, .pin_d5 = 12, .pin_d4 = 14,
    .pin_d3 = 16, .pin_d2 = 18, .pin_d1 = 17, .pin_d0 = 15,
    .pin_vsync = 38, .pin_href = 47, .pin_pclk = 13,
    .xclk_freq_hz = 20000000,
    .ledc_timer = LEDC_TIMER_0,
    .ledc_channel = LEDC_CHANNEL_0,
    .pixel_format = PIXFORMAT_JPEG,
    .frame_size = FRAMESIZE_VGA,       // 640x480
    .jpeg_quality = 12,
    .fb_count = 2,
    .fb_location = CAMERA_FB_IN_PSRAM,
    .grab_mode = CAMERA_GRAB_LATEST,
};

static char stream_url[48] = "(not connected yet)";

static void pico_uart_init(void)
{
    uart_config_t cfg = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity    = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    uart_driver_install(PICO_UART, 1024, 0, 0, NULL, 0);
    uart_param_config(PICO_UART, &cfg);
    uart_set_pin(PICO_UART, PICO_TX, PICO_RX,
                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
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
    }
}

static void wifi_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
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
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;   // iPhone hotspots may use WPA2/WPA3 mixed mode
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_NONE);     // no power saving: smoother video

    printf("Connecting to Wi-Fi \"%s\"...\n", WIFI_SSID);
}

// "/" : page showing the live stream (served from port 81)
static esp_err_t index_handler(httpd_req_t *req)
{
    static const char html[] =
        "<!doctype html><html><head><meta name=viewport content='width=device-width'>"
        "<title>XIAO Cam</title></head>"
        "<body style='margin:0;background:#111;color:#eee;font-family:sans-serif;text-align:center'>"
        "<h3>XIAO Cam</h3>"
        "<img id=s style='max-width:100%'><p><a style='color:#8cf' href='/capture'>Take photo</a></p>"
        "<p>Servo GP14 <input type=range min=0 max=180 value=90 oninput='mv(14,this.value)'></p>"
        "<p>Servo GP15 <input type=range min=0 max=180 value=90 oninput='mv(15,this.value)'></p>"
        "<script>s.src=location.protocol+'//'+location.hostname+':81/stream';"
        // one request at a time, always sending the latest slider position
        "var busy=0,want={};"
        "function mv(c,a){want[c]=a;if(!busy)go()}"
        "function go(){var c=Object.keys(want)[0];if(c===undefined){busy=0;return}"
        "busy=1;var a=want[c];delete want[c];fetch('/servo?ch='+c+'&angle='+a).finally(go)}"
        "</script>"
        "</body></html>";
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
}

// "/capture" : one JPEG photo
static esp_err_t capture_handler(httpd_req_t *req)
{
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
    esp_err_t res = httpd_resp_send(req, (const char *)fb->buf, fb->len);
    esp_camera_fb_return(fb);
    return res;
}

// "/servo?ch=14&angle=90" : forward a servo command to the Pico as "S14 90\n"
static esp_err_t servo_handler(httpd_req_t *req)
{
    char q[32], val[8];
    int ch = -1, angle = -1;
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK) {
        if (httpd_query_key_value(q, "ch", val, sizeof val) == ESP_OK) ch = atoi(val);
        if (httpd_query_key_value(q, "angle", val, sizeof val) == ESP_OK) angle = atoi(val);
    }
    if ((ch != 14 && ch != 15) || angle < 0 || angle > 180) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "need ch=14|15 and angle=0-180");
        return ESP_FAIL;
    }
    char msg[16];
    int n = snprintf(msg, sizeof msg, "S%d %d\n", ch, angle);
    uart_write_bytes(PICO_UART, msg, n);
    return httpd_resp_send(req, "OK", HTTPD_RESP_USE_STRLEN);
}

// "/stream" : MJPEG video, runs until the browser disconnects
static esp_err_t stream_handler(httpd_req_t *req)
{
    char hdr[128];
    esp_err_t res = httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=" BOUNDARY);
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    while (res == ESP_OK) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) {
            printf("Stream: capture failed\n");
            res = ESP_FAIL;
            break;
        }
        int n = snprintf(hdr, sizeof hdr,
                         "\r\n--" BOUNDARY "\r\nContent-Type: image/jpeg\r\n"
                         "Content-Length: %u\r\n\r\n", (unsigned)fb->len);
        res = httpd_resp_send_chunk(req, hdr, n);
        if (res == ESP_OK) {
            res = httpd_resp_send_chunk(req, (const char *)fb->buf, fb->len);
        }
        esp_camera_fb_return(fb);
    }
    return res;
}

// Two servers so the endless stream on :81 doesn't block the page on :80
static void web_init(void)
{
    httpd_handle_t web = NULL, stream = NULL;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    if (httpd_start(&web, &cfg) == ESP_OK) {
        httpd_uri_t index = { .uri = "/", .method = HTTP_GET, .handler = index_handler };
        httpd_uri_t capture = { .uri = "/capture", .method = HTTP_GET, .handler = capture_handler };
        httpd_uri_t servo = { .uri = "/servo", .method = HTTP_GET, .handler = servo_handler };
        httpd_register_uri_handler(web, &index);
        httpd_register_uri_handler(web, &capture);
        httpd_register_uri_handler(web, &servo);
    }

    cfg.server_port = 81;
    cfg.ctrl_port += 1;
    if (httpd_start(&stream, &cfg) == ESP_OK) {
        httpd_uri_t s = { .uri = "/stream", .method = HTTP_GET, .handler = stream_handler };
        httpd_register_uri_handler(stream, &s);
    }
}

void app_main(void)
{
    pico_uart_init();
    vTaskDelay(pdMS_TO_TICKS(2000));   // time to open the monitor

    printf("PSRAM: %u bytes\n",
           (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM));

    esp_err_t err = esp_camera_init(&cam_cfg);
    bool cam_ok = (err == ESP_OK);
    printf("Camera init: %s (0x%x)\n", cam_ok ? "OK" : "FAILED", err);

    wifi_init();
    if (cam_ok) {
        web_init();
    }

    char msg[32];
    uint8_t rx[128];
    int tick = 0;

    while (1) {
        if (cam_ok) {
            camera_fb_t *fb = esp_camera_fb_get();
            if (fb) {
                int n = snprintf(msg, sizeof msg, "FRAME %u\n", (unsigned)fb->len);
                uart_write_bytes(PICO_UART, msg, n);
                esp_camera_fb_return(fb);
            } else {
                printf("Capture failed\n");
            }
        } else {
            uart_write_bytes(PICO_UART, "CAM_FAIL\n", 9);
        }

        // Print anything the Pico sends back
        int len = uart_read_bytes(PICO_UART, rx, sizeof(rx) - 1, pdMS_TO_TICKS(100));
        if (len > 0) {
            rx[len] = '\0';
            printf("From Pico: %s", (char *)rx);
        }

        if (tick++ % 10 == 0) {
            printf("Stream: %s\n", stream_url);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
