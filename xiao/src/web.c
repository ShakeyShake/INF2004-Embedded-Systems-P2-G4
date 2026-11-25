/* Web pages, from Belle's camera test: / (live view), /capture (one new
 * photo), :81/stream (MJPEG), plus /last.jpg (the last absence-alert
 * photo, or the last one a test app asked for).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_camera.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "app.h"
/* 0 = the /expr tuning page and its /expr.json, /expr/set and /expr/crop.bmp
 * endpoints are off (anyone on the Wi-Fi could change the expression
 * margins from it). The expression model itself still runs. 1 = back on.
 */
#define WEB_EXPR_PAGES 0
#include "camera_access.h"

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
        "<a href='/last.jpg'>Last alert photo</a> | "
        "<a href='/presence'>Presence (JSON)</a>"
#if WEB_EXPR_PAGES
        " | <a href='/expr'>Expressions</a>"
#endif
        "</p>"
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
    uint8_t *jpeg=heap_caps_malloc(LAST_CAPTURE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    size_t length=0;
    if(!jpeg || !camera_snapshot(jpeg,LAST_CAPTURE_BYTES,&length)) {
        free(jpeg);httpd_resp_send_500(req);return ESP_FAIL;
    }
    httpd_resp_set_type(req,"image/jpeg");
    esp_err_t result=httpd_resp_send(req,(const char *)jpeg,(ssize_t)length);
    free(jpeg);return result;
}

/* "/last.jpg" : the last photo the system took - the absence alert photo,
 * or a Pico CAPTURE_REQ in the test apps
 */
static esp_err_t last_handler(httpd_req_t *req)
{
    const uint8_t *data = NULL;
    size_t length = 0U;
    if (!last_capture_get(&data, &length, 2000U)) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND,
                            "No photo yet: one is taken when an absence alert is sent");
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

#if WEB_EXPR_PAGES
/* ---- Expression tuning (Olivia Lam) ------------------------------------ */

/* "/expr" : live label, the crop the model sees, sliders, accuracy test */
static esp_err_t expr_page_handler(httpd_req_t *req)
{
    static const char html[] =
        "<!doctype html><html><head><meta name=viewport content='width=device-width'>"
        "<title>LOCKINA expressions</title><style>"
        "body{margin:0 auto;max-width:520px;padding:12px;background:#111;color:#eee;"
        "font-family:sans-serif}h2{margin:6px 0}img{width:192px;height:192px;"
        "image-rendering:pixelated;border:1px solid #444}"
        ".row{display:flex;gap:12px;align-items:center}.bar{height:14px;background:#333;"
        "margin:3px 0;position:relative}.bar i{position:absolute;left:50%;top:0;bottom:0;"
        "background:#6af}.bar b{position:absolute;top:-2px;bottom:-2px;width:2px;"
        "background:#f80}label{display:block;margin:10px 0 2px}input[type=range]{width:100%}"
        "button{margin:4px 4px 4px 0;padding:10px 12px;font-size:15px;border:0;"
        "border-radius:6px;background:#345;color:#eee}button.on{background:#0a6}"
        "table{border-collapse:collapse;margin-top:6px}td,th{border:1px solid #444;"
        "padding:4px 8px;text-align:center}small{color:#999}</style></head><body>"
        "<h2>LOCKINA expressions</h2>"
        "<div class=row><img id=crop><div><h2 id=lab>...</h2>"
        "<div id=st></div><small id=info></small></div></div>"
        "<p>happy vs neutral <small id=dh></small></p><div class=bar><i id=bh></i><b id=mh></b></div>"
        "<p>upset vs neutral <small id=du></small></p><div class=bar><i id=bu></i><b id=mu></b></div>"
        "<small>blue = how far the face beats neutral, orange = the margin it must pass</small>"
        "<label>Happy margin <b id=vh></b> <small>(higher = harder to trigger)</small></label>"
        "<input type=range id=h min=0 max=100>"
        "<label>Upset margin <b id=vu></b></label><input type=range id=u min=0 max=100>"
        "<label>Steady: <b id=vn></b> of the last <b id=vo></b> frames must agree</label>"
        "<input type=range id=n min=1 max=8><input type=range id=o min=1 max=8>"
        "<p><button onclick=send()>Apply</button><small id=saved></small></p>"
        "<h2>Accuracy test</h2><small>Click one, hold that face at the camera until it "
        "counts 10 frames. Then the next one.</small><br>"
        "<button id=b0 onclick=test(0)>Happy</button><button id=b1 onclick=test(1)>Neutral</button>"
        "<button id=b2 onclick=test(2)>Upset</button><button onclick=reset()>Reset</button>"
        "<table><tr><th>made / seen</th><th>happy</th><th>neutral</th><th>upset</th></tr>"
        "<tr><th>happy</th><td id=c00>0</td><td id=c01>0</td><td id=c02>0</td></tr>"
        "<tr><th>neutral</th><td id=c10>0</td><td id=c11>0</td><td id=c12>0</td></tr>"
        "<tr><th>upset</th><td id=c20>0</td><td id=c21>0</td><td id=c22>0</td></tr></table>"
        "<p id=acc></p>"
        "<script>const N=['happy','neutral','upset'],C=['#fd4','#ccc','#f66'];"
        "let last=-1,mode=-1,left=0,M=[[0,0,0],[0,0,0],[0,0,0]],init=0;"
        "const $=i=>document.getElementById(i);"
        "function pos(v){return Math.max(0,Math.min(100,50+v*0.4))+'%'}"
        "function show(){vh.textContent=h.value;vu.textContent=u.value;vn.textContent=n.value;vo.textContent=o.value}"
        "['h','u','n','o'].forEach(k=>$(k).oninput=show);"
        "function send(){if(+n.value>+o.value)n.value=o.value;show();"
        "fetch('/expr/set?h='+h.value+'&u='+u.value+'&n='+n.value+'&o='+o.value)"
        ".then(()=>saved.textContent=' applied until reboot - note the numbers to make them the default')}"
        "function test(c){mode=c;left=10;[0,1,2].forEach(k=>$('b'+k).className=k==c?'on':'')}"
        "function reset(){M=[[0,0,0],[0,0,0],[0,0,0]];draw()}"
        "function draw(){let ok=0,t=0;for(let a=0;a<3;a++)for(let b=0;b<3;b++){"
        "$('c'+a+b).textContent=M[a][b];t+=M[a][b];if(a==b)ok+=M[a][b]}"
        "acc.textContent=t?('correct '+ok+'/'+t+' = '+Math.round(100*ok/t)+'%'):''}"
        "function tick(d){if(!init){h.value=d.margin_happy;u.value=d.margin_upset;"
        "n.value=d.need;o.value=d.of;show();init=1}"
        "lab.textContent=d.face?N[d.stable]:'no face';lab.style.color=d.face?C[d.stable]:'#888';"
        "st.textContent='this frame: '+(d.face?N[d.label]:'-');"
        "info.textContent='scores '+d.score.join(', ')+' | '+d.last_ms+' ms | frames '+d.frames;"
        "dh.textContent=d.d_happy;du.textContent=d.d_upset;"
        "bh.style.left=pos(Math.min(0,d.d_happy));bh.style.right=(100-parseFloat(pos(Math.max(0,d.d_happy))))+'%';"
        "bu.style.left=pos(Math.min(0,d.d_upset));bu.style.right=(100-parseFloat(pos(Math.max(0,d.d_upset))))+'%';"
        "mh.style.left=pos(d.margin_happy);mu.style.left=pos(d.margin_upset);"
        "if(d.frames!=last){last=d.frames;crop.src='/expr/crop.bmp?'+d.frames;"
        "if(mode>=0&&left>0&&d.face){M[mode][d.label]++;left--;draw();"
        "if(!left){$('b'+mode).className='';mode=-1}}}}"
        "setInterval(()=>fetch('/expr.json').then(r=>r.json()).then(tick).catch(()=>{}),400)"
        "</script></body></html>";
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
}

/* "/expr.json" */
static esp_err_t expr_json_handler(httpd_req_t *req)
{
    char json[320];
    expression_t e = expression_get();
    int n = snprintf(json, sizeof json,
                     "{\"face\":%s,\"label\":%u,\"stable\":%u,\"score\":[%d,%d,%d],"
                     "\"d_happy\":%d,\"d_upset\":%d,\"margin_happy\":%ld,"
                     "\"margin_upset\":%ld,\"need\":%u,\"of\":%u,\"frames\":%lu,"
                     "\"faces\":%lu,\"last_ms\":%lu}",
                     e.face ? "true" : "false", e.label, e.stable, e.score[0],
                     e.score[1], e.score[2], e.d_happy, e.d_upset,
                     (long)e.margin_happy, (long)e.margin_upset, e.need, e.of,
                     (unsigned long)e.frames, (unsigned long)e.faces,
                     (unsigned long)e.last_ms);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json, n);
}

static long query_long(const char *query, const char *key, long fallback)
{
    char value[12];
    if (httpd_query_key_value(query, key, value, sizeof value) != ESP_OK) {
        return fallback;
    }
    return strtol(value, NULL, 10);
}

/* "/expr/set?h=&u=&n=&o=" : margins and steadiness, until the next reboot */
static esp_err_t expr_set_handler(httpd_req_t *req)
{
    char query[96];
    expression_t e = expression_get();
    if (httpd_req_get_url_query_str(req, query, sizeof query) == ESP_OK) {
        long h = query_long(query, "h", (long)e.margin_happy);
        long u = query_long(query, "u", (long)e.margin_upset);
        long need = query_long(query, "n", (long)e.need);
        long of = query_long(query, "o", (long)e.of);
        expression_set((int32_t)h, (int32_t)u, (need < 1) ? 1U : (uint32_t)need,
                       (of < 1) ? 1U : (uint32_t)of);
    }
    return httpd_resp_sendstr(req, "ok");
}

/* "/expr/crop.bmp" : the 96x96 grey crop as an 8-bit bmp */
static esp_err_t expr_crop_handler(httpd_req_t *req)
{
    /* 54 header + 1024 palette + 96x96, rows already 4-byte aligned.
     * psram, allocated once - internal ram is what wifi runs on
     */
    static uint8_t *bmp;
    static uint8_t *pixels;
    const uint32_t size = 54U + 1024U + EXPR_CROP_BYTES;
    if (bmp == NULL) {
        bmp = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
        pixels = heap_caps_malloc(EXPR_CROP_BYTES, MALLOC_CAP_SPIRAM);
    }
    if ((bmp == NULL) || (pixels == NULL)) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    (void)expression_crop_copy(pixels);
    const uint32_t offset = 54U + 1024U;
    memset(bmp, 0, 54U);
    bmp[0] = 'B';
    bmp[1] = 'M';
    for (uint32_t k = 0U; k < 4U; ++k) {
        bmp[2U + k] = (uint8_t)(size >> (8U * k));
        bmp[10U + k] = (uint8_t)(offset >> (8U * k));
    }
    bmp[14] = 40U;
    bmp[18] = 96U;
    bmp[22] = 96U;
    bmp[26] = 1U;
    bmp[28] = 8U;
    for (uint32_t i = 0U; i < 256U; ++i) {
        uint8_t *p = &bmp[54U + (4U * i)];
        p[0] = (uint8_t)i;
        p[1] = (uint8_t)i;
        p[2] = (uint8_t)i;
        p[3] = 0U;
    }
    /* bmp rows go bottom-up */
    for (uint32_t y = 0U; y < 96U; ++y) {
        memcpy(&bmp[offset + ((95U - y) * 96U)], &pixels[y * 96U], 96U);
    }
    httpd_resp_set_type(req, "image/bmp");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)bmp, (ssize_t)size);
}
#endif /* WEB_EXPR_PAGES */

/* "/stream" : MJPEG video, runs until the browser disconnects */
static esp_err_t stream_handler(httpd_req_t *req)
{
    char hdr[128];
    uint8_t *copy=heap_caps_malloc(LAST_CAPTURE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!copy) { httpd_resp_send_500(req);return ESP_ERR_NO_MEM; }
    esp_err_t res=httpd_resp_set_type(req,"multipart/x-mixed-replace;boundary=" BOUNDARY);
    httpd_resp_set_hdr(req,"Access-Control-Allow-Origin","*");
    while(res==ESP_OK) {
        /* Slow browsers never retain the camera driver's frame buffers. */
        camera_fb_t *fb=camera_frame_take(250U);
        if(!fb) { vTaskDelay(pdMS_TO_TICKS(20));continue; }
        size_t length=fb->len;
        bool fits=length<=LAST_CAPTURE_BYTES;
        if(fits) memcpy(copy,fb->buf,length);
        camera_frame_put(fb);
        if(!fits) { res=ESP_FAIL;break; }
        int n=snprintf(hdr,sizeof hdr,"\r\n--" BOUNDARY "\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",(unsigned)length);
        res=httpd_resp_send_chunk(req,hdr,n);
        if(res==ESP_OK) res=httpd_resp_send_chunk(req,(const char *)copy,(ssize_t)length);
        vTaskDelay(pdMS_TO_TICKS(40));
    }
    free(copy);return res;
}

/* Two servers so the endless stream on :81 doesn't block the page on :80 */
void web_start(void)
{
    httpd_handle_t web = NULL, stream = NULL;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    /* 4 of Belle's pages + 4 expression pages - the default 8 is exactly full */
    cfg.max_uri_handlers = 12;
    /* the /expr page polls - without purging, dropped phone-hotspot
     * connections piled up until accept failed (ENFILE, xiao_expr.log)
     */
    cfg.lru_purge_enable = true;
    if (httpd_start(&web, &cfg) == ESP_OK) {
        httpd_uri_t index = { .uri = "/", .method = HTTP_GET, .handler = index_handler };
        httpd_uri_t capture = { .uri = "/capture", .method = HTTP_GET, .handler = capture_handler };
        httpd_uri_t last = { .uri = "/last.jpg", .method = HTTP_GET, .handler = last_handler };
        httpd_register_uri_handler(web, &index);
        httpd_register_uri_handler(web, &capture);
        httpd_register_uri_handler(web, &last);
        httpd_uri_t presence = { .uri = "/presence", .method = HTTP_GET, .handler = presence_handler };
        httpd_register_uri_handler(web, &presence);
#if WEB_EXPR_PAGES
        httpd_uri_t ep = { .uri = "/expr", .method = HTTP_GET, .handler = expr_page_handler };
        httpd_uri_t ej = { .uri = "/expr.json", .method = HTTP_GET, .handler = expr_json_handler };
        httpd_uri_t es = { .uri = "/expr/set", .method = HTTP_GET, .handler = expr_set_handler };
        httpd_uri_t ec = { .uri = "/expr/crop.bmp", .method = HTTP_GET, .handler = expr_crop_handler };
        httpd_register_uri_handler(web, &ep);
        httpd_register_uri_handler(web, &ej);
        httpd_register_uri_handler(web, &es);
        httpd_register_uri_handler(web, &ec);
#endif
    }

    cfg.server_port = 81;
    cfg.ctrl_port += 1;
    if (httpd_start(&stream, &cfg) == ESP_OK) {
        httpd_uri_t s = { .uri = "/stream", .method = HTTP_GET, .handler = stream_handler };
        httpd_register_uri_handler(stream, &s);
    }
}
