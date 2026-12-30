#pragma once

#include "apfloat.h"
#include "diag.h"
#include "version.h"

#ifdef __cplusplus
extern "C" {
#endif

static constexpr char midcmd_ansi_reset[] = "\x1b[0m";
static constexpr char midcmd_ansi_red[] = "\x1b[31m";
static constexpr char midcmd_ansi_green[] = "\x1b[32m";
static constexpr char midcmd_ansi_yellow[] = "\x1b[33m";
static constexpr char midcmd_ansi_blue[] = "\x1b[34m";
static constexpr char midcmd_ansi_magenta[] = "\x1b[35m";
static constexpr char midcmd_ansi_cyan[] = "\x1b[36m";

struct midcmd_FPUArgs {
    enum midflt_Rounding rmode;
};

struct midcmd_Args {
    struct middiag_WarnFlagVec disabled_warns;

    struct midcmd_FPUArgs fpu;

    const char *src;
    const char *asm_out;

    bool log_tokens;
    bool log_symbols;
    bool log_ast;       // if true, dump the ast using midast_log
    bool dump_ast_json; // if true, dump the ast using midast_dump_json

    int max_constexpr_recursion;
    int32_t max_constexpr_steps;

    enum mid_CXXVersion cxx_version;
};

void midcmd_init_args(int argc, const char *const *argv);

const struct midcmd_Args *midcmd_get_args();
const struct midcmd_FPUArgs *midcmd_get_fpu();

// prints until a '\n' character
void midcmd_prt_line(const char *line);
// like printf but returns the string that would have been printed to the
// console.
// NOTE: returned string must be free'd
[[gnu::format(printf, 1, 2)]]
char *midcmd_fmt_to_str(const char *restrict fmt, ...);
// like vprintf but returns the string that would have been printed to the
// console.
// NOTE: returned string must be free'd
char *midcmd_v_fmt_to_str(const char *restrict fmt, va_list args);
// prints a line with an arrow at the specified column
// NOTE: doesn't account for unicode stuff
void midcmd_prt_column_arrow(int32_t column);

#ifdef __cplusplus
}
#endif
