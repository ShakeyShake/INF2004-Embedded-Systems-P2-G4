#include "expr_net.h"

#include <stddef.h>

static int32_t sat_rounding_doubling_high_mul(int32_t a, int32_t b)
{
    if ((a == INT32_MIN) && (b == INT32_MIN)) {
        return INT32_MAX;
    }
    int64_t ab = (int64_t)a * (int64_t)b;
    int64_t nudge = (ab >= 0) ? (1LL << 30) : (1LL - (1LL << 30));
    /* c division truncates toward zero - gemmlowp relies on exactly that */
    return (int32_t)((ab + nudge) / (1LL << 31));
}

static int32_t rounding_divide_by_pot(int32_t x, int32_t exponent)
{
    if (exponent <= 0) {
        return x;
    }
    int32_t mask = (int32_t)((1LL << exponent) - 1);
    int32_t remainder = x & mask;
    int32_t threshold = (mask >> 1) + ((x < 0) ? 1 : 0);
    return (x >> exponent) + ((remainder > threshold) ? 1 : 0);
}

int32_t expr_net_requant(int32_t acc, int32_t mult, int32_t shift)
{
    int32_t left = (shift > 0) ? shift : 0;
    int32_t right = (shift > 0) ? 0 : -shift;
    return rounding_divide_by_pot(
        sat_rounding_doubling_high_mul((int32_t)((int64_t)acc * (1LL << left)), mult),
        right);
}

static int8_t clamp_i8(int32_t v)
{
    if (v > 127) {
        return 127;
    }
    return (v < -128) ? (int8_t)-128 : (int8_t)v;
}

/* conv3x3, stride 1, same padding, fused relu. padding acts as in_zp, so it adds 0 */
static void conv3x3(const expr_conv_t *l, const int8_t *in, uint32_t side, int8_t *out)
{
    /* relu = clamp at the output zero point */
    int32_t act_min = (l->out_zp > -128) ? l->out_zp : -128;
    for (uint32_t y = 0U; y < side; ++y) {
        for (uint32_t x = 0U; x < side; ++x) {
            for (uint32_t oc = 0U; oc < l->out_ch; ++oc) {
                int32_t acc = l->bias[oc];
                const int8_t *wk = &l->w[oc * 9U * l->in_ch];
                for (int32_t ky = -1; ky <= 1; ++ky) {
                    int32_t iy = (int32_t)y + ky;
                    if ((iy < 0) || (iy >= (int32_t)side)) {
                        wk += 3U * l->in_ch;
                        continue;
                    }
                    for (int32_t kx = -1; kx <= 1; ++kx) {
                        int32_t ix = (int32_t)x + kx;
                        if ((ix >= 0) && (ix < (int32_t)side)) {
                            const int8_t *px = &in[(((uint32_t)iy * side) + (uint32_t)ix) * l->in_ch];
                            for (uint32_t ic = 0U; ic < l->in_ch; ++ic) {
                                acc += (int32_t)wk[ic] * ((int32_t)px[ic] - l->in_zp);
                            }
                        }
                        wk += l->in_ch;
                    }
                }
                int32_t v = expr_net_requant(acc, l->mult[oc], l->shift[oc]) + l->out_zp;
                if (v < act_min) {
                    v = act_min;
                }
                out[(((y * side) + x) * l->out_ch) + oc] = clamp_i8(v);
            }
        }
    }
}

static void maxpool2(const int8_t *in, uint32_t side, uint32_t ch, int8_t *out)
{
    uint32_t half = side / 2U;
    for (uint32_t y = 0U; y < half; ++y) {
        for (uint32_t x = 0U; x < half; ++x) {
            for (uint32_t c = 0U; c < ch; ++c) {
                const int8_t *p = &in[((((2U * y) * side) + (2U * x)) * ch) + c];
                int8_t m = p[0];
                int8_t b = p[ch];
                int8_t d = p[side * ch];
                int8_t e = p[(side * ch) + ch];
                m = (b > m) ? b : m;
                m = (d > m) ? d : m;
                m = (e > m) ? e : m;
                out[(((y * half) + x) * ch) + c] = m;
            }
        }
    }
}

void expr_net_run(const int8_t *in, int8_t *scratch, int8_t out[EXPR_NET_CLASSES])
{
    int8_t *a = scratch;
    int8_t *b = &scratch[EXPR_NET_SCRATCH / 2U];
    const int8_t *src = in;
    uint32_t side = EXPR_NET_SIDE;
    for (uint32_t n = 0U; n < EXPR_NET_CONVS; ++n) {
        const expr_conv_t *l = &expr_net_convs[n];
        conv3x3(l, src, side, a);
        maxpool2(a, side, l->out_ch, b);
        side /= 2U;
        src = b;
    }
    /* global average over side x side */
    uint32_t ch = expr_net_convs[EXPR_NET_CONVS - 1U].out_ch;
    int8_t pooled[64];
    for (uint32_t c = 0U; (c < ch) && (c < 64U); ++c) {
        int32_t acc = 0;
        for (uint32_t i = 0U; i < (side * side); ++i) {
            acc += src[(i * ch) + c];
        }
        pooled[c] = clamp_i8(expr_net_requant(acc, expr_net_mean.mult, expr_net_mean.shift)
                             + expr_net_mean.bias);
    }
    const expr_conv_t *f = &expr_net_fc;
    for (uint32_t o = 0U; o < f->out_ch; ++o) {
        int32_t acc = f->bias[o];
        for (uint32_t i = 0U; i < f->in_ch; ++i) {
            acc += (int32_t)f->w[(o * f->in_ch) + i] * ((int32_t)pooled[i] - f->in_zp);
        }
        out[o] = clamp_i8(expr_net_requant(acc, f->mult[o], f->shift[o]) + f->out_zp);
    }
}
