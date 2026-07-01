#ifndef SWAM_STRIP_H
#define SWAM_STRIP_H

#include <binaryen-c.h>

#ifdef __cplusplus
extern "C" {
#endif

void swam_strip_markers(BinaryenModuleRef mod);

#ifdef __cplusplus
}
#endif

#endif
