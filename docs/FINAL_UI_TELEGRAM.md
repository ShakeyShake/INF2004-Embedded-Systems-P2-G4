# Jia Shin final UI and Telegram package

This handoff describes the firmware on `JS-final-ui-telegram`. See the [hardware checklist](FINAL_HARDWARE_TESTS.md) for follow-up tests and the [standalone Telegram test](TELEGRAM_STANDALONE.md) for isolating the hotspot and bot.

## What is implemented

- Pending absence uses 13.jpg. Suspended sensor fault uses 14.jpg.
- Stage 1 is levels 1 and 2. Stage 2 is levels 3 and 4. Stage 3 starts at level 5.
- Live XP and level labels are rendered by firmware into the bottom panel.
- New images are palette/RLE encoded with row indexes. The renderer decodes one 20-row strip, without a full framebuffer.
- Main and main-fast share this UI. The original component demos remain available.
- The Pico freezes four unsigned integers when absence is confirmed, then queues its request without blocking the session loop.
- XIAO prepares a fresh JPEG and sends one Telegram photo with a progress caption. If capture fails, the caption explicitly says Photo unavailable and is sent as text.
- Camera, detector, photo alerts and web streaming share a camera mutex. Camera driver buffers are returned before Telegram networking or web streaming sends.
- A one-owner enrolment and recognition path uses Espressif face models. Body detection and face detection both provide presence evidence, including faces close to the camera. Recognition changes the greeting, not study eligibility.
- Failed enrolment preserves the previous owner's database bank. Five matching face samples within 20 seconds are required before committing a replacement.
- Startup episode 42 injection is removed from main.c, regardless of the old local test flag.

## Verification and next steps

| Check | Result | Evidence or remaining work |
| --- | --- | --- |
| Builds and automated checks | PASS | Built Pico main, Pico main-fast and regular XIAO. All 11 host-test programs passed under Cortex-M emulation. Targeted tests covered cached and split HTTP replies, the retry limit and receipt migration and reuse. |
| Updated firmware on both boards | PASS | Verified the XIAO bootloader, partition table and application upload and the Pico main-fast UF2. On reboot the Pico restored 12,985 XP, reached level 217 and reported an active camera link. |
| Study and absence on main-fast | PASS | Touch started studying and updated the display in 62.737 ms. The Pico saved XP and reached pending, away, returned and ended. Hold A to end was verified in an earlier hardware trial. |
| Standalone Telegram text | PASS | The XIAO joined the Android hotspot, obtained IPv4, took current UTC from the laptop over USB and received HTTP 200 from Telegram. |
| Integrated Telegram photo | FAIL | Episode 1329 reached away. The Pico cleared the pending item after three distinct failed replies with zero sends. No message had appeared when the operator checked. The phone reported a hotspot client, but the Pico log cannot verify its identity or the sender's failing stage. |
| Photo caption, duplicate handling, and network recovery | NOT TESTED | Read the XIAO's saved `TELEGRAM_LAST` entry for episode 1329 over XIAO-only USB before triggering another alert. Use its stage and error to guide diagnosis. Earlier episode 1282 stopped at automatic clock sync before HTTPS despite capturing a JPEG. After a successful photo, compare the caption and check for a duplicate. |
| Remaining hardware checks | NOT TESTED | Verify same-session resume, owner enrolment and replacement, the 30-touch latency run, 20-alert soak, sensor fault recovery, long-session saves, the 1.8 m radar boundary and normal-time XP. See the hardware checklist for the full sequence. |

Local serial logs and test records stay under the ignored `logs/final-validation/` directory.

## Controls

Normal study controls remain the same. Touch starts or resumes. Hold A for 3 seconds ends the session.
B presses while studying retain their centre/tracking functions.

In WAITING or ENDED only, short B opens Owner setup. Tap once to proceed to the replacement warning, then tap again to confirm enrolment. This warning is always shown, even when no owner has been reported yet. B cancels. Do not use the enrolment menu during a study session.

Look at the camera with exactly one face in view. Samples are gathered from successive frames. Later samples must match the candidate's first sample. A timeout, multiple faces or failed storage does not erase the old committed owner.

Recognition needs two consecutive matching frames. The main screen can say Welcome back. No owner or an unrecognised face leaves the generic greeting and touch-to-study path available. This is a personalised greeting, not an authentication or access-control feature.

The setup screens are generated with firmware text. Existing registration artwork remains available in ui_preview but is not used as a false success indication.

## Shared protocol

NOTIFY_ABSENCE (0x13) now has exactly 16 payload bytes:

| Offset | Bytes | Field |
| --- | --- | --- |
| 0 | 4 | episode_id |
| 4 | 4 | session_study_s |
| 8 | 4 | total_xp |
| 12 | 4 | session_xp |

All fields are unsigned little-endian. Study time means confirmed time in this session, excluding pauses and rejected provisional absence time. Main-fast deliberately accelerates these study values by 60. It is not suitable for real-time study-duration acceptance tests.

The level rule is shared: level = 1 + total_xp / 60. The Pico build checks that its existing XP_PER_LEVEL agrees.

NOTIFY_SUMMARY (0x14, FR26) carries the same 16 bytes when a session ends, for any reason: Hold A, 30 min away, 5 min unanswered in RETURNED, or a suspended session timing out. The snapshot is taken before the session totals are cleared. Its episode_id comes from the same counter as absence alerts (one past the last episode, or the flash sequence after the end-of-session save, whichever is higher), so it never repeats an absence ID and the XIAO's duplicate guard covers it. It goes through the same Pico queue and retry rules, and gets the same NOTIFY_STATUS replies. The XIAO sends it as text only, with no photo. Which slots hold summaries is kept in RAM only, so the saved receipt format is unchanged.

NOTIFY_STATUS (0x24) has episode_id LE32 followed by one status byte:

| Value | Meaning |
| --- | --- |
| 0 | QUEUED |
| 1 | SENT, Telegram accepted the photo or text fallback |
| 2 | FAILED, safe to retry |
| 3 | UNCERTAIN, an upload may have arrived but no definitive reply was read |

The fourth status makes ambiguous delivery visible. The Pico stops automatic retries for that episode and prints a warning. It does not count UNCERTAIN as SENT. A user can check the Telegram chat before any manual resend. An exactly-once guarantee cannot be inferred from an HTTP timeout.

FACE (0x20) carries [format_version=1, action], where action is 1 identify, 2 enrol or 3 cancel. Recognition is continuous so identify is informational. IDENTITY (0x21) carries [status, samples, enrolled, format_version=1]. The constants are in lockina_progress.h. These frames and status frames use the link ACK/retry path.

Flash Pico and XIAO from the same source package. The old four-byte Telegram request is intentionally rejected.

## Telegram caption

LOCKINA: Study paused
You stepped away during this session.

Study time this session: 32 min 15 sec
XP earned this session: +32
Pet XP: 152
Pet level: 3

Come back and tap LOCKINA to resume.
Absence episode: 123

Session summary (FR26), text only:

LOCKINA: Session finished
Nice work today.

Study time this session: 32 min 15 sec
XP earned this session: +32
Pet XP: 152
Pet level: 3

Session summary: 124

The wording stays valid if an offline alert arrives after the user returns. Retried requests use the original numbers. Photo capture starts when the XIAO processes the absence request. Capture can be delayed briefly by another camera operation. It is a fresh frame after that capture begins, not necessarily the precise millisecond the Pico confirmed absence. If the user is already away, an empty desk is expected.

## Retry and storage limits

The Pico retains the current pending alert plus eight waiting snapshots in RAM. It logs an explicit error if this backlog fills. After three distinct failed replies for one episode, it reports that episode as stopped and moves on to the next snapshot. The XIAO gives each attempt up to 20 seconds to obtain a network connection before reporting a retryable failure. A Pico power cut loses unsent RAM backlog.

The XIAO stores up to eight jobs/receipts. Repeated requests with the same episode and snapshot return its status, without another queued send. A different snapshot with the same episode is rejected. The Pico starts its episode counter from the persisted save sequence to avoid reusing old IDs on a normal reboot. If persistence is disabled or saves fail, reboot uniqueness is not assured.

Completed receipts and uncertain attempts are written to NVS. An uncertain receipt is committed before the HTTP body can be transmitted. After a reset, such an episode is not automatically uploaded again. Queued but unattempted jobs can be requested again by a running Pico. When the XIAO reuses a sent or uncertain receipt's slot, it stores the highest reclaimed episode ID in the same ledger. A missing receipt at or below that ID is reported as uncertain without starting another upload. The guard relies on monotonically increasing episode IDs from the paired Pico. Existing saved receipts are loaded when upgrading.

The JPEG pool is eight 96 KiB slots in PSRAM. Photos above the limit produce the text fallback. Safe retries retain the existing in-memory photo when available. Following a reset, an unsent photo may need recapture. A Telegram request that may have arrived does not switch to text fallback because that could create a second notification.

## Diagnostics

- `UI_LATENCY`: edge-to-first-visible-strip and edge-to-completed-full-screen microseconds. Each participating strip must have been rendered after that touch. `pass=1` means full_us <= 200000. GP1 can be used for an external logic analyser, high at touch edge and low at full screen completion. Do not connect it to another output.
- `TELEGRAM_METRICS`: episode, result, send-worker elapsed milliseconds, accepted/uncertain counts, internal heap minimum, current internal/PSRAM free bytes and worker stack high-water mark.
- `Telegram: ... photo=ready bytes=...`: capture outcome.
- Existing STATE, SAVE, CAMERA and SUMMARY lines remain available.

The sender and UART link task register with the ESP-IDF task watchdog. The runtime budget is set to 30 seconds, above the bounded individual clock/HTTPS waits. An offline sender feeds its watchdog while waiting. Hardware stress testing is still required.

## XIAO build configuration

Platform is pinned to espressif32 8.0.0 for reproducibility. It selects ESP-IDF 6.1.0 in this build environment. Existing local-*.ini overrides can select a different framework. Review them before building and do not silently mix versions.

The application partition is now 6 MiB, and a 256 KiB SPIFFS faces partition is added. Both fit in 8 MiB flash. Do a normal full PlatformIO upload so the partition table is updated. Do not upload just firmware.bin to the old layout.

Do not erase all flash or NVS during a normal update. Owner features and receipts are stored there. The initial blank faces partition is formatted only when no committed owner is recorded. A mount error with an existing owner reports unavailable instead of silently deleting it.

Copy `xiao/src/secrets.example.h` to the Git-ignored `xiao/src/secrets.h` and fill in the credentials locally. Keep compiled XIAO firmware private because it embeds those credentials.

## Hardware checks still open

The branch retains the mid-session flash-log top-up. Verify it through a long continuous hardware run and watch for `TOPUP`, `SAVE ok=1`, and available flash pages.

The branch includes the teammate's radar-presence changes. Prior hardware notes report AWAY/RETURNED flipping at about 1.8 m. Repeat that boundary check on this build.

Servo buzzing, current physical button wiring, power soak and mount adjustments cannot be validated by source review.

## Primary API references

- Telegram Bot API, sendPhoto and multipart uploads: https://core.telegram.org/bots/api#sendphoto
- Espressif HTTP client: https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/protocols/esp_http_client.html
- Espressif human face recognition component: https://components.espressif.com/components/espressif/human_face_recognition/versions/0.3.3/readme
- Espressif human face detection model: https://github.com/espressif/esp-dl/tree/master/models/human_face_detect
