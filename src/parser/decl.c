#include "parser/decl.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/end_types.h"
#include "parser/find_twin.h"
#include "parser/scope.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/type.h"
#include <assert.h>
#include <string.h>

enum DeclKind {
    DECL_KIND_AMBIGUOUS,
    DECL_KIND_VAR,
    DECL_KIND_FUNC,
};

static bool is_definitely_declarator(midlex_TokenIter start,
                                     midlex_TokenIter *out_center)
{
    if (out_center)
        *out_center = nullptr;

    for (; start->type == MIDLEX_TOKENTYPE_L_PAREN ||
           start->type == MIDLEX_TOKENTYPE_MUL ||
           midlex_is_typedataqual(start->type);
         ++start) {
        if (midlex_is_typedataqual(start->type))
            return true;

        if (start->type == MIDLEX_TOKENTYPE_L_PAREN) {
            midlex_TokenIter rparen = midpar_find_twin_paren(start, nullptr);
            if (!rparen)
                continue;

            if ((rparen + 1)->type == MIDLEX_TOKENTYPE_L_PAREN ||
                (rparen + 1)->type == MIDLEX_TOKENTYPE_L_SQBRACKET)
                return true;
        }
    }

    if (out_center)
        *out_center = start;
    return false;
}

static bool functional_cast_contains_comma(midlex_TokenIter lparen,
                                           midlex_TokenIter rparen)
{
    for (midlex_TokenIter i = lparen + 1; i < rparen; ++i) {
        if (i->type == MIDLEX_TOKENTYPE_COMMA) {
            return true;
        } else if (i->type == MIDLEX_TOKENTYPE_L_PAREN) {
            midlex_TokenIter r = midpar_find_twin_paren(i, nullptr);
            if (r)
                i = r;
        } else if (i->type == MIDLEX_TOKENTYPE_R_PAREN) {
            break;
        } else if (i->type == MIDLEX_TOKENTYPE_L_CURLY) {
            midlex_TokenIter r = midpar_find_twin_curly(i, nullptr);
            if (r)
                i = r;
        } else if (i->type == MIDLEX_TOKENTYPE_L_SQBRACKET) {
            midlex_TokenIter r = midpar_find_twin_sqbracket(i, nullptr);
            if (r)
                i = r;
        }
    }

    return false;
}

static bool is_definitely_functional_cast(midlex_TokenIter start,
                                          struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags)
{
    assert(midpar_valid_type_start(start, scope));

    bool ret = false;

    midlex_TokenIter lparen;
    struct midpar_Type base =
        midpar_parse_type_base(start, &lparen, scope, allocs, diags);

    if (lparen->type == MIDLEX_TOKENTYPE_L_CURLY) {
        ret = true;
        goto end;
    } else if (lparen->type != MIDLEX_TOKENTYPE_L_PAREN) {
        goto end;
    }

    midlex_TokenIter rparen = midpar_find_twin_paren(lparen, nullptr);
    if (!rparen)
        rparen = lparen;

    if (functional_cast_contains_comma(lparen, rparen)) {
        ret = true;
        return true;
    }

    if (lparen->type == MIDLEX_TOKENTYPE_L_CURLY) {
        ret = true;
        goto end;
    } else if (lparen->type != MIDLEX_TOKENTYPE_L_PAREN) {
        goto end;
    }

    midlex_TokenIter first_start = lparen + 1;
    midlex_TokenIter first_center;
    if (is_definitely_declarator(first_start, &first_center))
        goto end;

    if (first_center->type != MIDLEX_TOKENTYPE_IDENTIFIER &&
        first_center->type != MIDLEX_TOKENTYPE_R_PAREN) {
        ret = true;
        goto end;
    }

end:
    midpar_type_deinit(&base);
    return ret;
}

// some parameters make telling the difference between a variable and a
// function impossible, like:
// A foo(B());
//       ^^^
static enum DeclKind param_decl_kind(midlex_TokenIter start,
                                     midlex_TokenIter *out_end,
                                     struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    if (is_definitely_functional_cast(start, scope, allocs, diags))
        return DECL_KIND_VAR;

    assert(midpar_valid_type_start(start, scope));

    struct midpar_ASTNode decl = {.type = MIDPAR_ASTNODETYPE_VAR_DECL,
                                  .start = start};
    // skip_init is true cuz the actual initializer isn't important, all that
    // really matters is whether or not there is one. it also avoids allocating
    // an expr tree to hold the initializer.
    midlex_TokenIter end = midpar_parse_var_decl(
        &decl.var_decl, start, MIDPAR_PARAM_ENDTYPES,
        (struct midpar_ParseVarDeclFlags){
            .add_to_scope = false, .single_inst = true, .skip_init = true},
        scope, allocs, diags);
    if (out_end)
        *out_end = end;

    auto inst = decl.var_decl.insts.arr[0];

    bool has_init = !inst->uses_init_list && inst->init.start;

    bool has_dquals =
        memcmp(&inst->type.dquals.arr[0], &(struct midpar_TypeDataQual){},
               sizeof(inst->type.dquals.arr[0])) != 0;

    bool ambiguous = !has_init && midsema_typespec_is_named(inst->type.spec) &&
                     midsema_n_indir(&inst->type) == 0 && !inst->type.lv_ref &&
                     !inst->type.rv_ref && !has_dquals;

    midpar_ast_node_deinit(&decl);
    return ambiguous ? DECL_KIND_AMBIGUOUS : DECL_KIND_FUNC;
}

static enum DeclKind params_decl_kind(midlex_TokenIter lparen,
                                      struct midsema_Scope *scope,
                                      struct midpar_Allocators *allocs,
                                      struct mid_DiagVec *diags)
{
    midlex_TokenIter rparen = midpar_find_twin_paren(lparen, nullptr);
    if (!rparen)
        return DECL_KIND_AMBIGUOUS;

    for (midlex_TokenIter i = lparen + 1; i < rparen; ++i) {
        if (i->type == MIDLEX_TOKENTYPE_ELLIPSIS)
            return DECL_KIND_FUNC;

        enum DeclKind kind = param_decl_kind(i, &i, scope, allocs, diags);
        if (kind != DECL_KIND_AMBIGUOUS)
            return kind;
    }

    return DECL_KIND_AMBIGUOUS;
}

// out_is_func              - if the name is unambiguous, this is set to true if
//                            the decl is a func and false if its a var.
//                            otherwise its unitialized.
bool is_name_ambig(midlex_TokenIter name_start, struct midsema_Scope *scope,
                   struct midsema_Scope **out_res_scope, bool *out_is_func,
                   struct mid_DiagVec *diags)
{
    if (out_res_scope)
        *out_res_scope = scope;

    if (name_start && midpar_is_scope_res(name_start)) {
        const struct midsema_Ident *ident =
            midpar_parse_scope_res(name_start, nullptr, scope, diags);
        if (!ident) {
            if (out_is_func)
                *out_is_func = false;
            return false;
        }

        if (out_res_scope)
            *out_res_scope = ident->parent;

        if (!strcmp(ident->name, "operator")) {
            if (out_is_func)
                *out_is_func = true;
            return false;
        }
    } else if (name_start) {
        assert(name_start->type == MIDLEX_TOKENTYPE_IDENTIFIER);
        if (!strcmp(name_start->ident, "operator")) {
            if (out_is_func)
                *out_is_func = true;
            return false;
        }
    } else {
        // a function must have a name
        if (out_is_func)
            *out_is_func = false;
        return false;
    }

    return true;
}

static bool decl_is_func_impl(midlex_TokenIter start,
                              struct midsema_Scope *scope,
                              struct midpar_Allocators *allocs,
                              struct mid_DiagVec *diags, bool *out_mvp)
{
    assert(midpar_valid_type_start(start, scope));

    bool mvp = false;
    bool ret;

    midlex_TokenIter type_end;
    midlex_TokenIter name_start;
    auto type = midpar_parse_type(start, &type_end, scope, &name_start, false,
                                  allocs, diags);

    struct midsema_Scope *res_scope;
    if (!is_name_ambig(name_start, scope, &res_scope, &ret, diags))
        goto end;

    if (type_end->type != MIDLEX_TOKENTYPE_L_PAREN) {
        ret = false;
    } else {
        midlex_TokenIter lparen = type_end;

        if ((lparen + 1)->type == MIDLEX_TOKENTYPE_R_PAREN) {
            mvp = true;
            ret = true;
        } else if (midpar_valid_type_start(lparen + 1, res_scope)) {
            enum DeclKind params_kind =
                params_decl_kind(lparen, scope, allocs, diags);
            if (params_kind == DECL_KIND_VAR) {
                ret = false;
            } else {
                mvp = params_kind == DECL_KIND_AMBIGUOUS;
                ret = true;
            }
        } else {
            ret = false;
        }
    }

end:
    if (out_mvp)
        *out_mvp = mvp;
    midpar_type_deinit(&type);
    return ret;
}

bool midpar_decl_is_func(midlex_TokenIter start, struct midsema_Scope *scope,
                         struct midpar_Allocators *allocs, bool *out_mvp)
{
    assert(midpar_valid_type_start(start, scope));

    // diagnostics get ignored cuz we're gonna parse the same part later so
    // we'd end up with copies of the same diagnostics
    struct mid_DiagVec diags = {};

    bool ret = decl_is_func_impl(start, scope, allocs, &diags, out_mvp);

    midgen_dyndeinit(&diags);
    return ret;
}
