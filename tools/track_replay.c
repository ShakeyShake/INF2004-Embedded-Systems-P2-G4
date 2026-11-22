/* replays a lockina_track_tune log through the real tracker.c on the laptop.
 * driven by tools/track_tune.py - run that, not this.
 *
 *   track_replay LOG [key=value ...]    keys: deadband confirm period min_samples
 *       settle fast spread gate lock follow follow_ms deg_s live
 *
 * record logs: the servo is simulated (constant speed, same blanking as the robot).
 * live logs (live=1): heading comes from the W lines, nothing is simulated.
 * prints one SEG line per step: idx name moves first_move_ms final truth n_truth
 */
#define _DEFAULT_SOURCE   /* M_PI under -std=c99 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ld2450.h"
#include "tracker.h"

#define MAX_TRUTH 2048
#define MAX_STEPS 16

typedef struct {
    char name[32];
    uint32_t start_ms;
    uint32_t end_ms;
    uint32_t moves;
    int32_t first_move_ms;
    int32_t final_ddeg;
    int32_t start_ddeg;         /* head when the step began */
    int32_t truth[MAX_TRUTH];
    uint32_t truth_t[MAX_TRUTH];
    uint32_t n;
} seg_t;

static seg_t segs[MAX_STEPS];
static int nseg = -1;

/* rotate a radar point by ddeg (positive = bearing increases). laptop tool - floats are fine here */
static void rotate(int x, int y, double ddeg, int16_t *ox, int16_t *oy)
{
    double r = sqrt((double)x * x + (double)y * y);
    double a = atan2((double)x, (double)y) + (ddeg / 10.0) * (M_PI / 180.0);
    *ox = (int16_t)lround(r * sin(a));
    *oy = (int16_t)lround(r * cos(a));
}

static int cmp_i32(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a;
    int32_t y = *(const int32_t *)b;
    return (x > y) - (x < y);
}

static int32_t cfg_get(const char *line, const char *key, int32_t fallback)
{
    char pat[40];
    snprintf(pat, sizeof pat, " %s=", key);
    const char *p = strstr(line, pat);
    return p ? (int32_t)strtol(p + strlen(pat), NULL, 10) : fallback;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: track_replay LOG [key=value ...]\n");
        return 2;
    }
    FILE *f = fopen(argv[1], "r");
    if (!f) {
        perror(argv[1]);
        return 2;
    }

    /* defaults = lockina_config.h at the time of writing, the log's C line wins */
    tracker_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.min_range_mm = 300; cfg.max_range_mm = 2500; cfg.speed_min_cm_s = 5;
    cfg.radar_sign = 1; cfg.limit_ddeg = 300; cfg.deadband_ddeg = 100;
    cfg.min_samples = 4U; cfg.confirm_windows = 2U; cfg.period_us = 500000U;
    cfg.settle_us = 250000U; cfg.return_us = 10000000U; cfg.return_enabled = true;
    int32_t deg_s = 90;
    int live = 0;
    int32_t truth_min_mm = 200;

    char line[512];
    long data_start = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == 'C' && line[1] == ' ') {
            cfg.deadband_ddeg = cfg_get(line, "deadband", cfg.deadband_ddeg);
            cfg.confirm_windows = (uint32_t)cfg_get(line, "confirm", (int32_t)cfg.confirm_windows);
            cfg.period_us = (uint32_t)cfg_get(line, "period", (int32_t)(cfg.period_us / 1000U)) * 1000U;
            cfg.min_samples = (uint32_t)cfg_get(line, "min_samples", (int32_t)cfg.min_samples);
            cfg.settle_us = (uint32_t)cfg_get(line, "settle", (int32_t)(cfg.settle_us / 1000U)) * 1000U;
            cfg.fast_offset_ddeg = cfg_get(line, "fast", 0);
            cfg.max_spread_ddeg = cfg_get(line, "spread", 0);
            cfg.gate_ddeg = cfg_get(line, "gate", 0);
            cfg.lock_us = (uint32_t)cfg_get(line, "lock", 0) * 1000U;
            cfg.follow_up_ddeg = cfg_get(line, "follow", 0);
            cfg.follow_up_us = (uint32_t)cfg_get(line, "follow_ms", 0) * 1000U;
            cfg.deadband_mm = cfg_get(line, "deadband_mm", 0);
            cfg.deadband_min_ddeg = cfg_get(line, "deadband_min", 0);
            cfg.radar_sign = cfg_get(line, "sign", cfg.radar_sign);
            cfg.radar_offset_ddeg = cfg_get(line, "offset", 0);
            /* logs from before 2026-11-21 have no on_head field = radar on the base */
            cfg.radar_on_head = cfg_get(line, "on_head", 0) != 0;
            cfg.motion_arm_us = (uint32_t)cfg_get(line, "arm", 0) * 1000U;
            cfg.motion_min_reports = (uint32_t)cfg_get(line, "arm_reports", 0);
            cfg.limit_ddeg = cfg_get(line, "limit", cfg.limit_ddeg);
            cfg.min_range_mm = cfg_get(line, "min_mm", cfg.min_range_mm);
            cfg.max_range_mm = cfg_get(line, "max_mm", cfg.max_range_mm);
            cfg.speed_min_cm_s = cfg_get(line, "speed_min", cfg.speed_min_cm_s);
            cfg.return_us = (uint32_t)cfg_get(line, "return", (int32_t)(cfg.return_us / 1000U)) * 1000U;
            cfg.return_enabled = cfg_get(line, "return_on", 1) != 0;
            deg_s = cfg_get(line, "deg_s", deg_s);
            live = strstr(line, "mode=live") != NULL;
            data_start = ftell(f);
            break;
        }
    }

    /* command-line overrides for the sweep */
    for (int i = 2; i < argc; ++i) {
        char key[32];
        long v;
        if (sscanf(argv[i], "%31[^=]=%ld", key, &v) != 2) {
            continue;
        }
        if (!strcmp(key, "deadband")) cfg.deadband_ddeg = (int32_t)v;
        else if (!strcmp(key, "confirm")) cfg.confirm_windows = (uint32_t)v;
        else if (!strcmp(key, "period")) cfg.period_us = (uint32_t)v * 1000U;
        else if (!strcmp(key, "min_samples")) cfg.min_samples = (uint32_t)v;
        else if (!strcmp(key, "settle")) cfg.settle_us = (uint32_t)v * 1000U;
        else if (!strcmp(key, "fast")) cfg.fast_offset_ddeg = (int32_t)v;
        else if (!strcmp(key, "spread")) cfg.max_spread_ddeg = (int32_t)v;
        else if (!strcmp(key, "gate")) cfg.gate_ddeg = (int32_t)v;
        else if (!strcmp(key, "lock")) cfg.lock_us = (uint32_t)v * 1000U;
        else if (!strcmp(key, "follow")) cfg.follow_up_ddeg = (int32_t)v;
        else if (!strcmp(key, "follow_ms")) cfg.follow_up_us = (uint32_t)v * 1000U;
        else if (!strcmp(key, "deadband_mm")) cfg.deadband_mm = (int32_t)v;
        else if (!strcmp(key, "deadband_min")) cfg.deadband_min_ddeg = (int32_t)v;
        else if (!strcmp(key, "deg_s")) deg_s = (int32_t)v;
        else if (!strcmp(key, "live")) live = (int)v;
        else if (!strcmp(key, "on_head")) cfg.radar_on_head = v != 0;
        else if (!strcmp(key, "arm")) cfg.motion_arm_us = (uint32_t)v * 1000U;
        else if (!strcmp(key, "arm_reports")) cfg.motion_min_reports = (uint32_t)v;
        else if (!strcmp(key, "min_mm")) cfg.min_range_mm = (int32_t)v;
        else if (!strcmp(key, "truth_min")) truth_min_mm = (int32_t)v;
        else if (!strcmp(key, "speed_min")) cfg.speed_min_cm_s = (int32_t)v;
        else fprintf(stderr, "unknown key %s\n", key);
    }
    fseek(f, data_start, SEEK_SET);

    tracker_t trk;
    int started = 0;
    int32_t cmd = 0;            /* commanded heading = motion_heading() on the robot */
    int32_t pos = 0;            /* simulated servo angle */
    uint32_t last_ms = 0U;

    while (fgets(line, sizeof line, f)) {
        unsigned long t = 0;
        if (line[0] == 'S') {
            char name[32] = "";
            int idx = 0;
            if (sscanf(line, "S %lu %d %31s", &t, &idx, name) != 3) continue;
            if (nseg >= 0) segs[nseg].end_ms = (uint32_t)t;
            if (nseg + 1 >= MAX_STEPS) break;
            ++nseg;
            memset(&segs[nseg], 0, sizeof segs[nseg]);
            snprintf(segs[nseg].name, sizeof segs[nseg].name, "%s", name);
            segs[nseg].start_ms = (uint32_t)t;
            segs[nseg].first_move_ms = -1;
            segs[nseg].start_ddeg = cmd;
            if (!started) {
                tracker_init(&trk, &cfg, (uint64_t)t * 1000U);
                started = 1;
                last_ms = (uint32_t)t;
            }
        } else if (line[0] == 'E') {
            if (sscanf(line, "E %lu", &t) == 1 && nseg >= 0) segs[nseg].end_ms = (uint32_t)t;
            break;
        } else if (line[0] == 'W' && live && nseg >= 0) {
            long n, med, spr, act, tgt, head;
            if (sscanf(line, "W %lu %ld %ld %ld %ld %ld %ld", &t, &n, &med, &spr, &act, &tgt, &head) != 7) continue;
            if (act != 0) {
                cmd = (int32_t)tgt;
                ++segs[nseg].moves;
                if (segs[nseg].first_move_ms < 0) segs[nseg].first_move_ms = (int32_t)(t - segs[nseg].start_ms);
            } else {
                cmd = (int32_t)head;
            }
        } else if (line[0] == 'R' && started && nseg >= 0) {
            ld2450_report_t rep;
            int v[14];
            memset(&rep, 0, sizeof rep);
            v[13] = 0;   /* head angle - absent in older logs (head was at 0 or radar on the base) */
            int got = sscanf(line, "R %lu %d %d %d %d %d %d %d %d %d %d %d %d %d %d", &t,
                             &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
                             &v[8], &v[9], &v[10], &v[11], &v[12], &v[13]);
            if (got < 14) continue;
            /* everything below works in base coordinates. an on-head radar measured
             * from where the head pointed when the line was logged - undo that first
             */
            double head_logged = cfg.radar_on_head ? v[13] : 0.0;
            for (int i = 0; i < 3; ++i) {
                rotate(v[i * 4], v[i * 4 + 1], cfg.radar_sign * head_logged,
                       &rep.targets[i].x_mm, &rep.targets[i].y_mm);
                rep.targets[i].speed_cm_s = (int16_t)v[i * 4 + 2];
                rep.targets[i].present = v[i * 4 + 3] != 0;
            }
            uint64_t now = (uint64_t)t * 1000U;

            /* ground truth: where the user really is, regardless of what the tracker does */
            ld2450_target_t tt;
            seg_t *s = &segs[nseg];
            /* own range floor - with the swept min_mm a seat closer than the limit
             * had no truth, so ignoring the user scored as perfect */
            tracker_cfg_t truth_cfg = cfg;
            truth_cfg.min_range_mm = truth_min_mm;
            if (tracker_pick(&truth_cfg, &rep, &tt) && s->n < MAX_TRUTH) {
                int32_t b = cfg.radar_sign * tracker_bearing_ddeg(tt.x_mm, tt.y_mm) + cfg.radar_offset_ddeg;
                if (b > cfg.limit_ddeg) b = cfg.limit_ddeg;
                if (b < -cfg.limit_ddeg) b = -cfg.limit_ddeg;
                s->truth[s->n] = b;
                s->truth_t[s->n] = (uint32_t)t;
                ++s->n;
            }

            if (live) {
                /* live log - the robot already decided, heading comes from the W lines */
                last_ms = (uint32_t)t;
                continue;
            }

            /* simulated servo at deg_s, then the same calls the firmware makes */
            int32_t step = (int32_t)(((int64_t)deg_s * 10 * (int64_t)(t - last_ms)) / 1000);
            last_ms = (uint32_t)t;
            if (pos < cmd) pos = (pos + step > cmd) ? cmd : pos + step;
            else if (pos > cmd) pos = (pos - step < cmd) ? cmd : pos - step;
            int moving = pos != cmd;
            if (moving) tracker_note_motion(&trk, now);
            if (cfg.radar_on_head) {
                /* what the radar would have seen with the head at the simulated angle.
                 * can't fake the ghost targets a real head move makes - settle/arm
                 * still need a live run to prove them
                 */
                for (int i = 0; i < 3; ++i) {
                    rotate(rep.targets[i].x_mm, rep.targets[i].y_mm,
                           -(double)cfg.radar_sign * pos,
                           &rep.targets[i].x_mm, &rep.targets[i].y_mm);
                }
                tracker_set_head(&trk, pos);
            }
            tracker_feed(&trk, &rep, moving != 0, now);
            int32_t target = 0;
            tracker_action_t a = tracker_decide(&trk, cmd, &target, now);
            if (a != TRACK_HOLD) {
                cmd = target;
                ++s->moves;
                if (s->first_move_ms < 0) s->first_move_ms = (int32_t)(t - s->start_ms);
            }
        }
        if (nseg >= 0) segs[nseg].final_ddeg = cmd;
    }
    fclose(f);

    for (int i = 0; i <= nseg; ++i) {
        seg_t *s = &segs[i];
        /* truth = median of the second half of the step - first half is the person still moving */
        uint32_t half = s->start_ms + ((s->end_ms - s->start_ms) / 2U);
        int32_t tail[MAX_TRUTH];
        uint32_t m = 0U;
        for (uint32_t k = 0U; k < s->n; ++k) {
            if (s->truth_t[k] >= half) tail[m++] = s->truth[k];
        }
        int32_t truth = 0;
        if (m > 0U) {
            qsort(tail, m, sizeof tail[0], cmp_i32);
            truth = tail[m / 2U];
        }
        printf("SEG %d %s %u %d %d %d %u %d\n", i, s->name, s->moves, s->first_move_ms,
               s->final_ddeg, truth, m, s->start_ddeg);
    }
    return 0;
}
