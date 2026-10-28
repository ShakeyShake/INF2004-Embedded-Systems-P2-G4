#include <stdio.h>
#include <string.h>
#include "hardware/structs/vreg_and_chip_reset.h"
#include "hardware/watchdog.h"
#include "health.h"
#include "lockina_config.h"

/* scratch[4..7] belong to the SDK and boot ROM; we use 0..3. */
#define SCRATCH_MAGIC 0x4C4B4E41U /* "LKNA" */

typedef struct {
    const char *name;
    uint64_t last_us;
} module_t;

static module_t modules[HEALTH_MAX_MODULES];
static unsigned int module_count;
static health_stats_t stats;
static uint64_t last_poll_us;
static uint64_t next_feed_us;
static bool watchdog_running;

reset_info_t health_boot(void)
{
    reset_info_t info;
    uint32_t chip = vreg_and_chip_reset_hw->chip_reset;

    if (watchdog_caused_reboot()) {
        info.reason = watchdog_enable_caused_reboot() ? RESET_WATCHDOG
                                                      : RESET_SOFTWARE;
    } else if ((chip & VREG_AND_CHIP_RESET_CHIP_RESET_HAD_PSM_RESTART_BITS)
               != 0U) {
        info.reason = RESET_DEBUGGER;
    } else if ((chip & VREG_AND_CHIP_RESET_CHIP_RESET_HAD_RUN_BITS) != 0U) {
        info.reason = RESET_RUN_PIN;
    } else if ((chip & VREG_AND_CHIP_RESET_CHIP_RESET_HAD_POR_BITS) != 0U) {
        info.reason = RESET_POWER_ON;
    } else {
        info.reason = RESET_UNKNOWN;
    }
    /* Scratch registers clear on power-on and survive other resets. */
    if (watchdog_hw->scratch[0] != SCRATCH_MAGIC) {
        watchdog_hw->scratch[0] = SCRATCH_MAGIC;
        watchdog_hw->scratch[1] = 0U;
        watchdog_hw->scratch[2] = 0U;
        watchdog_hw->scratch[3] = 0U;
    }
    watchdog_hw->scratch[1] += 1U;
    if (info.reason == RESET_WATCHDOG) {
        watchdog_hw->scratch[2] += 1U;
    }
    info.boots = watchdog_hw->scratch[1];
    info.watchdog_resets = watchdog_hw->scratch[2];
    return info;
}

const char *health_reset_name(reset_reason_t reason)
{
    switch (reason) {
    case RESET_POWER_ON: return "POWER_ON_OR_BROWNOUT";
    case RESET_RUN_PIN:  return "RUN_PIN";
    case RESET_WATCHDOG: return "WATCHDOG_TIMEOUT";
    case RESET_SOFTWARE: return "SOFTWARE_REBOOT";
    case RESET_DEBUGGER: return "DEBUGGER";
    default:             return "UNKNOWN";
    }
}

void health_start_watchdog(void)
{
    /* pause_on_debug = true so a halted debugger does not reset us. */
    watchdog_enable(WATCHDOG_TIMEOUT_MS, true);
    watchdog_running = true;
}

int health_register(const char *name)
{
    if (module_count >= HEALTH_MAX_MODULES) {
        return -1;
    }
    modules[module_count].name = name;
    modules[module_count].last_us = 0U;
    return (int)module_count++;
}

void health_checkin(int id, uint64_t now_us)
{
    if ((id >= 0) && ((unsigned int)id < module_count)) {
        modules[id].last_us = now_us;
    }
}

void health_poll(uint64_t now_us)
{
    if (last_poll_us != 0U) {
        uint64_t gap = now_us - last_poll_us;
        uint32_t gap_us = (gap > 0xFFFFFFFFU) ? 0xFFFFFFFFU : (uint32_t)gap;
        if (gap_us > stats.loop_max_us) {
            stats.loop_max_us = gap_us;
        }
        if (gap_us > LOOP_BUDGET_US) {
            ++stats.loops_over_budget;
        }
    }
    last_poll_us = now_us;
    if (!watchdog_running || (now_us < next_feed_us)) {
        return;
    }
    /* Check four times per second; feed only if nobody is late. */
    next_feed_us = now_us + 250000U;
    for (unsigned int index = 0U; index < module_count; ++index) {
        if ((now_us - modules[index].last_us) > HEALTH_CHECKIN_US) {
            ++stats.starved;
            stats.last_late = modules[index].name;
            return;
        }
    }
    watchdog_update();
    ++stats.feeds;
}

void health_set_marker(uint32_t value)
{
    watchdog_hw->scratch[3] = value;
}

uint32_t health_get_marker(void)
{
    return watchdog_hw->scratch[3];
}

health_stats_t health_stats(void)
{
    return stats;
}

void health_reset_loop_max(void)
{
    stats.loop_max_us = 0U;
    stats.loops_over_budget = 0U;
}

void health_print_unconfirmed(void)
{
    puts("WARNING: unconfirmed hardware values (lockina_config.h):");
    printf("  servo pins pan=GP%u tilt=GP%u, directions and centres"
           " (run S7)\n", SERVO_PAN_PIN, SERVO_TILT_PIN);
    printf("  gesture INT polarity, assumed active %s (run S5)\n",
           GESTURE_INT_ACTIVE_LOW ? "low" : "high");
    printf("  display SPI clock %u Hz (run S1)\n",
           (unsigned int)DISPLAY_SPI_HZ);
    printf("  tilt limit +/-%d ddeg; radar offset %d ddeg, sign %d\n",
           SERVO_TILT_LIMIT_DDEG, RADAR_TO_PAN_OFFSET_DDEG,
           RADAR_TO_PAN_SIGN);
    puts("  power bank behaviour with two servos and the radar (P1, P8)");
}
