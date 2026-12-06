#include "parser/decl.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/ast.h"
#include "parser/end_types.h"
#include "parser/scope.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/type.h"
#include <assert.h>
#include <string.h>

// some parameters make telling the difference between a variable and a
// function impossible, like:
// A foo(B());
//       ^^^
static bool is_ambig_param(midlex_TokenIter start, midlex_TokenIter *out_end,
                           struct midsema_Scope *scope,
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags)
{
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

    bool ret = !has_init && midsema_typespec_is_named(inst->type.spec) &&
               midsema_n_indir(&inst->type) == 0 && !inst->type.lv_ref &&
               !inst->type.rv_ref && !has_dquals;

    midpar_ast_node_deinit(&decl);
    return ret;
}

static bool are_params_ambig(midlex_TokenIter lparen,
                             struct midsema_Scope *scope,
                             struct midpar_Allocators *allocs,
                             struct mid_DiagVec *diags)
{
    for (midlex_TokenIter i = lparen + 1; i->type != MIDLEX_TOKENTYPE_END;
         ++i) {
        if (i->type == MIDLEX_TOKENTYPE_ELLIPSIS)
            return false;
        else if (!is_ambig_param(i, &i, scope, allocs, diags))
            return false;

        if (i->type == MIDLEX_TOKENTYPE_R_PAREN ||
            i->type == MIDLEX_TOKENTYPE_END)
            break;
    }

    return true;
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
            mvp = are_params_ambig(lparen, res_scope, allocs, diags);
            ret = true;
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
