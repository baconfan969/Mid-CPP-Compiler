#pragma once

#include <inttypes.h>

#ifdef __cplusplus
extern "C" {
#endif

#if __has_include(<sys/types.h>)

#include <sys/types.h>

typedef ssize_t mid_isize;
// NOTE: these formats arent strictly portable but they work on almost all
//       machines.
#define MID_PRIdsz "zd"
#define MID_PRIisz "zi"
#define MID_PRIxsz "zx"
#define MID_ISIZE_MAX SSIZE_MAX
#define MID_ISIZE_MIN -1

#elif SIZE_MAX <= 0xffffffff

typedef int32_t mid_isize;
#define MID_PRIdsz PRId32
#define MID_PRIisz PRIi32
#define MID_PRIxsz PRIx32
#define MID_ISIZE_MAX INT32_MAX
#define MID_ISIZE_MIN INT32_MIN

#else

typedef int64_t mid_isize;
#define MID_PRIdsz PRId64
#define MID_PRIisz PRIi64
#define MID_PRIxsz PRIx64
#define MID_ISIZE_MAX INT64_MAX
#define MID_ISIZE_MIN INT64_MIN

#endif

#ifdef __cplusplus
}
#endif
