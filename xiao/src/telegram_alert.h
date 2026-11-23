#ifndef TELEGRAM_ALERT_H
#define TELEGRAM_ALERT_H
#include "lockina_progress.h"
bool telegram_alert_start(void);
void telegram_alert_log_last_result(void);
bool telegram_alert_enqueue(uint32_t episode_id);
/* Called only by link task. Returns existing state for repeated requests.
 * summary: FR26 end-of-session message, sent as text with no photo.
 */
uint8_t telegram_alert_submit(const ll_progress_t *progress,uint8_t req_id,bool summary);
void link_post_notify_status(uint32_t episode_id,uint8_t req_id,uint8_t status);
/* Called from the Wi-Fi event handler; saved with a network-stage failure. */
void telegram_alert_note_wifi_reason(uint8_t reason);
#endif
