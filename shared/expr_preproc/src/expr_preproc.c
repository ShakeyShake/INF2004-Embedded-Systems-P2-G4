#include "expr_preproc.h"

void expr_equalize(uint8_t *pixels, uint32_t count)
{
    /* static - 2 KB is too much for a task stack on the xiao */
    static uint32_t cdf[256];
    static uint8_t lut[256];

    for (uint32_t v = 0U; v < 256U; ++v) {
        cdf[v] = 0U;
    }
    for (uint32_t i = 0U; i < count; ++i) {
        ++cdf[pixels[i]];
    }
    uint32_t cdf_min = 0U;
    uint32_t running = 0U;
    for (uint32_t v = 0U; v < 256U; ++v) {
        running += cdf[v];
        cdf[v] = running;
        if ((cdf_min == 0U) && (running != 0U)) {
            cdf_min = running;
        }
    }
    uint32_t den = count - cdf_min;
    if (den == 0U) {
        return;   /* one flat colour - nothing to stretch */
    }
    for (uint32_t v = 0U; v < 256U; ++v) {
        /* bins below the darkest pixel are never looked up - 0 just keeps the maths unsigned */
        lut[v] = (cdf[v] < cdf_min) ? 0U
            : (uint8_t)((((cdf[v] - cdf_min) * 255U) + (den / 2U)) / den);
    }
    for (uint32_t i = 0U; i < count; ++i) {
        pixels[i] = lut[pixels[i]];
    }
}

uint32_t expr_decide(const int8_t *scores, uint32_t count, uint32_t neutral_index,
                     int32_t margin)
{
    uint32_t best = 0U;
    for (uint32_t i = 1U; i < count; ++i) {
        if (scores[i] > scores[best]) {
            best = i;
        }
    }
    if ((margin > 0) && (best != neutral_index)
        && (((int32_t)scores[best] - (int32_t)scores[neutral_index]) < margin)) {
        return neutral_index;
    }
    return best;
}
