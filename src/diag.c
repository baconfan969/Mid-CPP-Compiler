#include "diag.h"
#include "cmd.h"
#include "ints.h"
#include "lexer/token.h"
#include "macros.h"
#include "parser/ast.h"
#include "parser/class.h"
#include "sema/func.h"
#include <math.h>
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
        printf("%serror%s: ", midcmd_ansi_red, midcmd_ansi_reset);
        break;

    case MIDDIAG_TYPE_WARNING:
        printf("%swarning%s: ", midcmd_ansi_magenta, midcmd_ansi_reset);
        break;

    case MIDDIAG_TYPE_NOTE:
        printf("%snote%s: ", midcmd_ansi_cyan, midcmd_ansi_reset);
        break;
    }
    printf("%s\n", diag->msg);

    printf("%05" PRId32 " | ", diag->pos.line);
    midcmd_prt_line(diag->line);
    putchar('\n');

    int32_t n_digits = MID_MAX(log10(diag->pos.line) + 1, 5);
    for (mid_isize i = 0; i < n_digits; ++i)
        putchar(' ');
    printf(" | ");
    midcmd_prt_column_arrow(diag->pos.column);
}

struct mid_Diag middiag_expected_token_err(const char *name,
                                           const struct midlex_Token *tok,
                                           enum middiag_ErrT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("expected %s", name),
        .err = type,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag middiag_expected_token_warn(const char *name,
                                            const struct midlex_Token *tok,
                                            enum middiag_WarnT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("expected %s", name),
        .warn = type,
        .type = MIDDIAG_TYPE_WARNING,
    };
}

struct mid_Diag middiag_unexpected_token_err(const char *name,
                                             const struct midlex_Token *tok,
                                             enum middiag_ErrT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("unexpected %s", name),
        .err = type,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag middiag_unexpected_token_warn(const char *name,
                                              const struct midlex_Token *tok,
                                              enum middiag_WarnT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("unexpected %s", name),
        .warn = type,
        .type = MIDDIAG_TYPE_WARNING,
    };
}

struct mid_Diag middiag_ident_redefined_err(const char *name,
                                            const struct midlex_Token *tok,
                                            enum middiag_ErrT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("'%s' redefined", name),
        .err = type,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag middiag_ident_redefined_warn(const char *name,
                                             const struct midlex_Token *tok,
                                             enum middiag_WarnT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("'%s' redefined", name),
        .warn = type,
        .type = MIDDIAG_TYPE_WARNING,
    };
}

struct mid_Diag middiag_ident_undeclared_err(const char *name,
                                             const struct midlex_Token *tok,
                                             enum middiag_ErrT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("undeclared identifier '%s'", name),
        .err = type,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag middiag_ident_undeclared_warn(const char *name,
                                              const struct midlex_Token *tok,
                                              enum middiag_WarnT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("undeclared identifier '%s'", name),
        .warn = type,
        .type = MIDDIAG_TYPE_WARNING,
    };
}

struct mid_Diag middiag_func_undeclared_err(const char *name,
                                            const struct midlex_Token *tok,
                                            enum middiag_ErrT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("undeclared function '%s'", name),
        .err = type,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag middiag_func_undeclared_warn(const char *name,
                                             const struct midlex_Token *tok,
                                             enum middiag_WarnT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("undeclared function '%s'", name),
        .warn = type,
        .type = MIDDIAG_TYPE_WARNING,
    };
}

struct mid_Diag middiag_type_id_w_name_err(const struct midlex_Token *tok,
                                           enum middiag_ErrT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("type-id can't be named"),
        .err = type,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag middiag_type_id_w_name_warn(const struct midlex_Token *tok,
                                            enum middiag_WarnT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("type-id can't be named"),
        .warn = type,
        .type = MIDDIAG_TYPE_WARNING,
    };
}

struct mid_Diag middiag_ambiguous_func_call_err(const char *name,
                                                const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg =
            midcmd_fmt_to_str("can not resolve ambiguous call to '%s'", name),
        .err = MIDDIAG_ERR_AMBIGIUOUS_CALL,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag
middiag_ambiguous_special_func_call_err(const char *kind,
                                        const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("can not resolve ambiguous %s call", kind),
        .err = MIDDIAG_ERR_AMBIGIUOUS_CALL,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

struct mid_Diag middiag_field_not_visible_err(int raw_access,
                                              const struct midlex_Token *tok)
{
    enum midpar_ClassAccess access = raw_access;

    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "%s field not accessible from the current scope",
            access == MIDPAR_CLASSACCESS_PRIVATE     ? "private"
            : access == MIDPAR_CLASSACCESS_PROTECTED ? "protected"
                                                     : "public"),
        .err = MIDDIAG_ERR_AMBIGIUOUS_CALL,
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

struct mid_Diag middiag_using_this_func_note(const struct midpar_FuncDecl *func)
{
    const char *kind = midsema_func_is_ctor(func)   ? "constructor"
                       : midsema_func_is_dtor(func) ? "destructor"
                       : func->is_op_overload       ? "operator overload"
                                                    : "function";

    return (struct mid_Diag){
        .pos = MIDPAR_GET_START(func)->pos,
        .line = MIDPAR_GET_START(func)->line,
        .msg = midcmd_fmt_to_str("using %s declared here", kind),
        .type = MIDDIAG_TYPE_NOTE,
    };
}
