/* Web pages, from Belle's camera test: / (live view), /capture (one new
 * photo), :81/stream (MJPEG), plus /last.jpg (the last photo the Pico
 * asked for).
 */
#include <stdio.h>
#include "esp_camera.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "app.h"

#define BOUNDARY "frame"

/* "/" : page showing the live stream (served from port 81) */
static esp_err_t index_handler(httpd_req_t *req)
{
    static const char html[] =
        "<!doctype html><html><head><meta name=viewport content='width=device-width'>"
        "<title>LOCKINA camera</title><style>"
        "body{margin:0;background:#111;color:#eee;font-family:sans-serif;text-align:center}"
        "#w{position:relative;display:inline-block;max-width:100%}"
        "#s{display:block;max-width:100%}"
        "#c{position:absolute;left:0;top:0;width:100%;height:100%}"
        "a{color:#8cf}</style></head><body>"
        "<h3>LOCKINA camera</h3>"
        "<h2 id=p>Person: ...</h2>"
        "<div id=w><img id=s><canvas id=c></canvas></div>"
        "<p id=i></p>"
        "<p><a href='/capture'>Take photo</a> | "
        "<a href='/last.jpg'>Last photo from the Pico</a> | "
        "<a href='/presence'>Presence (JSON)</a></p>"
        "<script>s.src=location.protocol+'//'+location.hostname+':81/stream';"
        /* Boxes are in % of the frame, so they scale with the image. */
        "function draw(d){const W=s.clientWidth,H=s.clientHeight;"
        "c.width=W;c.height=H;const g=c.getContext('2d');"
        "g.lineWidth=3;g.font='16px sans-serif';"
        "d.boxes.forEach((b,k)=>{g.strokeStyle=g.fillStyle=k?'#ff0':'#0f0';"
        "g.strokeRect(b[0]*W/100,b[1]*H/100,(b[2]-b[0])*W/100,(b[3]-b[1])*H/100);"
        "g.fillText('person',b[0]*W/100+4,b[1]*H/100+18)});"
        "p.textContent=d.present?'Someone is here':'Room is empty';"
        "p.style.color=d.present?'#6f6':'#aaa';"
        "i.textContent='seen now: '+d.people+' | detect '+d.last_ms+' ms | frames '"
        "+d.frames+' | skipped '+d.skipped+' | '+(d.present?'present':'empty')"
        "+' for '+d.for_s+' s'}"
        "setInterval(()=>fetch('/presence').then(r=>r.json()).then(draw)"
        ".catch(()=>{}),500)</script>"
        "</body></html>";
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
}

/* "/capture" : one JPEG photo */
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

/* "/last.jpg" : the last photo taken for a Pico CAPTURE_REQ */
static esp_err_t last_handler(httpd_req_t *req)
{
    const uint8_t *data = NULL;
    size_t length = 0U;
    if (!last_capture_get(&data, &length, 2000U)) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND,
                            "No photo yet: touch the sensor first");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=last.jpg");
    esp_err_t res = httpd_resp_send(req, (const char *)data, (ssize_t)length);
    last_capture_put();
    return res;
}

/* "/presence" : the person detector's latest result as JSON */
static esp_err_t presence_handler(httpd_req_t *req)
{
    char json[384];
    presence_t p = presence_get();
    int64_t since_s = (esp_timer_get_time() - p.since_us) / 1000000;
    int n = snprintf(json, sizeof json,
                     "{\"present\":%s,\"people\":%u,\"centre_x\":%u,"
                     "\"height\":%u,\"for_s\":%lld,\"frames\":%lu,"
                     "\"skipped\":%lu,\"last_ms\":%lu,\"boxes\":[",
                     p.present ? "true" : "false", p.people, p.centre_x,
                     p.height, (long long)since_s, (unsigned long)p.frames,
                     (unsigned long)p.skipped, (unsigned long)p.last_ms);
    /* About 22 bytes per box, 4 boxes at most: always fits. */
    for (unsigned int k = 0U; (k < p.boxes) && (k < PRESENCE_BOXES); ++k) {
        n += snprintf(&json[n], sizeof json - (size_t)n,
                      "%s[%u,%u,%u,%u]", (k > 0U) ? "," : "",
                      p.box[k][0], p.box[k][1], p.box[k][2], p.box[k][3]);
    }
    n += snprintf(&json[n], sizeof json - (size_t)n, "]}");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json, n);
}

/* "/stream" : MJPEG video, runs until the browser disconnects */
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

/* Two servers so the endless stream on :81 doesn't block the page on :80 */
void web_start(void)
{
    httpd_handle_t web = NULL, stream = NULL;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    if (httpd_start(&web, &cfg) == ESP_OK) {
        httpd_uri_t index = { .uri = "/", .method = HTTP_GET, .handler = index_handler };
        httpd_uri_t capture = { .uri = "/capture", .method = HTTP_GET, .handler = capture_handler };
        httpd_uri_t last = { .uri = "/last.jpg", .method = HTTP_GET, .handler = last_handler };
        httpd_register_uri_handler(web, &index);
        httpd_register_uri_handler(web, &capture);
        httpd_register_uri_handler(web, &last);
        httpd_uri_t presence = { .uri = "/presence", .method = HTTP_GET, .handler = presence_handler };
        httpd_register_uri_handler(web, &presence);
    }

    cfg.server_port = 81;
    cfg.ctrl_port += 1;
    if (httpd_start(&stream, &cfg) == ESP_OK) {
        httpd_uri_t s = { .uri = "/stream", .method = HTTP_GET, .handler = stream_handler };
        httpd_register_uri_handler(stream, &s);
    }
}
