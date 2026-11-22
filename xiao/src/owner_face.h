#ifndef OWNER_FACE_H
#define OWNER_FACE_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { uint8_t status,samples; bool enrolled; } owner_face_state_t;
/* Inference and enrollment are owned by vision_task. Requests never run a model on link_task. */
bool owner_face_init(void);
bool owner_face_request(uint8_t command);
owner_face_state_t owner_face_state(void);
int owner_face_process(const uint16_t *rgb565,uint16_t width,uint16_t height);
void owner_face_tick(void);
#ifdef __cplusplus
}
#endif
#endif
