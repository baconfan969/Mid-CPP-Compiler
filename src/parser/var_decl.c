#include "parser/var_decl.h"
#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/var_decl.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "literal.h"
#include "mid_alloc.h"
#include "parser/expr.h"
#include "parser/find_twin.h"
#include "parser/scope.h"
#include "parser/type.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/type.h"
#include "sema/typecheck.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void resolve_auto(struct midast_VarDecl *inst)
{
    assert(inst->init.expr);
    assert(inst->type.spec == MIDAST_TYPESPEC_AUTO);
    assert(midsema_n_indir(&inst->type) == 0); // "auto *" not supported yet

    struct midast_Type *init_type = &inst->init.expr->ret;

    inst->type.spec = init_type->spec;
    if (init_type->spec == MIDAST_TYPESPEC_FPTR) {
        inst->type.fptr = mid_malloc(sizeof(*inst->type.fptr));
        *inst->type.fptr = midast_copy_fptr_type(init_type->fptr);
    } else if (init_type->spec == MIDAST_TYPESPEC_ARRAY) {
        inst->type.array = mid_malloc(sizeof(*inst->type.array));
        *inst->type.array = midast_copy_array_type(init_type->array);
    } else if (midsema_typespec_is_named(init_type->spec)) {
        inst->type.named = init_type->named;
    }

    // the top-most CV qualifier of init_type is discarded
    for (mid_isize i = 1; i <= midsema_n_indir(init_type); ++i) {
        midgen_dynpush(&inst->type.dquals, init_type->dquals.arr[i]);
    }
}

midlex_TokenIter midpar_parse_var_decl_def(struct midast_VarDecl *inst,
                                           struct midsema_Scope *scope,
                                           struct midast_Allocators *allocs,
                                           struct mid_DiagVec *diags)
{
    if (!inst->init.start)
        return nullptr;

    midlex_TokenIter end;
    inst->init.expr = midpar_parse_assign_expr(
        MIDAST_GET_NODE(inst), inst->init.start, &end, scope, allocs, diags);

    if (inst->type.spec == MIDAST_TYPESPEC_AUTO)
        resolve_auto(inst);

    return end;
}

static struct mid_Diag uninited_deduced_type_err(const char *name,
                                                 const char *type,
                                                 midlex_TokenIter tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "declaration of '%s' as a deduced type '%s' needs an initializer", name,
        type);
}

static midlex_TokenIter parse_var_init_list(midlex_TokenIter lparen,
                                            struct midast_VarDecl *inst,
                                            struct midsema_Scope *scope,
                                            struct midast_Allocators *allocs,
                                            struct mid_DiagVec *diags)
{
    midlex_TokenIter rparen = inst->init_list.braced
                                  ? midpar_find_twin_curly(lparen, nullptr)
                                  : midpar_find_twin_paren(lparen, nullptr);
    if (!rparen) {
        midgen_dynpush(diags,
                       middiag_expected_token_err(
                           inst->init_list.braced ? "'}'" : "')'", lparen));
        MIDAST_GET_ERR(inst) = true;
        rparen = lparen;
    }

    enum midlex_TokenType end_type = inst->init_list.braced
                                         ? MIDLEX_TOKENTYPE_R_CURLY
                                         : MIDLEX_TOKENTYPE_R_PAREN;

    for (midlex_TokenIter i = lparen + 1; i < rparen; ++i) {
        struct midast_Expr *arg = midpar_parse_assign_expr(
            MIDAST_GET_NODE(inst), i, &i, scope, allocs, diags);
        midgen_dynpush(&inst->init_list.args, arg);

        if (i->type != end_type && i->type != MIDLEX_TOKENTYPE_COMMA) {
            midgen_dynpush(diags, middiag_expected_token_err("','", lparen));
        }
    }

    return rparen + 1;
}

static midlex_TokenIter
parse_var_init(midlex_TokenIter start, const enum midlex_TokenType *end_types,
               mid_isize n_end_types, struct midast_VarDecl *inst,
               bool skip_init, struct midsema_Scope *scope,
               struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    inst->init.start = start;

    if (skip_init)
        return midpar_skip_expr(start, end_types, n_end_types, nullptr);
    return midpar_parse_var_decl_def(inst, scope, allocs, diags);
}

static struct mid_Diag void_var_err(const char *name, midlex_TokenIter tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "'%s' has incomplete type 'void'", name);
}

static bool ident_matches_type(const struct midsema_Ident *ident,
                               const struct midast_Type *type)
{
    if (type->squals.is_typedef) {
        if (ident->type != MIDSEMA_IDENTTYPE_TYPEDEF)
            return false;

        // make sure the ident is actually a typedef and not a using alias
        if (ident->decl->kind != MIDAST_NODE_VAR_DECL)
            return false;
    } else if (ident->type != MIDSEMA_IDENTTYPE_VAR) {
        return false;
    }

    return midsema_types_are_same(&ident->decl->var_decl.type, type);
}

static struct mid_Diag
var_redeclared_w_type_mismatch_err(const char *name,
                                   const struct midast_Type *new_type,
                                   const struct midlex_Token *tok)
{
    char *new_str = midsema_type_to_str(new_type, nullptr);

    struct mid_Diag ret =
        middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                              "'%s' declared with type '%s' which does not "
                              "match the previous declaration",
                              name, new_str);

    free(new_str);
    return ret;
}

static bool var_is_initialized(const struct midast_VarDecl *var)
{
    return var->uses_init_list || var->init.expr;
}

static void parse_var_qual_name(struct midast_VarDecl *self,
                                midlex_TokenIter name_start,
                                struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    midlex_TokenIter res_end;
    struct midpar_ScopeResResult res =
        midpar_parse_scope_res(name_start, &res_end, scope, diags);

    if (res.failed) {
        return;
    } else if (res.is_operator) {
        midgen_dynpush(diags,
                       middiag_expected_token_err("identifier", res_end));
        return;
    }

    self->ident = midsema_create_identptr(res.ident);
    self->name = res.ident->name;

    // FIXME: do proper checks to determine if declaring the variable is legal

    if (!ident_matches_type(res.ident, &self->type)) {
        midgen_dynpush(
            diags, var_redeclared_w_type_mismatch_err(
                       res.ident->name, &self->type, MIDAST_GET_START(self)));
        midgen_dynpush(diags, middiag_ident_declared_here_note(
                                  res.ident->name, res.ident->decl->start));
    } else if (res.ident && var_is_initialized(&res.ident->def->var_decl)) {
        midgen_dynpush(diags, middiag_ident_redefined_err(
                                  self->name, MIDAST_GET_START(self)));
        midgen_dynpush(diags, middiag_ident_declared_here_note(
                                  res.ident->name, res.ident->decl->start));
    }
}

// returns whether or not the identifier is qualified
static bool parse_var_name(struct midast_VarDecl *self,
                           midlex_TokenIter name_start, bool add_to_scope,
                           struct midsema_Scope *scope,
                           struct mid_DiagVec *diags)
{
    bool qualified = false;

    if (!name_start) {
        self->name = nullptr;
        if (add_to_scope)
            assert(!midsema_add_var_to_scope(self, scope));
    } else if (midpar_is_scope_res(name_start)) {
        qualified = true;

        parse_var_qual_name(self, name_start, scope, diags);
    } else {
        assert(name_start->type == MIDLEX_TOKENTYPE_IDENTIFIER);

        self->name = name_start->ident;
        struct midsema_Ident *prev;
        if (add_to_scope && (prev = midsema_add_var_to_scope(self, scope))) {
            midgen_dynpush(diags, middiag_ident_redefined_err(
                                      self->name, MIDAST_GET_START(self)));
            midgen_dynpush(diags, middiag_ident_declared_here_note(
                                      self->name, prev->decl->start));
        }
    }

    if (midsema_type_is_void(&self->type) && self->name) {
        midgen_dynpush(diags, void_var_err(self->name, MIDAST_GET_START(self)));
        MIDAST_GET_ERR(self) = true;
    }

    return qualified;
}

void midpar_parse_var_decl(
    struct midast_VarDecl *self, midlex_TokenIter start,
    midlex_TokenIter *out_end, const enum midlex_TokenType *end_types,
    mid_isize n_end_types, const struct midast_Type *base,
    struct midsema_Scope *parent_scope, struct midpar_ParseVarDeclFlags flags,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    *self = (struct midast_VarDecl){};

    midlex_TokenIter type_end;
    midlex_TokenIter name;
    self->type = midpar_parse_type_no_base(start, &type_end, base, parent_scope,
                                           &name, false, allocs, diags);

    parse_var_name(self, name, flags.add_to_scope, parent_scope, diags);

    midlex_TokenIter assign_idx = type_end;
    self->uses_init_list = assign_idx->type == MIDLEX_TOKENTYPE_L_PAREN ||
                           assign_idx->type == MIDLEX_TOKENTYPE_L_CURLY;
    if (self->uses_init_list)
        self->init_list.braced = assign_idx->type == MIDLEX_TOKENTYPE_L_CURLY;
    bool has_init = assign_idx->type == MIDLEX_TOKENTYPE_ASSIGN;

    struct midsema_Scope *scope =
        midsema_is_identptr_null(&self->ident)
            ? parent_scope
            : midsema_deref_identptr(&self->ident)->parent;

    midlex_TokenIter end = type_end;
    if (self->uses_init_list) {
        end = parse_var_init_list(assign_idx, self, scope, allocs, diags);
    } else if (has_init) {
        end = parse_var_init(assign_idx + 1, end_types, n_end_types, self,
                             flags.skip_init, scope, allocs, diags);
    } else if (self->type.spec == MIDAST_TYPESPEC_AUTO) {
        midgen_dynpush(diags,
                       uninited_deduced_type_err(self->name, "auto", start));
        MIDAST_GET_ERR(self) = true;
    }

    midsema_typecheck_var_decl(self, parent_scope, allocs, diags);

    if (out_end)
        *out_end = end;
}

static struct mid_Diag
func_param_with_qual_name_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "function parameters can't have a qualified name");
}

void midpar_parse_param_decl(struct midast_VarDecl *self,
                             midlex_TokenIter start, midlex_TokenIter *out_end,
                             bool skip_init, struct midsema_Scope *scope,
                             struct midast_Allocators *allocs,
                             struct mid_DiagVec *diags)
{
    *self = (struct midast_VarDecl){};

    midlex_TokenIter type_end;
    midlex_TokenIter name;
    self->type =
        midpar_parse_type(start, &type_end, scope, &name, false, allocs, diags);

    bool qual_name = parse_var_name(self, name, true, scope, diags);

    if (qual_name) {
        midgen_dynpush(diags, func_param_with_qual_name_err(name));
    }

    midlex_TokenIter assign_idx = type_end;
    midlex_TokenIter end = assign_idx;
    if (assign_idx->type == MIDLEX_TOKENTYPE_ASSIGN) {
        end = parse_var_init(assign_idx + 1, nullptr, 0, self, skip_init, scope,
                             allocs, diags);
    }

    midsema_typecheck_var_decl(self, scope, allocs, diags);

    if (out_end)
        *out_end = end;
}

static bool is_end_type(const enum midlex_TokenType *end_types, mid_isize n,
                        enum midlex_TokenType type)
{
    for (mid_isize i = 0; i < n; ++i) {
        if (end_types[i] == type)
            return true;
    }

    return false;
}

void midpar_parse_var_decl_list(
    struct midast_NodePVec *out, struct midast_Node *parent,
    midlex_TokenIter start, midlex_TokenIter *out_end,
    const enum midlex_TokenType *end_types, mid_isize n_end_types,
    struct midpar_ParseVarDeclFlags flags, struct midsema_Scope *scope,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    midlex_TokenIter base_end;
    struct midast_Type base =
        midpar_parse_type_base(start, &base_end, scope, allocs, diags);

    midlex_TokenIter i = base_end;
    do {
        struct midast_VarDecl *inst;
        midgen_bumpmalloc(&allocs->ast, (struct midast_Node **)&inst);

        MIDAST_GET_PARENT(inst) = parent;
        MIDAST_GET_START(inst) = i;
        MIDAST_GET_KIND(inst) = MIDAST_NODE_VAR_DECL;

        midpar_parse_var_decl(inst, i, &i, end_types, n_end_types, &base, scope,
                              flags, allocs, diags);

        midgen_dynpush(out, MIDAST_GET_NODE(inst));

        if (i->type != MIDLEX_TOKENTYPE_COMMA)
            break;
        ++i;
    } while (!is_end_type(end_types, n_end_types, i->type));

    midast_type_deinit(&base);
    if (out_end)
        *out_end = i;
}
