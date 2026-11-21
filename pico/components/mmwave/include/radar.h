#ifndef RADAR_H
#define RADAR_H

/* LD2450 radar on UART1 (radar_task in Week 6 Section 3).
 * The UART1 RX ISR only copies bytes into a 1024-byte ring and counts
 * overflow. radar_poll drains the ring into ld2450_feed. Receive only:
 * nothing is ever sent to the radar.
 */

#include <stdbool.h>
#include <stdint.h>
#include "ld2450.h"

typedef struct {
    uint32_t bytes;
    uint32_t frames;
    uint32_t bad_frames;      /* header matched, tail wrong */
    uint32_t overflow_bytes;  /* ring full in the ISR */
    uint32_t ring_high_water;
    uint32_t reports_dropped; /* report queue overwritten unread */
    uint32_t fps;             /* frames in the last full second */
    uint32_t faults;
    uint32_t fault_ms_total;  /* silent time of faults that ended */
    uint32_t fault_ms_max;    /* longest one, from the last frame */
    bool online;
} radar_stats_t;

void radar_init(void);
void radar_poll(uint64_t now_us);

/* Pops the oldest unread report. Returns false if none is waiting. */
bool radar_next_report(ld2450_report_t *report, uint64_t *t_us);

radar_stats_t radar_stats(void);
void radar_reset_stats(void);

#endif
