/* Used only by the telegram-probe environment. Opens HTTPS to Telegram's
 * getMe (sends no chat message, touches no alert receipts) while camera,
 * vision and web run, and prints internal heap around each attempt. */
#ifdef LOCKINA_TLS_PROBE
#include <stdbool.h>
#include <stdio.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "secrets.h"

void tls_probe_task(void *context);

static bool wifi_ready(void)
{
    esp_netif_t *net = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    esp_netif_ip_info_t ip;
    return net && esp_netif_is_netif_up(net) &&
           esp_netif_get_ip_info(net, &ip) == ESP_OK && ip.ip.addr != 0U;
}

static void heap_line(const char *when)
{
    printf("TLS_PROBE %s internal_free=%u internal_largest=%u internal_min=%u psram_free=%u\n",
           when,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

void tls_probe_task(void *context)
{
    (void)context;
    char url[192];
    const int n = snprintf(url, sizeof url, "https://api.telegram.org/bot%s/getMe",
                           TELEGRAM_BOT_TOKEN);
    if (n < 0 || (size_t)n >= sizeof url || !TELEGRAM_BOT_TOKEN[0]) {
        puts("TLS_PROBE config invalid");
        vTaskDelete(NULL);
        return;
    }
    while (!wifi_ready()) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    puts("TLS_PROBE wifi up, waiting 20 s for vision to load");
    vTaskDelay(pdMS_TO_TICKS(20000));

    for (int attempt = 1; attempt <= 3; ++attempt) {
        heap_line("before");
        const esp_http_client_config_t config = {
            .url = url,
            .method = HTTP_METHOD_GET,
            .timeout_ms = 10000,
            .disable_auto_redirect = true,
            .crt_bundle_attach = esp_crt_bundle_attach,
        };
        esp_http_client_handle_t client = esp_http_client_init(&config);
        esp_err_t error = client ? esp_http_client_open(client, 0) : ESP_ERR_NO_MEM;
        int http = 0;
        if (error == ESP_OK && esp_http_client_fetch_headers(client) >= 0) {
            http = esp_http_client_get_status_code(client);
        }
        printf("TLS_PROBE try=%d open=0x%x http=%d\n", attempt, (unsigned)error, http);
        heap_line("after");
        if (client) {
            esp_http_client_cleanup(client);
        }
        vTaskDelay(pdMS_TO_TICKS(30000));
    }
    puts("TLS_PROBE done");
    vTaskDelete(NULL);
}
#endif
