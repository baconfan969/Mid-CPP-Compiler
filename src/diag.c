#include "diag.h"
#include "ast/ast.h"
#include "ast/class.h"
#include "ast/func_decl.h"
#include "cmd.h"
#include "ints.h"
#include "lexer/token.h"
#include "macros.h"
#include "sema/func.h"
#include "version.h"
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>

void middiag_deinit(struct mid_Diag *self)
{
    free(self->msg);
    self->msg = NULL;
}

void middiag_print(const struct mid_Diag *diag)
{
    // example: "test.cpp:10:5: error: expected ';' after expression"
    //          "00010 | printf("hello world")"
    //                   ^
    printf("%s:%" PRId32 ":%" PRId32 ": ", diag->pos.file, diag->pos.line,
           diag->pos.column);
    switch (diag->type) {
    case MIDDIAG_TYPE_ERROR:
        printf("%serror%s: %s\n", midcmd_ansi_red, midcmd_ansi_reset,
               diag->msg);
        break;

    case MIDDIAG_TYPE_WARNING:
        printf("%swarning%s: %s [-W%s]\n", midcmd_ansi_magenta,
               midcmd_ansi_reset, diag->msg,
               middiag_warn_flag_to_str(diag->warn_flag));
        break;

    case MIDDIAG_TYPE_NOTE:
        printf("%snote%s: %s\n", midcmd_ansi_cyan, midcmd_ansi_reset,
               diag->msg);
        break;
    }

    printf("%05" PRId32 " | ", diag->pos.line);
    midcmd_prt_line(diag->line);
    putchar('\n');

    int32_t n_digits = MID_MAX(log10(diag->pos.line) + 1, 5);
    for (mid_isize i = 0; i < n_digits; ++i)
        putchar(' ');
    printf(" | ");
    midcmd_prt_column_arrow(diag->pos.column);
}

struct mid_Diag middiag_create_simple(enum middiag_Type type,
                                      const struct midlex_Token *tok,
                                      const char *restrict fmt, ...)
{
    assert(type != MIDDIAG_TYPE_WARNING &&
           "use middiag_create_warn for warnings instead");

    va_list args;
    va_start(args, fmt);

    struct mid_Diag diag = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_v_fmt_to_str(fmt, args),
        .type = type,
    };

    va_end(args);
    return diag;
}

struct mid_Diag middiag_create_warn(enum middiag_WarnFlag flag,
                                    const struct midlex_Token *tok,
                                    const char *restrict fmt, ...)
{
    va_list args;
    va_start(args, fmt);

    struct mid_Diag diag = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_v_fmt_to_str(fmt, args),
        .type = MIDDIAG_TYPE_WARNING,
        .warn_flag = flag,
    };

    va_end(args);
    return diag;
}

struct mid_Diag middiag_missing_semicolon_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok, "missing semicolon");
}

struct mid_Diag middiag_expected_token_err(const char *name,
                                           const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok, "expected %s", name);
}

struct mid_Diag middiag_unexpected_token_err(const char *name,
                                             const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok, "unexpected %s",
                                 name);
}

struct mid_Diag middiag_ident_redefined_err(const char *name,
                                            const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok, "'%s' redefined",
                                 name);
}

struct mid_Diag middiag_ident_undeclared_err(const char *name,
                                             const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "undeclared identifier '%s'", name);
}

struct mid_Diag middiag_field_not_visible_err(int raw_access,
                                              const struct midlex_Token *tok)
{
    enum midast_ClassAccess access = raw_access;

    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "%s field not accessible from the current scope",
            access == MIDAST_CLASSACCESS_PRIVATE     ? "private"
            : access == MIDAST_CLASSACCESS_PROTECTED ? "protected"
                                                     : "public"),
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag middiag_ident_declared_here_note(const char *name,
                                                 const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("'%s' declared here", name),
        .type = MIDDIAG_TYPE_NOTE,
    };
}

struct mid_Diag middiag_ident_defined_here_note(const char *name,
                                                const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("'%s' defined here", name),
        .type = MIDDIAG_TYPE_NOTE,
    };
}

struct mid_Diag middiag_field_declared_here_note(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("field declared here"),
        .type = MIDDIAG_TYPE_NOTE,
    };
}

struct mid_Diag middiag_using_this_func_note(const struct midast_FuncDecl *func)
{
    const char *kind = midsema_func_is_ctor(func)   ? "constructor"
                       : midsema_func_is_dtor(func) ? "destructor"
                       : func->is_op_overload       ? "operator overload"
                                                    : "function";

    return (struct mid_Diag){
        .pos = MIDAST_GET_START(func)->pos,
        .line = MIDAST_GET_START(func)->line,
        .msg = midcmd_fmt_to_str("using %s declared here", kind),
        .type = MIDDIAG_TYPE_NOTE,
    };
}

// creates a "function <something>" diagnostic
// msg                      - the type of thing we're noting happened here,
//                            for example: "declared here" or "redeclared".
// prefix                   - optional, prefixes the message with another str.
static struct mid_Diag func_diag(enum middiag_Type type,
                                 const struct midast_FuncDecl *func,
                                 const char *prefix, const char *msg)
{
    const struct midlex_Token *tok = MIDAST_GET_START(func);

    if (midsema_func_is_copy_ctor(func)) {
        if (prefix)
            return middiag_create_simple(type, tok, "%s copy constructor %s",
                                         prefix, msg);
        else
            return middiag_create_simple(type, tok, "copy constructor %s", msg);
    } else if (midsema_func_is_move_ctor(func)) {
        if (prefix)
            return middiag_create_simple(type, tok, "%s move constructor %s",
                                         prefix, msg);
        else
            return middiag_create_simple(type, tok, "move constructor %s", msg);
    } else if (midsema_func_is_ctor(func)) {
        if (prefix)
            return middiag_create_simple(type, tok, "%s constructor %s", prefix,
                                         msg);
        else
            return middiag_create_simple(type, tok, "constructor %s", msg);
    } else if (midsema_func_is_dtor(func)) {
        if (prefix)
            return middiag_create_simple(type, tok, "%s destructor %s", prefix,
                                         msg);
        else
            return middiag_create_simple(type, tok, "destructor %s", msg);
    } else if (func->is_op_overload) {
        if (prefix)
            return middiag_create_simple(type, tok, "%s operator overload %s",
                                         prefix, msg);
        else
            return middiag_create_simple(type, tok, "operator overload %s",
                                         msg);
    } else {
        if (prefix)
            return middiag_create_simple(type, tok, "%s function '%s' %s",
                                         prefix, func->name, msg);
        else
            return middiag_create_simple(type, tok, "function '%s' %s",
                                         func->name, msg);
    }
}

struct mid_Diag
middiag_func_declared_here_note(const struct midast_FuncDecl *func)
{
    return func_diag(MIDDIAG_TYPE_NOTE, func, nullptr, "declared here");
}

struct mid_Diag
middiag_func_defined_here_note(const struct midast_FuncDecl *func)
{
    return func_diag(MIDDIAG_TYPE_NOTE, func, nullptr, "defined here");
}

struct mid_Diag middiag_func_redefined_err(const struct midast_FuncDecl *func)
{
    return func_diag(MIDDIAG_TYPE_ERROR, func, nullptr, "redefined");
}

struct mid_Diag
middiag_implicitly_decl_func_redefined_err(const struct midast_FuncDecl *func)
{
    return func_diag(MIDDIAG_TYPE_ERROR, func, "implicitly declared",
                     "redefined");
}

const char *middiag_warn_flag_to_str(enum middiag_WarnFlag flag)
{
    switch (flag) {
    case MIDDIAG_WARN_PEDANTIC_GENERIC:
    case MIDDIAG_WARN_PEDANTIC_CXX_11:
        return "pedantic";

    case MIDDIAG_WARN_DUPLICATE_DECL_SPECIFIER:
        return "duplicate-decl-specifier";

    case MIDDIAG_WARN_DEFAULTED_FUNCTION_DELETED:
        return "defaulted-function-deleted";

    case MIDDIAG_WARN_END:
    case MIDDIAG_WARN_PEDANTIC_START:
    case MIDDIAG_WARN_PEDANTIC_END:
        MID_CRASH("can't convert warn flag to a string");
    }
}

enum middiag_WarnFlag middiag_get_pedantic_flag()
{
    switch (midcmd_get_args()->cxx_version) {
    case MID_CXX_11:
        return MIDDIAG_WARN_PEDANTIC_CXX_11;
    }
}
