#pragma once
#ifdef __cplusplus
extern "C" {
#endif


#include <stdint.h>

/* 
 * Magic Number 0x66666667 
 * Refrence to <<Hacker's Delight>> By Henry S. Warren
 */
#define DIV5(x)        (((int64_t)x*0x66666667L) >> 33)
#define DIV10(x)       (((int64_t)x*0x66666667L) >> 34)

extern int32_t fast_int32_to_str(int32_t x, char *str, uint32_t n);

#ifdef __cplusplus
}
#endif
