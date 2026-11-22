/* host test: the int8 C net against the tflite reference kernels */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "expr_net.h"
#include "expr_net_vectors.h"

static int8_t scratch[EXPR_NET_SCRATCH];
static int8_t input[EXPR_NET_SIDE * EXPR_NET_SIDE];

int main(void)
{
    /* q31 rescale corner cases, values checked against tflite */
    assert(expr_net_requant(0, 1073741824, 0) == 0);
    assert(expr_net_requant(100, 1073741824, 0) == 50);   /* x 0.5 */
    assert(expr_net_requant(-3, 1073741824, 0) == -1);    /* -1.5 -> -1, the high-mul truncates */
    assert(expr_net_requant(1000, 1073741824, -2) == 125);

    int worst = 0;
    for (unsigned int v = 0U; v < EXPR_VEC_COUNT; ++v) {
        for (unsigned int i = 0U; i < (EXPR_NET_SIDE * EXPR_NET_SIDE); ++i) {
            input[i] = (int8_t)((int)expr_vec_in[v][i] - 128);
        }
        int8_t out[EXPR_NET_CLASSES];
        expr_net_run(input, scratch, out);
        for (unsigned int c = 0U; c < EXPR_NET_CLASSES; ++c) {
            int d = abs((int)out[c] - (int)expr_vec_out[v][c]);
            worst = (d > worst) ? d : worst;
        }
        printf("vec %u: c %d %d %d  tflite %d %d %d\n", v, out[0], out[1], out[2],
               expr_vec_out[v][0], expr_vec_out[v][1], expr_vec_out[v][2]);
    }
    /* decision margins are ~30 steps, so +/-1 is noise */
    assert(worst <= 1);
    puts("expr_net tests passed.");
    return 0;
}
