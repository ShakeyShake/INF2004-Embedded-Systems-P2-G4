/* host tests: expr_equalize must match the notebook's equalize() exactly */
#include <assert.h>
#include <stdio.h>

#include "expr_preproc.h"

#define SIDE 96U

int main(void)
{
    static uint8_t px[SIDE * SIDE];

    /* dark-ish lcg noise, 20..99. checksum comes from the python equalize() */
    uint32_t s = 12345U;
    for (uint32_t i = 0U; i < (SIDE * SIDE); ++i) {
        s = ((s * 1103515245U) + 12345U) & 0x7FFFFFFFU;
        px[i] = (uint8_t)(20U + ((s >> 16) % 80U));
    }
    expr_equalize(px, SIDE * SIDE);
    uint32_t chk = 0U;
    uint8_t lo = 255U;
    uint8_t hi = 0U;
    for (uint32_t i = 0U; i < (SIDE * SIDE); ++i) {
        chk += (uint32_t)px[i] * ((i % 251U) + 1U);
        lo = (px[i] < lo) ? px[i] : lo;
        hi = (px[i] > hi) ? px[i] : hi;
    }
    assert(chk == 147774521U);
    assert((lo == 0U) && (hi == 255U));

    /* flat image stays untouched instead of dividing by zero */
    for (uint32_t i = 0U; i < (SIDE * SIDE); ++i) {
        px[i] = 77U;
    }
    expr_equalize(px, SIDE * SIDE);
    assert((px[0] == 77U) && (px[(SIDE * SIDE) - 1U] == 77U));

    /* margins: happy 0, neutral 1, upset 2 */
    const int32_t none[3] = {0, 0, 0};
    const int32_t strict[3] = {32, 0, 24};
    const int8_t close_call[3] = {-20, 10, 18};
    const int8_t clear_upset[3] = {-20, 10, 60};
    const int8_t small_smile[3] = {30, 10, -40};
    assert(expr_decide(close_call, 3U, 1U, none) == 2U);
    assert(expr_decide(close_call, 3U, 1U, strict) == 1U);
    assert(expr_decide(clear_upset, 3U, 1U, strict) == 2U);
    assert(expr_decide(small_smile, 3U, 1U, strict) == 1U);   /* 20 < 32 */
    const int8_t neutral_wins[3] = {-5, 40, 39};
    assert(expr_decide(neutral_wins, 3U, 1U, strict) == 1U);
    puts("expr_preproc tests passed.");
    return 0;
}
