#pragma once

// apple doesnt support uchar.h
#if __APPLE__

#include <stdint.h>
#include <wchar.h>

typedef unsigned char char8_t;
typedef uint_least16_t char16_t;
typedef uint_least32_t char32_t;

// on apple devices wchar_t is 32 bits and thus equivalent to char32_t
static inline size_t mid_macos_c32rtomb(char *restrict s, char32_t c,
                                        mbstate_t *restrict ps)
{
    return wcrtomb(s, c, ps);
}

#else

#include <uchar.h>

#endif
