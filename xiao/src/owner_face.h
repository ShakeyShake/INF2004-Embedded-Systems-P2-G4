#ifndef OWNER_FACE_H
#define OWNER_FACE_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { uint8_t status,samples; bool enrolled; } owner_face_state_t;
/* Face detection runs in vision_task; enrolment and recognition run in the
 * module's own lower-priority owner_task. Requests never run a model on link_task.
 */
bool owner_face_init(void);   /* from vision_task; also starts owner_task */
bool owner_face_request(uint8_t command);
owner_face_state_t owner_face_state(void);
/* Detects faces and returns how many (-1 if unavailable). Hands the frame to
 * owner_task when it is free; never waits for recognition.
 */
int owner_face_process(const uint16_t *rgb565,uint16_t width,uint16_t height);
#ifdef __cplusplus
}
#endif
#endif
