#ifndef SAFE_ALLOC_H
#define SAFE_ALLOC_H

#include <stdlib.h>
#include <stddef.h>

static inline int safe_realloc(void** ptr, size_t new_size) {
    void* new_ptr = realloc(*ptr, new_size);
    if (new_ptr == NULL && new_size > 0) {
        return 0;
    }
    *ptr = new_ptr;
    return 1;
}

#define SAFE_REALLOC_ARRAY(ptr, count, type) \
    safe_realloc((void**)&(ptr), sizeof(type) * ((count) + 1))

#endif /* SAFE_ALLOC_H */
