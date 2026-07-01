#ifndef SWAM_CFG_H
#define SWAM_CFG_H

#include <stdint.h>

#include <binaryen-c.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    BinaryenExpressionRef block;
    double                score;
    uint32_t              depth;
} SwamScoredBlock;

uint32_t swam_cfg_collect_scored_blocks(BinaryenFunctionRef func,
                                       SwamScoredBlock* out_blocks,
                                       uint32_t max_blocks);

#ifdef __cplusplus
}
#endif

#endif  // SWAM_CFG_H
