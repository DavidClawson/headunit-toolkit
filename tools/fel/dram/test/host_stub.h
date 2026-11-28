/* host builds of device code (test only): libc instead of lib.h */
#include <string.h>
#include <stdint.h>
static inline void dcache_flush(void) {}
