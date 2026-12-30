#include "parser/scope.h"
#include "ast/ast.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "macros.h"
#include "sema/class.h"
#include "sema/ident.h"
#include "sema/scope.h"

static struct mid_Diag bad_dtor_name_err(const char *dtor_name,
                                         const char *class_name,
                                         const struct midlex_Token *tok)
{
    if (!class_name)
        class_name = "(anonymous)";

    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "destructor's name '%s' does not match the name of its class '%s'",
        dtor_name, class_name);
}

static void push_diag(struct mid_DiagVec *diags, struct mid_Diag diag)
{
    if (diags)
        midgen_dynpush(diags, diag);
}

static struct midsema_Ident *find_dtor(const struct midlex_Token *ident_tok,
                                       const struct midsema_Scope *scope,
                                       struct mid_DiagVec *diags)
{
    if (scope->type != MIDSEMA_SCOPETYPE_CLASS) {
        push_diag(diags, middiag_create_simple(
                             MIDDIAG_TYPE_ERROR, ident_tok,
                             "can't get the destructor of a non-class scope"));
        return nullptr;
    }

    const struct midast_Class *class = &scope->node->class_;
    if (!class->name || strcmp(class->name, ident_tok->ident)) {
        push_diag(diags,
                  bad_dtor_name_err(ident_tok->ident, class->name, ident_tok));
        return nullptr;
    }

    const struct midast_FuncDecl *dtor = midsema_class_dtor(class);
    // there should always be a dtor (either an implicitly or user declared
    // one), if not something went really wrong
    assert(dtor);

    return midsema_deref_identptr(&dtor->ident);
}

static struct midsema_Ident *find_ctor(const struct midlex_Token *ident_tok,
                                       const struct midsema_Scope *scope)
{
    const struct midast_Class *class = &scope->node->class_;
    if (!class->name || strcmp(class->name, ident_tok->ident)) {
        return nullptr;
    }

    struct midast_FuncDeclPVec ctors = midsema_class_ctors(class);
    // there should always be ctors (either implicitly or user declared ones),
    // if not something went really wrong
    assert(ctors.len > 0);

    struct midsema_Ident *ret = midsema_deref_identptr(&ctors.arr[0]->ident);
    midgen_dyndeinit(&ctors);
    return ret;
}

static struct midpar_ScopeResResult
unary_scope_res(midlex_TokenIter start, midlex_TokenIter *out_end,
                const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    scope = scope->parent ? scope->parent : scope;
    midlex_TokenIter ident = start + 1;

    bool is_dtor = false;
    if (ident->type == MIDLEX_TOKENTYPE_BITWISE_NOT) {
        ++ident;
        is_dtor = true;
    }

    if (ident->type == MIDLEX_TOKENTYPE_OPERATOR) {
        if (out_end)
            *out_end = ident + 1;
        return (struct midpar_ScopeResResult){
            .parent = (struct midsema_Scope *)scope, .is_operator = true};
    } else if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        push_diag(diags, middiag_expected_token_err("identifier", ident - 1));

        if (out_end)
            *out_end = start + 1;
        return (struct midpar_ScopeResResult){.failed = true};
    }

    if (out_end)
        *out_end = ident + 1;

    struct midsema_Ident *ret;

    if (is_dtor) {
        ret = find_dtor(ident, scope, diags);
    } else {
        ret = midsema_find_local_ident(scope, ident->ident);
        if (!ret)
            push_diag(diags, middiag_ident_undeclared_err(ident->ident, ident));
    }

    return (struct midpar_ScopeResResult){
        .ident = ret, .failed = !ret, .is_dtor = is_dtor};
}

static const struct midsema_Scope *
get_bin_scope_res_scope(midlex_TokenIter start, midlex_TokenIter *out_end,
                        const struct midsema_Scope *scope,
                        struct mid_DiagVec *diags)
{
    // we only print one name related error to avoid flooding the logs with
    // errors cuz of a single mistake.
    bool name_err = false;

    midlex_TokenIter i;
    for (i = start + 1; i->type == MIDLEX_TOKENTYPE_SCOPE_RES; i += 2) {
        auto ident = i - 1;

        if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
            push_diag(diags, middiag_expected_token_err("identifier", ident));
            return nullptr;
        }
        const char *name = ident->ident;

        // only search above the current scope on the first iteration
        const struct midsema_Ident *next =
            i == start + 1 ? midsema_find_ident(scope, name)
                           : midsema_find_local_ident(scope, name);

        if (!next) {
            if (!name_err) {
                push_diag(diags, middiag_ident_undeclared_err(name, ident));
            }
        } else if (!midsema_is_nce_ident(next->type)) {
            if (!name_err) {
                push_diag(
                    diags,
                    middiag_create_simple(
                        MIDDIAG_TYPE_ERROR, ident,
                        "'%s' does not refer to a namespace, class or an enum",
                        name));
            }
        } else {
            scope = midsema_ident_child_scope(next);
        }
    }

    if (out_end)
        *out_end = i - 1;
    return scope;
}

static struct midpar_ScopeResResult
bin_scope_res(midlex_TokenIter start, midlex_TokenIter *out_end,
              const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    midlex_TokenIter ident;
    scope = get_bin_scope_res_scope(start, &ident, scope, diags);
    if (!scope) {
        if (out_end)
            *out_end = ident;
        return (struct midpar_ScopeResResult){};
    }

    bool is_dtor = false;
    if (ident->type == MIDLEX_TOKENTYPE_BITWISE_NOT) {
        is_dtor = true;
        ++ident;
    } else if (ident->type == MIDLEX_TOKENTYPE_OPERATOR) {
        if (out_end)
            *out_end = ident + 1;
        return (struct midpar_ScopeResResult){
            .parent = (struct midsema_Scope *)scope, .is_operator = true};
    }

    if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        push_diag(diags, middiag_expected_token_err("identifier", ident - 1));

        if (out_end)
            *out_end = ident;
        return (struct midpar_ScopeResResult){.failed = true};
    }

    if (out_end)
        *out_end = ident + 1;

    struct midsema_Ident *ret = is_dtor ? nullptr : find_ctor(ident, scope);
    if (!ret && is_dtor) {
        ret = find_dtor(ident, scope, diags);
    } else if (!ret) {
        ret = midsema_find_local_ident(scope, ident->ident);
        if (!ret)
            push_diag(diags, middiag_ident_undeclared_err(ident->ident, ident));
    }

    return (struct midpar_ScopeResResult){
        .ident = ret, .failed = !ret, .is_dtor = is_dtor};
}

struct midpar_ScopeResResult
midpar_parse_scope_res(midlex_TokenIter start, midlex_TokenIter *out_end,
                       const struct midsema_Scope *scope,
                       struct mid_DiagVec *diags)
{
    if (start->type == MIDLEX_TOKENTYPE_SCOPE_RES) {
        return unary_scope_res(start, out_end, scope, diags);
    } else if ((start + 1)->type == MIDLEX_TOKENTYPE_SCOPE_RES) {
        return bin_scope_res(start, out_end, scope, diags);
    } else {
        MID_CRASH("not a scope resolution");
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
