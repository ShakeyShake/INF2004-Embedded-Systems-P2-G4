#ifndef SECRETS_H
#define SECRETS_H
/* Copy this file to secrets.h (gitignored) and fill in a 2.4 GHz network.
 * The password is never printed by the firmware.
 */
#define WIFI_SSID "your-2.4GHz-network"
#define WIFI_PASS "your-password"
/* Telegram absence alert (optional). Without these the alert reports
 * FAILED. Never commit real values.
 */
#define TELEGRAM_BOT_TOKEN ""
#define TELEGRAM_CHAT_ID ""
#endif
