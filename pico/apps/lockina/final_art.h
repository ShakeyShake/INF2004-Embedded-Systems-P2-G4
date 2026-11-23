#ifndef FINAL_ART_H
#define FINAL_ART_H
#include <stdint.h>
typedef struct { const uint16_t *palette; const uint32_t *rows; const uint8_t *data; } final_art_t;
extern const final_art_t art_pending,art_fault,art_stage1_neutral;
extern const final_art_t art_stage2_neutral,art_stage2_happy,art_stage2_upset;
extern const final_art_t art_stage3_neutral,art_stage3_happy,art_stage3_upset;
void final_art_draw(const final_art_t *art,uint16_t *pixels,uint16_t y0,uint16_t rows);
#endif
