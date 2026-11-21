/* Replays a lockina_main log through the radar presence rule on the PC.
 *
 * Needs a log recorded with RADAR_RAW_LOG 1 (R lines). Uses the presence
 * settings from pico/include/lockina_config.h, so a rule or setting
 * change can be checked against a recorded hour in a second.
 *
 * Build and run (from the project folder):
 *   gcc -std=c99 -O1 -Ipico/include -Ipico/components/mmwave/include \
 *       -Ipico/components/gesture/include tools/presence_replay.c \
 *       pico/components/mmwave/src/radar_presence.c -o build-host/presence_replay
 *   build-host/presence_replay logs/test3_hour4.log
 *
 * Prints every time the radar alone went from present to absent while
 * the radar was not blanked, then totals.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "lockina_config.h"
#include "radar_presence.h"

static void clock_text(const char *line, char *out, size_t n)
{
    /* serial_bridge lines start with HH:MM:SS */
    size_t len = 0U;
    while ((len < 8U) && (line[len] != '\0') && (len + 1U < n)) {
        out[len] = line[len];
        ++len;
    }
    out[len] = '\0';
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: presence_replay <log>\n");
        return 2;
    }
    FILE *f = fopen(argv[1], "r");
    if (f == NULL) {
        perror(argv[1]);
        return 2;
    }
    radar_presence_cfg_t cfg;
    cfg.min_range_mm = PRESENCE_MIN_RANGE_MM;
    cfg.max_range_mm = PRESENCE_MAX_RANGE_MM;
    cfg.side_margin_mm = PRESENCE_SIDE_MARGIN_MM;
    cfg.speed_min_cm_s = PRESENCE_SPEED_MIN_CM_S;
    cfg.still_radius_mm = PRESENCE_STILL_RADIUS_MM;
    cfg.seen_hold_us = PRESENCE_RADAR_HOLD_MS * 1000ULL;
    cfg.still_max_us = PRESENCE_STILL_MAX_MS * 1000ULL;
    cfg.stale_us = PRESENCE_STALE_MS * 1000ULL;
    cfg.reacquire_mm = PRESENCE_REACQUIRE_MM;
    cfg.remember_us = PRESENCE_REMEMBER_MS * 1000ULL;
    radar_presence_t p;
    radar_presence_init(&p, &cfg);

    char line[512];
    uint32_t reports = 0U;
    uint32_t drops = 0U;
    uint64_t absent_us = 0U;
    uint64_t blank_start_us = 0U;
    uint64_t last_us = 0U;
    bool present = false;
    bool started = false;
    while (fgets(line, sizeof(line), f) != NULL) {
        const char *r = strstr(line, " R ");
        if (r == NULL) {
            continue;
        }
        uint32_t ms = 0U;
        int quiet = 0;
        int v[12];
        if (sscanf(r, " R %" SCNu32 " %d %d %d %d %d %d %d %d %d %d %d %d %d",
                   &ms, &quiet, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                   &v[6], &v[7], &v[8], &v[9], &v[10], &v[11]) != 14) {
            continue;
        }
        uint64_t now = (uint64_t)ms * 1000ULL;
        if (started && (now < last_us)) {
            /* board restarted: start again */
            radar_presence_init(&p, &cfg);
            present = false;
            blank_start_us = 0U;
        }
        started = true;
        if (present && (now > last_us)) {
            /* nothing */
        } else if (!present && (now > last_us) && (reports > 0U)) {
            absent_us += now - last_us;
        }
        last_us = now;
        ld2450_report_t rep;
        memset(&rep, 0, sizeof(rep));
        for (int i = 0; i < 3; ++i) {
            rep.targets[i].x_mm = (int16_t)v[i * 4];
            rep.targets[i].y_mm = (int16_t)v[i * 4 + 1];
            rep.targets[i].speed_cm_s = (int16_t)v[i * 4 + 2];
            rep.targets[i].present = (v[i * 4 + 3] != 0);
        }
        ++reports;
        if (!quiet) {
            if (blank_start_us == 0U) {
                blank_start_us = now;
            }
            continue;     /* blanked: main.c does not feed presence */
        }
        if (blank_start_us != 0U) {
            radar_presence_pause(&p, now - blank_start_us);
            blank_start_us = 0U;
        }
        radar_presence_feed(&p, &rep, now);
        bool now_present = radar_presence_present(&p, now);
        if (present && !now_present) {
            char clock[16];
            clock_text(line, clock, sizeof(clock));
            ++drops;
            printf("%s drop  anchor=%" PRId32 "/%" PRId32 "\n", clock,
                   p.anchor_x_mm, p.anchor_y_mm);
        }
        present = now_present;
    }
    fclose(f);
    printf("reports=%" PRIu32 " drops=%" PRIu32 " absent_s=%" PRIu32
           " reacquired=%" PRIu32 "\n", reports, drops,
           (uint32_t)(absent_us / 1000000ULL), p.reacquired);
    return 0;
}
