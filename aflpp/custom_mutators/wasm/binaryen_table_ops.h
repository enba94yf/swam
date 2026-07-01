#ifndef SWAM_BINARYEN_TABLE_OPS_H
#define SWAM_BINARYEN_TABLE_OPS_H

#include <binaryen-c.h>

#ifdef __cplusplus
extern "C" {
#endif

BinaryenExpressionRef swam_BinaryenTableFill(BinaryenModuleRef module,
                                             const char* table_name,
                                             BinaryenExpressionRef dest,
                                             BinaryenExpressionRef value,
                                             BinaryenExpressionRef size);

BinaryenExpressionRef swam_BinaryenTableCopy(BinaryenModuleRef module,
                                             const char* dest_table,
                                             const char* source_table,
                                             BinaryenExpressionRef dest,
                                             BinaryenExpressionRef source,
                                             BinaryenExpressionRef size);

#ifdef __cplusplus
}
#endif

#endif  // SWAM_BINARYEN_TABLE_OPS_H

