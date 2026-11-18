#ifndef EXPR_PREPROC_H
#define EXPR_PREPROC_H

/* expression model pre/post-processing - integer only (AAI04), runs on the xiao.
 * must match equalize() / decide() in tools/expression/expression_model.ipynb
 * bit for bit, or the model sees different pixels than it was trained on.
 */

#include <stdint.h>

/* in-place histogram equalisation of an 8-bit grey image */
void expr_equalize(uint8_t *pixels, uint32_t count);

/* neutral is the default: the top class only wins if it beats neutral by
 * margins[top] (EXPR_MARGIN_* from expression_model_data.h)
 */
uint32_t expr_decide(const int8_t *scores, uint32_t count, uint32_t neutral_index,
                     const int32_t *margins);

#endif /* EXPR_PREPROC_H */
