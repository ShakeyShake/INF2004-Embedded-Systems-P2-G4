#ifndef EXPR_NET_H
#define EXPR_NET_H

/* expression model as plain int8 C - integer only (AAI04), no tflite micro.
 * 4x (conv3x3 same + relu, maxpool 2x2) -> mean -> dense. weights and the
 * rescale multipliers come from tools/expression/export_c_net.py.
 * matches the tflite reference kernels to +/-1 per output (test_expr_net)
 */

#include <stdint.h>

#define EXPR_NET_SIDE       96U
#define EXPR_NET_CLASSES    3U
#define EXPR_NET_CONVS      4U
/* two ping-pong buffers, each sized for the first conv's 96x96x8 output */
#define EXPR_NET_SCRATCH    (2U * 96U * 96U * 8U)

typedef struct {
    const int8_t *w;       /* [out][3][3][in], or [out][in] for the dense layer */
    const int32_t *bias;
    const int32_t *mult;   /* per output channel, tflite style q31 */
    const int8_t *shift;
    uint32_t in_ch;
    uint32_t out_ch;
    int32_t in_zp;
    int32_t out_zp;
} expr_conv_t;

typedef struct {
    int32_t mult;
    int32_t shift;
    int32_t bias;          /* output zero point minus the rescaled input zero point */
} expr_mean_t;

extern const expr_conv_t expr_net_convs[EXPR_NET_CONVS];
extern const expr_mean_t expr_net_mean;
extern const expr_conv_t expr_net_fc;

/* in: 96x96 int8 (grey - 128). scratch: EXPR_NET_SCRATCH bytes, 4-byte aligned.
 * out: raw int8 scores, same scale as the tflite output
 */
void expr_net_run(const int8_t *in, int8_t *scratch, int8_t out[EXPR_NET_CLASSES]);

/* tflite MultiplyByQuantizedMultiplier - exposed for the host test */
int32_t expr_net_requant(int32_t acc, int32_t mult, int32_t shift);

#endif /* EXPR_NET_H */
