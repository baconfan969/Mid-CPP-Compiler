#include "parser/scope.h"
#include "cmd.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/ast.h"
#include "parser/func_decl.h"
#include "sema/class.h"
#include "sema/ident.h"
#include "sema/scope.h"

static struct mid_Diag dtor_of_non_class_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg =
            midcmd_fmt_to_str("cant get the destructor of a non-class scope"),
        .err = MIDDIAG_ERR_UNDECLARED_FUNCTION,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct mid_Diag bad_dtor_name_err(const char *dtor_name,
                                         const char *class_name,
                                         const struct midlex_Token *tok)
{
    if (!class_name)
        class_name = "(anonymous class)";

    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "destructor's name '%s' does not match the name of its class '%s'",
            dtor_name, class_name),
        .err = MIDDIAG_ERR_UNDECLARED_FUNCTION,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct mid_Diag
dtor_not_user_provided_err(const char *class_name,
                           const struct midlex_Token *tok)
{
    if (!class_name)
        class_name = "(anonymous class)";

    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "class '%s' does not have a user provided destructor", class_name),
        .err = MIDDIAG_ERR_UNDECLARED_FUNCTION,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct midsema_Ident *find_dtor(const struct midlex_Token *ident_tok,
                                       const struct midsema_Scope *scope,
                                       struct mid_DiagVec *diags)
{
    if (scope->type != MIDSEMA_SCOPETYPE_CLASS) {
        midgen_dynpush(diags, dtor_of_non_class_err(ident_tok));
        return nullptr;
    }

    const struct midpar_Class *class = &scope->node->class_;
    if (!class->name || strcmp(class->name, ident_tok->ident)) {
        midgen_dynpush(
            diags, bad_dtor_name_err(ident_tok->ident, class->name, ident_tok));
        return nullptr;
    }

    const struct midpar_FuncDecl *dtor = midsema_class_dtor(class);
    if (!dtor) {
        midgen_dynpush(diags,
                       dtor_not_user_provided_err(class->name, ident_tok));
        return nullptr;
    }

    return midpar_func_ident(dtor);
}

static struct midsema_Ident *unary_scope_res(midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             const struct midsema_Scope *scope,
                                             struct mid_DiagVec *diags)
{
    scope = scope->parent ? scope->parent : scope;
    midlex_TokenIter ident = start + 1;

    bool is_dtor = false;
    if (ident->type == MIDLEX_TOKENTYPE_BITWISE_NOT) {
        ++ident;
        is_dtor = true;
    }

    if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        midgen_dynpush(
            diags, middiag_expected_token_err("identifier", ident - 1,
                                              MIDDIAG_ERR_MISSING_IDENTIFIER));

        if (out_end)
            *out_end = start + 1;
        return nullptr;
    }

    if (out_end)
        *out_end = ident + 1;

    if (is_dtor)
        return find_dtor(ident, scope, diags);

    struct midsema_Ident *ret = midsema_find_local_ident(scope, ident->ident);
    if (!ret)
        midgen_dynpush(
            diags, middiag_ident_undeclared_err(
                       ident->ident, ident, MIDDIAG_ERR_UNDECLARED_IDENTIFIER));

    return ret;
}

static struct mid_Diag ident_not_nce_err(const char *ident,
                                         const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "'%s' does not refer to a namespace, class or an enum", ident),
        .err = MIDDIAG_ERR_BAD_IDENTIFIER,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static const struct midsema_Scope *
get_bin_scope_res_scope(midlex_TokenIter start, midlex_TokenIter *out_end,
                        const struct midsema_Scope *scope,
                        struct mid_DiagVec *diags)
{
    midlex_TokenIter i;

    // we only print one name related error to avoid flooding the logs with
    // errors cuz of a single mistake.
    bool name_err = false;

    for (i = start + 1; i->type == MIDLEX_TOKENTYPE_SCOPE_RES; i += 2) {
        auto ident = i - 1;

        if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER)
            midgen_dynpush(
                diags, middiag_expected_token_err("identifier", ident,
                                                  MIDDIAG_ERR_MISSING_TOKEN));
        const char *name = ident->ident;

        // only search above the current scope on the first iteration
        const struct midsema_Ident *next =
            i == start + 1 ? midsema_find_ident_const(scope, name)
                           : midsema_find_local_ident(scope, name);

        if (!next) {
            if (!name_err)
                midgen_dynpush(
                    diags, middiag_ident_undeclared_err(
                               name, ident, MIDDIAG_ERR_UNDECLARED_IDENTIFIER));
        } else if (!midsema_is_nce_ident(next->type)) {
            if (!name_err)
                midgen_dynpush(diags, ident_not_nce_err(name, ident));
        } else {
            scope = midsema_ident_child_scope(next);
        }
    }

    if (out_end)
        *out_end = i - 1;
    return scope;
}

static struct midsema_Ident *bin_scope_res(midlex_TokenIter start,
                                           midlex_TokenIter *out_end,
                                           const struct midsema_Scope *scope,
                                           struct mid_DiagVec *diags)
{
    midlex_TokenIter ident;
    scope = get_bin_scope_res_scope(start, &ident, scope, diags);

    bool is_dtor = false;
    if (ident->type == MIDLEX_TOKENTYPE_BITWISE_NOT) {
        is_dtor = true;
        ++ident;
    }

    if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        midgen_dynpush(
            diags, middiag_expected_token_err("identifier", ident - 1,
                                              MIDDIAG_ERR_MISSING_IDENTIFIER));

        if (out_end)
            *out_end = ident;
        return nullptr;
    }

    if (out_end)
        *out_end = ident + 1;

    if (is_dtor)
        return find_dtor(ident, scope, diags);

    struct midsema_Ident *ret = midsema_find_local_ident(scope, ident->ident);
    if (!ret)
        midgen_dynpush(
            diags, middiag_ident_undeclared_err(
                       ident->ident, ident, MIDDIAG_ERR_UNDECLARED_IDENTIFIER));

    return ret;
}

struct midsema_Ident *midpar_parse_scope_res(midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             const struct midsema_Scope *scope,
                                             struct mid_DiagVec *diags)
{
    if (start->type == MIDLEX_TOKENTYPE_SCOPE_RES) {
        return unary_scope_res(start, out_end, scope, diags);
    } else if ((start + 1)->type == MIDLEX_TOKENTYPE_SCOPE_RES) {
        return bin_scope_res(start, out_end, scope, diags);
    } else if (start->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
        if (out_end)
            *out_end = start + 1;

        struct midsema_Ident *ident =
            (struct midsema_Ident *)midsema_find_ident_const(scope,
                                                             start->ident);

        if (!ident)
            midgen_dynpush(diags, middiag_ident_undeclared_err(
                                      start->ident, start,
                                      MIDDIAG_ERR_UNDECLARED_IDENTIFIER));

        return ident;
    } else {
        midgen_dynpush(
            diags, middiag_expected_token_err("identifier", start,
                                              MIDDIAG_ERR_MISSING_IDENTIFIER));
        return nullptr;
    }
}

midlex_TokenIter midpar_skip_scope_res(midlex_TokenIter start)
{
    assert(midpar_is_scope_res(start));

    if (start->type == MIDLEX_TOKENTYPE_SCOPE_RES) {
        // this is a unary scope resolution
        if ((start + 1)->type == MIDLEX_TOKENTYPE_IDENTIFIER)
            return start + 2;
        else
            return start + 1;
    }

    midlex_TokenIter i = start + 1;
    while (i->type == MIDLEX_TOKENTYPE_SCOPE_RES)
        i += 2;

    if ((i - 1)->type == MIDLEX_TOKENTYPE_IDENTIFIER)
        return i;
    else
        return i - 1;
}

bool midpar_is_scope_res(midlex_TokenIter start)
{
    if (start->type == MIDLEX_TOKENTYPE_SCOPE_RES)
        return true;
    if (start->type != MIDLEX_TOKENTYPE_IDENTIFIER)
        return false;

    midlex_TokenIter next = start + 1;
    return next->type == MIDLEX_TOKENTYPE_SCOPE_RES;
}
