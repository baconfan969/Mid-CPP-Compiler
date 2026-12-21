#include "parser/var_decl.h"
#include "cmd.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "literal.h"
#include "mid_alloc.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/astvec.h"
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

static struct midsema_Ident *add_ident(struct midpar_VarDeclInst *inst,
                                       struct midsema_Scope *scope)
{
    struct midsema_Ident *old = midsema_add_ident(
        scope, &(struct midsema_Ident){.name = inst->name,
                                       .decl = MIDPAR_GET_NODE(inst),
                                       .def = NULL,
                                       .type = inst->type.squals.is_typedef
                                                   ? MIDSEMA_IDENTTYPE_TYPEDEF
                                                   : MIDSEMA_IDENTTYPE_VAR});

    if (!old)
        inst->ident =
            midsema_create_identptr(&scope->idents.arr[scope->idents.len - 1]);

    return old;
}

void midpar_var_decl_inst_deinit(struct midpar_VarDeclInst *self)
{
    if (self->constexpr_val) {
        midlit_value_deinit(self->constexpr_val);
        free(self->constexpr_val);
    }

    if (self->uses_init_list)
        midgen_dyndeinit(&self->init_list.args, midpar_expr_deinit);
    midpar_type_deinit(&self->type);
}

void midpar_copy_var_decl_inst(struct midpar_VarDeclInst *dest,
                               const struct midpar_VarDeclInst *src,
                               struct midsema_Scope *dest_scope,
                               struct midpar_Allocators *allocs)
{
    *dest = *src;

    dest->type = midpar_copy_type(&src->type);

    if (src->uses_init_list) {
        dest->init_list.args = (struct midpar_ExprVec){};
        midgen_dynreserve(&dest->init_list.args, src->init_list.args.len);
        for (mid_isize i = 0; i < src->init_list.args.len; ++i) {
            midgen_dynpush(&dest->init_list.args,
                           midpar_copy_expr(&src->init_list.args.arr[i]));
        }
    } else {
        if (src->init.expr) {
            midgen_bumpmalloc(&allocs->expr, &dest->init.expr);
            *dest->init.expr = midpar_copy_expr(src->init.expr);
        }
    }

    add_ident(dest, dest_scope);
}

void midpar_var_decl_deinit(struct midpar_VarDecl *self)
{
    midgen_dyndeinit(&self->insts);
}

void midpar_copy_var_decl(struct midpar_VarDecl *dest,
                          const struct midpar_VarDecl *src,
                          struct midsema_Scope *dest_scope,
                          struct midpar_Allocators *allocs)
{
    *dest = (struct midpar_VarDecl){};

    auto inst_nodes =
        midpar_copy_nodepvec((const struct midpar_ASTNodePVec *)&src->insts,
                             MIDPAR_GET_NODE(dest), dest_scope, allocs);
    dest->insts = (struct midpar_VarDeclInstPVec){.arr = (void *)inst_nodes.arr,
                                                  .len = inst_nodes.len,
                                                  .cap = inst_nodes.cap};
}

static void resolve_auto(struct midpar_VarDeclInst *inst)
{
    assert(inst->init.expr);
    assert(inst->type.spec == MIDPAR_TYPESPEC_AUTO);
    assert(midsema_n_indir(&inst->type) == 0); // "auto *" not supported yet

    auto init_type = &inst->init.expr->ret;

    inst->type.spec = init_type->spec;
    if (init_type->spec == MIDPAR_TYPESPEC_FPTR) {
        inst->type.fptr = mid_malloc(sizeof(*inst->type.fptr));
        *inst->type.fptr = midpar_copy_fptr_type(init_type->fptr);
    } else if (init_type->spec == MIDPAR_TYPESPEC_ARRAY) {
        inst->type.array = mid_malloc(sizeof(*inst->type.array));
        *inst->type.array = midpar_copy_array_type(init_type->array);
    } else if (midsema_typespec_is_named(init_type->spec)) {
        inst->type.named = init_type->named;
    }

    // the top most CV qualifier is discarded
    for (mid_isize i = 1; i <= midsema_n_indir(init_type); ++i) {
        midgen_dynpush(&inst->type.dquals, init_type->dquals.arr[i]);
    }
}

midlex_TokenIter midpar_parse_var_decl_inst_def(
    struct midpar_VarDeclInst *inst, bool expr_prealloced,
    struct midsema_Scope *scope, struct midpar_Allocators *allocs,
    struct mid_DiagVec *diags)
{
    if (!inst->init.start)
        return nullptr;

    if (!expr_prealloced)
        midgen_bumpmalloc(&allocs->expr, &inst->init.expr);

    midlex_TokenIter end;
    *inst->init.expr =
        midpar_parse_assign_expr(inst->init.start, &end, scope, allocs, diags);

    if (inst->type.spec == MIDPAR_TYPESPEC_AUTO)
        resolve_auto(inst);

    return end;
}

void midpar_parse_var_decl_def(struct midpar_VarDecl *decl,
                               bool exprs_prealloced,
                               struct midsema_Scope *scope,
                               struct midpar_Allocators *allocs,
                               struct mid_DiagVec *diags)
{
    for (mid_isize i = 0; i < decl->insts.len; ++i) {
        auto inst = decl->insts.arr[i];
        midpar_parse_var_decl_inst_def(inst, exprs_prealloced, scope, allocs,
                                       diags);
    }
}

static struct mid_Diag uninited_deduced_type_err(const char *name,
                                                 const char *type,
                                                 midlex_TokenIter tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "declaration of '%s' as a deduced type '%s' needs an initializer",
            name, type),
        .err = MIDDIAG_ERR_BAD_VAR_DECLARATION,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static midlex_TokenIter parse_inst_init_list(midlex_TokenIter lparen,
                                             struct midpar_VarDeclInst *inst,
                                             struct midsema_Scope *scope,
                                             struct midpar_Allocators *allocs,
                                             struct mid_DiagVec *diags)
{
    midlex_TokenIter rparen = inst->init_list.braced
                                  ? midpar_find_twin_curly(lparen, nullptr)
                                  : midpar_find_twin_paren(lparen, nullptr);
    if (!rparen) {
        midgen_dynpush(diags,
                       middiag_expected_token_err(
                           inst->init_list.braced ? "'}'" : "')'", lparen,
                           inst->init_list.braced ? MIDDIAG_ERR_MISSING_CURLY
                                                  : MIDDIAG_ERR_MISSING_PAREN));
        rparen = lparen;
    }

    enum midlex_TokenType end_type = inst->init_list.braced
                                         ? MIDLEX_TOKENTYPE_R_CURLY
                                         : MIDLEX_TOKENTYPE_R_PAREN;

    for (midlex_TokenIter i = lparen + 1; i < rparen; ++i) {
        struct midpar_Expr arg =
            midpar_parse_assign_expr(i, &i, scope, allocs, diags);
        midgen_dynpush(&inst->init_list.args, arg);

        if (i->type != end_type && i->type != MIDLEX_TOKENTYPE_COMMA) {
            midgen_dynpush(
                diags, middiag_expected_token_err("','", lparen,
                                                  MIDDIAG_ERR_MISSING_PAREN));
        }
    }

    return rparen + 1;
}

static midlex_TokenIter
parse_inst_init(midlex_TokenIter start, const enum midlex_TokenType *end_types,
                mid_isize n_end_types, struct midpar_VarDeclInst *inst,
                bool skip_init, struct midsema_Scope *scope,
                struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    inst->init.start = start;
    if (skip_init) {
        return midpar_skip_expr(start, end_types, n_end_types, NULL);
    }
    return midpar_parse_var_decl_inst_def(inst, false, scope, allocs, diags);
}

static struct mid_Diag void_var_err(const char *name, midlex_TokenIter tok,
                                    enum middiag_ErrT type)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("'%s' has incomplete type 'void'", name),
        .err = type,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static bool ident_matches_type(const struct midsema_Ident *ident,
                               const struct midpar_Type *type)
{
    if (type->squals.is_typedef) {
        if (ident->type != MIDSEMA_IDENTTYPE_TYPEDEF)
            return false;

        // make sure the ident is actually a typedef and not a using alias
        if (ident->decl->type != MIDPAR_ASTNODETYPE_VAR_DECL_INST)
            return false;
    } else if (ident->type != MIDSEMA_IDENTTYPE_VAR) {
        return false;
    }

    return midsema_types_are_same(&ident->decl->var_inst.type, type);
}

static struct mid_Diag
var_redeclared_w_type_mismatch_err(const char *name,
                                   const struct midpar_Type *new_type,
                                   const struct midlex_Token *tok)
{
    char *new_str = midsema_type_to_str(new_type, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("'%s' declared with type '%s' which does not "
                                 "match the previous declaration",
                                 name, new_str),
        .err = MIDDIAG_ERR_BAD_TYPE,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(new_str);
    return ret;
}

static bool var_is_initialized(const struct midpar_VarDeclInst *var)
{
    return var->uses_init_list || var->init.expr;
}

static void parse_var_decl_inst_name(struct midpar_VarDeclInst *self,
                                     midlex_TokenIter name_start,
                                     bool add_to_scope,
                                     struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    if (name_start && midpar_is_scope_res(name_start)) {
        struct midsema_Ident *ident =
            midpar_parse_scope_res(name_start, nullptr, scope, diags);
        self->ident = midsema_create_identptr(ident);
        if (ident)
            self->name = ident->name;

        if (ident && !ident_matches_type(ident, &self->type)) {
            midgen_dynpush(
                diags, var_redeclared_w_type_mismatch_err(
                           ident->name, &self->type, MIDPAR_GET_START(self)));
            midgen_dynpush(diags, middiag_ident_declared_here_note(
                                      ident->name, ident->decl->start));
        } else if (ident && var_is_initialized(&ident->def->var_inst)) {
            midgen_dynpush(diags, middiag_ident_redefined_err(
                                      self->name, MIDPAR_GET_START(self),
                                      MIDDIAG_ERR_REDEFINED_IDENTIFIER));
            midgen_dynpush(diags, middiag_ident_declared_here_note(
                                      ident->name, ident->decl->start));
        }
    } else if (name_start) {
        assert(name_start->type == MIDLEX_TOKENTYPE_IDENTIFIER);

        self->name = name_start->ident;
        struct midsema_Ident *prev;
        if (add_to_scope && (prev = add_ident(self, scope))) {
            midgen_dynpush(diags, middiag_ident_redefined_err(
                                      self->name, MIDPAR_GET_START(self),
                                      MIDDIAG_ERR_REDEFINED_IDENTIFIER));
            midgen_dynpush(diags, middiag_ident_declared_here_note(
                                      self->name, prev->decl->start));
        }
    }

    if (midsema_type_is_void(&self->type) && self->name)
        midgen_dynpush(diags, void_var_err(self->name, MIDPAR_GET_START(self),
                                           MIDDIAG_ERR_BAD_VAR_DECLARATION));
}

midlex_TokenIter midpar_parse_var_decl_inst(
    struct midpar_VarDeclInst *self, midlex_TokenIter start,
    const enum midlex_TokenType *end_types, mid_isize n_end_types,
    const struct midpar_Type *base, struct midsema_Scope *parent_scope,
    struct midpar_ParseVarDeclFlags flags, struct midpar_Allocators *allocs,
    struct mid_DiagVec *diags)
{
    *self = (struct midpar_VarDeclInst){};

    midlex_TokenIter type_end;
    midlex_TokenIter name;
    self->type = midpar_parse_type_no_base(start, &type_end, base, parent_scope,
                                           &name, false, allocs, diags);

    parse_var_decl_inst_name(self, name, flags.add_to_scope, parent_scope,
                             diags);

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

    midlex_TokenIter ret = type_end;
    if (self->uses_init_list) {
        ret = parse_inst_init_list(assign_idx, self, scope, allocs, diags);
    } else if (has_init) {
        ret = parse_inst_init(assign_idx + 1, end_types, n_end_types, self,
                              flags.skip_init, scope, allocs, diags);
    } else if (self->type.spec == MIDPAR_TYPESPEC_AUTO) {
        midgen_dynpush(diags,
                       uninited_deduced_type_err(self->name, "auto", start));
    }

    midsema_typecheck_var_decl_inst(self, parent_scope, diags);

    return ret;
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

midlex_TokenIter midpar_parse_var_decl_inst_list(
    midlex_TokenIter start, const enum midlex_TokenType *end_types,
    mid_isize n_end_types, const struct midpar_Type *base,
    struct midpar_VarDeclInstPVec *insts, struct midpar_VarDecl *decl,
    struct midsema_Scope *parent_scope, struct midpar_ParseVarDeclFlags flags,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    auto i = start;
    do {
        struct midpar_VarDeclInst *inst;
        midgen_bumpmalloc(&allocs->ast, (void **)&inst);

        MIDPAR_GET_PARENT(inst) = MIDPAR_GET_NODE(decl);
        MIDPAR_GET_START(inst) = i;
        MIDPAR_GET_TYPE(inst) = MIDPAR_ASTNODETYPE_VAR_DECL_INST;

        i = midpar_parse_var_decl_inst(inst, i, end_types, n_end_types, base,
                                       parent_scope, flags, allocs, diags);

        midgen_dynpush(insts, inst);

        if (flags.single_inst || i->type != MIDLEX_TOKENTYPE_COMMA)
            break;
        ++i;
    } while (!is_end_type(end_types, n_end_types, i->type));

    return i;
}

midlex_TokenIter midpar_parse_var_decl(
    struct midpar_VarDecl *self, midlex_TokenIter start,
    const enum midlex_TokenType *end_types, mid_isize n_end_types,
    struct midpar_ParseVarDeclFlags flags, struct midsema_Scope *parent_scope,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    midlex_TokenIter base_end;
    auto base =
        midpar_parse_type_base(start, &base_end, parent_scope, allocs, diags);

    midlex_TokenIter end = midpar_parse_var_decl_inst_list(
        base_end, end_types, n_end_types, &base, &self->insts, self,
        parent_scope, flags, allocs, diags);

    midpar_type_deinit(&base);
    return end;
}

struct midpar_VarDeclInst *
midpar_decl_inst_of_name(const struct midpar_VarDecl *decl, const char *name)
{
    if (!name)
        return nullptr;

    for (mid_isize i = 0; i < decl->insts.len; ++i) {
        if (!decl->insts.arr[i]->name)
            continue;

        if (!strcmp(decl->insts.arr[i]->name, name))
            return decl->insts.arr[i];
    }

    return NULL;
}
