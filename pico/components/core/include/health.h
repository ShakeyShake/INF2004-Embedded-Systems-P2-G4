#ifndef HEALTH_H
#define HEALTH_H

/* Watchdog and module health (mirrors WDT_FLG in Week 6 Section 4).
 * Every module registers once and checks in on each poll. The 4 s
 * hardware watchdog is fed only while every registered module has
 * checked in within HEALTH_CHECKIN_US.
 */

#include <stdbool.h>
#include <stdint.h>

#define HEALTH_MAX_MODULES 16U

typedef enum {
    RESET_POWER_ON = 0,   /* power-on or brown-out (HAD_POR) */
    RESET_RUN_PIN,        /* RUN pin pulled low */
    RESET_WATCHDOG,       /* our 4 s watchdog expired */
    RESET_SOFTWARE,       /* watchdog_reboot(), e.g. picotool reboot */
    RESET_DEBUGGER,
    RESET_UNKNOWN
} reset_reason_t;

typedef struct {
    reset_reason_t reason;
    uint32_t boots;            /* since power-on, kept in scratch[0..1] */
    uint32_t watchdog_resets;  /* since power-on, kept in scratch[2] */
} reset_info_t;

/* Reads the reset cause and updates the scratch counters. Call first. */
reset_info_t health_boot(void);
const char *health_reset_name(reset_reason_t reason);

/* Starts the hardware watchdog. Call after the slow boot-time init. */
void health_start_watchdog(void);

/* Returns a module ID for health_checkin, or -1 if the table is full. */
int health_register(const char *name);
void health_checkin(int id, uint64_t now_us);

/* Call every loop: measures loop time and feeds the watchdog. */
void health_poll(uint64_t now_us);

typedef struct {
    uint32_t loop_max_us;      /* longest gap between health_poll calls */
    uint32_t loops_over_budget;
    uint32_t feeds;
    uint32_t starved;          /* feed checks where a module was late */
    const char *last_late;     /* name of the last module that was late */
} health_stats_t;

health_stats_t health_stats(void);
void health_reset_loop_max(void);
/* scratch[3]: survives watchdog and software resets (not power-on), so
 * a long test can find out after a reset that it was interrupted.
 */
void health_set_marker(uint32_t value);
uint32_t health_get_marker(void);

/* Prints every TODO(confirm) value from lockina_config.h. */
void health_print_unconfirmed(void);

#endif
