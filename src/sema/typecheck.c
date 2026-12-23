#include "sema/typecheck.h"
#include "cmd.h"
#include "diag.h"
#include "dynstr.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "literal.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/ast.h"
#include "parser/astvec.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/func_decl.h"
#include "parser/template.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/class.h"
#include "sema/expr.h"
#include "sema/expr_eval.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/init_kind.h"
#include "sema/lookup.h"
#include "sema/scope.h"
#include "sema/storage_duration.h"
#include "sema/type.h"
#include "sema/type_conv.h"
#include "sema/var.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// root - is expr the root of the expression tree
static void typecheck_expr(struct midpar_Expr *expr,
                           struct midsema_Scope *scope,
                           struct mid_DiagVec *diags, bool root);

bool midsema_node_creates_new_type(const struct midpar_ASTNode *node)
{
    switch (node->type) {
    case MIDPAR_ASTNODETYPE_CLASS:
        return true;

    case MIDPAR_ASTNODETYPE_ENUM:
        return true;

    case MIDPAR_ASTNODETYPE_VAR_DECL_INST:
        return node->var_inst.type.squals.is_typedef;

    case MIDPAR_ASTNODETYPE_TMPLT_PARAM:
        return node->tmplt_param.kind == MIDPAR_TMPLTPARAM_TYPE;

    default:
        return false;
    }
}

static struct midpar_Type class_node_type(const struct midpar_ASTNode *node)
{
    auto class_ = &node->class_;

    struct midpar_Type ret = {};
    ret.spec = class_->type == MIDPAR_CLASSTYPE_UNION ? MIDPAR_TYPESPEC_UNION
                                                      : MIDPAR_TYPESPEC_STRUCT;
    ret.named = class_->ident;
    midgen_dynpush(&ret.dquals, (struct midpar_TypeDataQual){});

    return ret;
}

struct midpar_Type midsema_node_type(const struct midpar_ASTNode *node)
{
    if (node->type == MIDPAR_ASTNODETYPE_VAR_DECL_INST) {
        struct midpar_Type type = midpar_copy_type(&node->var_inst.type);
        return type;
    } else if (node->type == MIDPAR_ASTNODETYPE_FUNC_DECL) {
        return midpar_create_func_type(midpar_func_parent(&node->func_decl),
                                       node->func_decl.name);
    } else if (node->type == MIDPAR_ASTNODETYPE_CLASS) {
        return class_node_type(node);
    } else if (node->type == MIDPAR_ASTNODETYPE_TMPLT_PARAM) {
        assert(node->tmplt_param.kind == MIDPAR_TMPLTPARAM_NONTYPE);
        return midpar_copy_type(&node->tmplt_param.non_type.type);
    } else {
        MID_CRASH("fetching the data type of this type of node not supported");
    }
}

static void mark_expr_unknown_ret(struct midpar_Expr *expr)
{
    expr->ret = midpar_create_unknown_type();
}

static void typecheck_strlit_expr(struct midpar_Expr *expr)
{
    // str literals are of type const char[]
    enum midpar_TypeSpec elem_spec;
    switch (expr->type) {
    case MIDPAR_EXPRTYPE_STRING_LIT:
        elem_spec = MIDPAR_TYPESPEC_CHAR;
        break;

    case MIDPAR_EXPRTYPE_WSTRING_LIT:
        elem_spec = MIDPAR_TYPESPEC_WCHAR;
        break;

    case MIDPAR_EXPRTYPE_STRING16_LIT:
        elem_spec = MIDPAR_TYPESPEC_CHAR16;
        break;

    case MIDPAR_EXPRTYPE_STRING32_LIT:
        elem_spec = MIDPAR_TYPESPEC_CHAR32;
        break;

    default:
        MID_CRASH("expr isn't a str lit");
    }

    expr->ret.spec = MIDPAR_TYPESPEC_ARRAY;
    expr->ret.dquals.arr[0].is_const = true;

    expr->ret.array = malloc(sizeof(*expr->ret.array));
    // account for '\0'
    expr->ret.array->len = midlit_v(&expr->info.val)->str.len + 1;
    expr->ret.array->elem = (struct midpar_Type){.spec = elem_spec};
    midgen_dynpush(&expr->ret.array->elem.dquals,
                   (struct midpar_TypeDataQual){.is_const = true});
}

static void typecheck_lit_expr(struct midpar_Expr *expr)
{
    if (expr->type == MIDPAR_EXPRTYPE_STRING_LIT ||
        expr->type == MIDPAR_EXPRTYPE_WSTRING_LIT ||
        expr->type == MIDPAR_EXPRTYPE_STRING16_LIT ||
        expr->type == MIDPAR_EXPRTYPE_STRING32_LIT)
        expr->valtype = MIDPAR_EXPRVALUE_LVALUE;
    else
        expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    midgen_dynpush(&expr->ret.dquals, (struct midpar_TypeDataQual){});

    switch (expr->type) {
    case MIDPAR_EXPRTYPE_CHAR_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_CHAR;
        break;

    case MIDPAR_EXPRTYPE_WCHAR_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_WCHAR;
        break;

    case MIDPAR_EXPRTYPE_CHAR16_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_CHAR16;
        break;

    case MIDPAR_EXPRTYPE_CHAR32_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_CHAR32;
        break;

    case MIDPAR_EXPRTYPE_STRING_LIT:
    case MIDPAR_EXPRTYPE_WSTRING_LIT:
    case MIDPAR_EXPRTYPE_STRING16_LIT:
    case MIDPAR_EXPRTYPE_STRING32_LIT:
        typecheck_strlit_expr(expr);
        break;

    case MIDPAR_EXPRTYPE_INT_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_INT;
        break;
    case MIDPAR_EXPRTYPE_UINT_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_UINT;
        break;

    case MIDPAR_EXPRTYPE_LONG_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_LONG;
        break;
    case MIDPAR_EXPRTYPE_ULONG_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_ULONG;
        break;

    case MIDPAR_EXPRTYPE_LONGLONG_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_LONGLONG;
        break;
    case MIDPAR_EXPRTYPE_ULONGLONG_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_ULONGLONG;
        break;

    case MIDPAR_EXPRTYPE_FLOAT_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_FLOAT;
        break;

    case MIDPAR_EXPRTYPE_DOUBLE_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_DOUBLE;
        break;

    case MIDPAR_EXPRTYPE_LONGDOUBLE_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_LONGDOUBLE;
        break;

    case MIDPAR_EXPRTYPE_BOOL_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_BOOL;
        break;

    case MIDPAR_EXPRTYPE_NULLPTR_LIT:
        expr->ret.spec = MIDPAR_TYPESPEC_NULLPTR;
        break;

    default:
        MID_CRASH("expr isn't a literal");
    }
}

static void typecheck_expr_via_ident(struct midpar_Expr *expr,
                                     const struct midsema_Ident *ident)
{
    assert(!midsema_ident_is_type_name(ident->type));

    // template non-type parameters are prvalues, all other identifiers are
    // lvalues
    expr->valtype = ident->decl->type == MIDPAR_ASTNODETYPE_TMPLT_PARAM
                        ? MIDPAR_EXPRVALUE_PRVALUE
                        : MIDPAR_EXPRVALUE_LVALUE;

    assert(midsema_get_ident_type(ident, &expr->ret));
}

static void typecheck_ident_expr(struct midpar_Expr *expr,
                                 struct midsema_Scope *scope,
                                 struct mid_DiagVec *diags)
{
    assert(expr->type == MIDPAR_EXPRTYPE_IDENTIFIER);

    auto ident = midsema_find_ident(scope, expr->info.ident);
    if (!ident) {
        midgen_dynpush(diags, middiag_ident_undeclared_err(
                                  expr->info.ident, expr->tok,
                                  MIDDIAG_ERR_UNDECLARED_IDENTIFIER));
        expr->ret = midpar_create_unknown_type();
        return;
    }
    assert(ident->decl);

    typecheck_expr_via_ident(expr, ident);
}

static struct mid_Diag
this_outside_nonstatic_method_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "can't use 'this' outside a non-static member function"),
        .err = MIDDIAG_ERR_BAD_THIS_USAGE,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static void typecheck_this_expr(struct midpar_Expr *expr,
                                const struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    assert(expr->type == MIDPAR_EXPRTYPE_THIS);

    // "this" is a prvalue
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    auto func_scope =
        midsema_closest_scope_of_type_const(scope, MIDSEMA_SCOPETYPE_FUNC);
    if (!func_scope) {
        midgen_dynpush(diags, this_outside_nonstatic_method_err(expr->tok));
        goto invalid_this;
    }

    const struct midpar_FuncDecl *func = &func_scope->node->func_decl;
    if (!midsema_func_is_method(func) || func->ret.squals.is_static) {
        midgen_dynpush(diags, this_outside_nonstatic_method_err(expr->tok));
        goto invalid_this;
    }

    assert(midpar_func_parent(func)->type == MIDSEMA_SCOPETYPE_CLASS);
    const struct midpar_Class *class_ = &midpar_func_parent(func)->node->class_;

    expr->ret.spec = class_->type == MIDPAR_CLASSTYPE_UNION
                         ? MIDPAR_TYPESPEC_UNION
                         : MIDPAR_TYPESPEC_STRUCT;
    expr->ret.named = class_->ident;

    midgen_dynpush(
        &expr->ret.dquals,
        ((struct midpar_TypeDataQual){.is_const = func->quals.is_const,
                                      .is_volatile = func->quals.is_volatile}));
    midgen_dynpush(&expr->ret.dquals, ((struct midpar_TypeDataQual){}));

    return;

invalid_this:
    // default to an int*
    expr->ret = midpar_toktype_to_type(MIDLEX_TOKENTYPE_INT);
    midgen_dynpush(&expr->ret.dquals, ((struct midpar_TypeDataQual){}));
}

// also works with member select operators:
//    var.method();
// becomes:
//    var::method();
static void scope_res_name_impl(const struct midpar_Expr *expr,
                                struct mid_Dynstr *str)
{
    if (expr->type == MIDPAR_EXPRTYPE_IDENTIFIER) {
        midstr_append(str, expr->info.ident);
    } else if (expr->type == MIDPAR_EXPRTYPE_THIS) {
        midstr_append(str, "this");
    } else {
        struct midpar_Expr *scope =
            expr->type == MIDPAR_EXPRTYPE_UNARY_SCOPE_RES
                ? NULL
                : &expr->info.args.arr[0];
        struct midpar_Expr *child =
            expr->type == MIDPAR_EXPRTYPE_UNARY_SCOPE_RES
                ? &expr->info.args.arr[0]
                : &expr->info.args.arr[1];

        if (scope && scope->type == MIDPAR_EXPRTYPE_IDENTIFIER)
            midstr_append(str, scope->info.ident);
        else if (scope && scope->type == MIDPAR_EXPRTYPE_THIS)
            midstr_append(str, "this");
        midstr_append(str, "::");

        scope_res_name_impl(child, str);
    }
}

static char *scope_res_name(const struct midpar_Expr *expr)
{
    struct mid_Dynstr ret = {};
    scope_res_name_impl(expr, &ret);
    return ret.str;
}

/*
static const char *scope_res_ident(const struct midpar_Expr *expr)
{
    if (expr->type == MIDPAR_EXPRTYPE_IDENTIFIER)
        return expr->info.ident;
    else if (expr->type == MIDPAR_EXPRTYPE_BIN_SCOPE_RES)
        return scope_res_ident(&expr->info.args.arr[1]);
    else if (expr->type == MIDPAR_EXPRTYPE_UNARY_SCOPE_RES)
        return scope_res_ident(&expr->info.args.arr[0]);
    else if (midpar_is_memb_sel(expr->type))
        return scope_res_ident(&expr->info.args.arr[1]);
    else
        MID_CRASH("expr is not a scope resolution");
}
*/

static struct mid_Diag bad_overload_call_err(const char *name,
                                             const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("call to nonexistent overload of '%s'", name),
        .err = MIDDIAG_ERR_BAD_IDENTIFIER,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static const struct midpar_TypeDataQual *
method_call_this_quals(struct midpar_Expr *call)
{
    const struct midpar_Expr *lhs = &call->info.args.arr[0];

    const struct midpar_TypeDataQualVec *quals =
        &lhs->info.args.arr[0].ret.dquals;
    return &quals->arr[quals->len - 1];
}

static struct mid_Diag no_matching_ctor_err(const struct midpar_Type *type,
                                            const struct midlex_Token *tok)
{
    char *str = midsema_type_to_str(type, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("no matching constructor for '%s'", str),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(str);
    return ret;
}

static struct midpar_FuncDecl *
typecheck_class_type_ctor_call(const struct midpar_Type *type,
                               const struct midpar_Expr *args, mid_isize n_args,
                               const struct midlex_Token *start,
                               struct mid_DiagVec *diags)
{
    auto ident = midsema_deref_identptr(&type->named);

    bool ambiguous;
    struct midpar_FuncDecl *func =
        midsema_find_func(ident->name, args, n_args,
                          ident->class_info.def_scope, true, &ambiguous);

    if (ambiguous)
        midgen_dynpush(diags, middiag_ambiguous_special_func_call_err(
                                  "constructor", start));

    return func;
}

// returns whether or not the ctor is correct
static bool typecheck_generic_type_ctor_call(const struct midpar_Type *type,
                                             const struct midpar_Expr *args,
                                             mid_isize n_args,
                                             const struct midsema_Scope *scope)
{
    if (n_args > 1)
        return false;
    else if (n_args == 0)
        return midsema_type_is_default_constructible(type, scope);

    return midsema_can_convert(&args[0].ret, args[0].valtype, type);
}

// returns true if a ctor was found, false otherwise.
// out_ctor       - can not be NULL. set to NULL if there isn't a ctor, tho
//                  that doesn't necessarily mean the function failed.
static bool typecheck_ctor_call(const struct midpar_Type *type,
                                const struct midpar_Expr *args,
                                mid_isize n_args,
                                const struct midlex_Token *start,
                                struct midpar_FuncDecl **out_ctor,
                                const struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    if (midsema_type_is_class(type)) {
        *out_ctor =
            typecheck_class_type_ctor_call(type, args, n_args, start, diags);
        return *out_ctor != nullptr;
    } else {
        *out_ctor = nullptr;
        return typecheck_generic_type_ctor_call(type, args, n_args, scope);
    }
}

static struct mid_Diag note_func_candidate(const struct midpar_FuncDecl *func)
{
    return (struct mid_Diag){
        .pos = MIDPAR_GET_START(func)->pos,
        .line = MIDPAR_GET_START(func)->line,
        .msg = midcmd_fmt_to_str("candidate not viable"),
        .type = MIDDIAG_TYPE_NOTE,
    };
}

static void note_func_candidates(const char *name,
                                 const struct midpar_Expr *args,
                                 mid_isize n_args, struct midsema_Scope *scope,
                                 bool is_qualified, struct mid_DiagVec *diags)
{
    auto cands =
        midsema_find_candidate_funcs(name, args, n_args, scope, is_qualified);

    for (mid_isize i = 0; i < cands.len; ++i) {
        midgen_dynpush(diags, note_func_candidate(cands.arr[i]));
    }

    midgen_dyndeinit(&cands);
}

static void note_method_candidates(const char *name,

                                   struct midsema_Scope *scope,
                                   struct mid_DiagVec *diags)
{
    auto cands = midsema_find_candidate_methods(name, scope);

    for (mid_isize i = 0; i < cands.len; ++i) {
        midgen_dynpush(diags, note_func_candidate(cands.arr[i]));
    }

    midgen_dyndeinit(&cands);
}

static void set_func_call_node(struct midpar_Expr *expr,
                               struct midsema_Scope *scope,
                               struct mid_DiagVec *diags)
{
    const struct midpar_Expr *lhs = &expr->info.args.arr[0];

    bool qualified =
        midsema_is_scope_res(lhs->type) || midsema_is_memb_sel(lhs->type);
    char *qual_name = scope_res_name(lhs);

    struct midsema_Scope *res =
        lhs->ret.spec == MIDPAR_TYPESPEC_FUNC ? lhs->ret.func.scope : scope;

    if (lhs->ret.spec == MIDPAR_TYPESPEC_FUNC) {
        // bum ass code
        bool is_method = midsema_is_memb_sel(lhs->type);

        bool ambiguous;
        if (is_method)
            expr->node = MIDPAR_GET_NODE(
                midsema_find_method(lhs->ret.func.name, &expr->info.args.arr[1],
                                    expr->info.args.len - 1, res,
                                    method_call_this_quals(expr), &ambiguous));
        else
            expr->node = MIDPAR_GET_NODE(midsema_find_func(
                lhs->ret.func.name, &expr->info.args.arr[1],
                expr->info.args.len - 1, res, qualified, &ambiguous));

        if (ambiguous)
            midgen_dynpush(diags, middiag_ambiguous_func_call_err(
                                      lhs->ret.func.name, expr->tok));

        if (!expr->node) {
            midgen_dynpush(diags, bad_overload_call_err(qual_name, lhs->tok));
            if (is_method)
                note_method_candidates(lhs->ret.func.name, res, diags);
            else
                note_func_candidates(
                    lhs->ret.func.name, &expr->info.args.arr[1],
                    expr->info.args.len - 1, res, qualified, diags);
        } else {
#ifdef MIDPAR_DEBUG_LOG_CALLS
            printf("calling func at %d:%d\n", expr->node->start->pos.line,
                   expr->node->start->pos.column);
#endif
        }
    } else if (lhs->ret.spec == MIDPAR_TYPESPEC_FPTR) {
        MID_CRASH("calling function ptrs not implemented");
    } else {
        midgen_dynpush(diags, middiag_func_undeclared_err(
                                  lhs->info.ident, lhs->tok,
                                  MIDDIAG_ERR_UNDECLARED_FUNCTION));
    }

    free(qual_name);
}

static void typecheck_functional_cast_expr(struct midpar_Expr *expr,
                                           const struct midsema_Scope *scope,
                                           struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    const struct midpar_Type *type = &expr->ret;
    expr->ret = midpar_copy_type(type);

    const struct midpar_Expr *args = &expr->info.args.arr[0];
    mid_isize n_args = expr->info.args.len;

    struct midpar_FuncDecl *ctor;
    if (!typecheck_ctor_call(type, args, n_args, expr->tok, &ctor, scope,
                             diags)) {
        midgen_dynpush(diags, no_matching_ctor_err(type, expr->tok));
        return;
    }

    expr->node = MIDPAR_GET_NODE(ctor);
}

static void add_call_implicit_casts(const struct midpar_FuncDecl *callee,
                                    struct midpar_Expr *args, mid_isize n_args,
                                    const struct midsema_Scope *scope,
                                    struct mid_DiagVec *diags)
{
    for (mid_isize i = 0; i < n_args; ++i) {
        // FIXME: add implicit casts for default argument promotions
        if (i >= callee->params.len)
            continue;

        const struct midpar_Type *param =
            &callee->params.arr[i]->insts.arr[0]->type;

        if (midsema_type_is_ref(param)) {
            struct midpar_FuncDecl *conv;
            enum midsema_TypeConvRank rank = midsema_get_implicit_ref_bind_rank(
                param, &args[i], param->lv_ref, true, &conv, scope, diags);

            if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH &&
                rank != MIDSEMA_TYPE_CONV_FAILURE)
                midsema_add_implicit_cast(param, &args[i], conv, rank, scope);
        } else {
            midsema_apply_copy_init(param, &args[i], nullptr, scope, diags);
        }
    }
}

static void typecheck_call_expr(struct midpar_Expr *expr,
                                struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    set_func_call_node(expr, scope, diags);
    if (!expr->node)
        return;

    add_call_implicit_casts(&expr->node->func_decl, &expr->info.args.arr[1],
                            expr->info.args.len - 1, scope, diags);

    expr->ret = midpar_copy_type(&expr->node->func_decl.ret);

    if (expr->node->func_decl.ret.lv_ref)
        expr->valtype = MIDPAR_EXPRVALUE_LVALUE;
    else if (expr->node->func_decl.ret.rv_ref)
        expr->valtype = MIDPAR_EXPRVALUE_XVALUE;
    else
        expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
}

static void typecheck_assignment_expr(struct midpar_Expr *expr,
                                      struct mid_DiagVec *diags)
{
    auto lhs = &expr->info.args.arr[0];

    if (lhs->valtype != MIDPAR_EXPRVALUE_LVALUE)
        midgen_dynpush(
            diags,
            ((struct mid_Diag){
                .pos = expr->tok->pos,
                .line = expr->tok->line,
                .msg = midcmd_fmt_to_str("can't assign to %s",
                                         lhs->valtype == MIDPAR_EXPRVALUE_XVALUE
                                             ? "an xvalue"
                                             : "a prvalue"),
                .err = MIDDIAG_ERR_BAD_ASSIGNMENT,
                .type = MIDDIAG_TYPE_ERROR,
            }));

    expr->ret = midpar_copy_type(&lhs->ret);
}

static void typecheck_inc_dec_expr(struct midpar_Expr *expr,
                                   struct mid_DiagVec *diags)
{
    bool is_prefix = expr->type == MIDPAR_EXPRTYPE_PREFIX_INC ||
                     expr->type == MIDPAR_EXPRTYPE_PREFIX_DEC;
    bool is_inc = expr->type == MIDPAR_EXPRTYPE_PREFIX_INC ||
                  expr->type == MIDPAR_EXPRTYPE_POSTFIX_INC;

    expr->valtype =
        is_prefix ? MIDPAR_EXPRVALUE_LVALUE : MIDPAR_EXPRVALUE_PRVALUE;

    if (expr->info.args.arr[0].valtype != MIDPAR_EXPRVALUE_LVALUE)
        midgen_dynpush(
            diags,
            ((struct mid_Diag){
                .pos = expr->tok->pos,
                .line = expr->tok->line,
                .msg = midcmd_fmt_to_str("%s %s requires an lvalue",
                                         is_prefix ? "prefix" : "postfix",
                                         is_inc ? "increment" : "decrement"),
                .err = MIDDIAG_ERR_BAD_ASSIGNMENT,
                .type = MIDDIAG_TYPE_ERROR,
            }));

    expr->ret = midpar_copy_type(&expr->info.args.arr[0].ret);
}

static void typecheck_deref_expr(struct midpar_Expr *expr,
                                 struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_LVALUE;

    auto arg = &expr->info.args.arr[0];

    if (midsema_n_indir(&arg->ret) == 0) {
        char *tname = midsema_type_to_str(&arg->ret, nullptr);
        midgen_dynpush(
            diags,
            ((struct mid_Diag){
                .pos = expr->tok->pos,
                .line = expr->tok->line,
                .msg = midcmd_fmt_to_str("cannot dereference type '%s'", tname),
                .err = MIDDIAG_ERR_BAD_DEREF,
                .type = MIDDIAG_TYPE_ERROR,
            }));
        free(tname);
        expr->ret = midpar_copy_type(&arg->ret);
    } else {
        bool failed;
        expr->ret = midsema_deref_type(&arg->ret, &failed);
        assert(!failed);
    }
}

static void typecheck_ref_expr(struct midpar_Expr *expr,
                               struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    if (expr->info.args.arr[0].valtype != MIDPAR_EXPRVALUE_LVALUE)
        midgen_dynpush(diags,
                       ((struct mid_Diag){
                           .pos = expr->tok->pos,
                           .line = expr->tok->line,
                           .msg = midcmd_fmt_to_str("cannot reference rvalue"),
                           .err = MIDDIAG_ERR_BAD_REF,
                           .type = MIDDIAG_TYPE_ERROR,
                       }));

    bool failed;
    expr->ret = midsema_ref_type(&expr->info.args.arr[0].ret, &failed);
    assert(!failed);
}

static void typecheck_arr_subscr_expr(struct midpar_Expr *expr,
                                      struct mid_DiagVec *diags)
{
    auto lhs = &expr->info.args.arr[0];
    auto rhs = &expr->info.args.arr[1];

    bool lhs_valid = lhs->ret.spec == MIDPAR_TYPESPEC_ARRAY ||
                     midsema_n_indir(&lhs->ret) > 0;
    bool rhs_valid = rhs->ret.spec == MIDPAR_TYPESPEC_ARRAY ||
                     midsema_n_indir(&rhs->ret) > 0;

    bool lhs_int = midsema_type_is_integral(&lhs->ret);
    bool rhs_int = midsema_type_is_integral(&rhs->ret);

    if (!(lhs_valid && rhs_int) && !(rhs_valid && lhs_int)) {
        char *lhs_tname = midsema_type_to_str(&lhs->ret, nullptr);
        char *rhs_tname = midsema_type_to_str(&rhs->ret, nullptr);
        midgen_dynpush(
            diags,
            ((struct mid_Diag){
                .pos = expr->tok->pos,
                .line = expr->tok->line,
                .msg = midcmd_fmt_to_str("cannot subscript types '%s' and '%s'",
                                         lhs_tname, rhs_tname),
                .err = MIDDIAG_ERR_BAD_ARRAY_SUBSCRIPT,
                .type = MIDDIAG_TYPE_ERROR,
            }));
        free(lhs_tname);
        free(rhs_tname);
        return;
    }

    if ((lhs_valid && lhs->valtype == MIDPAR_EXPRVALUE_LVALUE) ||
        (rhs_valid && rhs->valtype == MIDPAR_EXPRVALUE_LVALUE) ||
        midsema_n_indir(&lhs->ret) > 0 || midsema_n_indir(&rhs->ret) > 0) {
        expr->valtype = MIDPAR_EXPRVALUE_LVALUE;
    } else {
        expr->valtype = MIDPAR_EXPRVALUE_XVALUE;
    }

    const struct midpar_Expr *arr = lhs_valid ? lhs : rhs;

    if (midsema_n_indir(&arr->ret) > 0) {
        expr->ret = midsema_deref_type(&arr->ret, nullptr);
    } else {
        assert(midsema_type_is_array(&arr->ret));
        expr->ret = midpar_copy_type(&arr->ret.array->elem);
    }
}

static void typecheck_comma_expr(struct midpar_Expr *expr)
{
    auto rhs = &expr->info.args.arr[1];

    expr->valtype = rhs->valtype;
    expr->ret = midpar_copy_type(&rhs->ret);
}

static struct mid_Diag cond_one_result_void_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = strdup("only one result of conditional '?' expression is void"),
        .err = MIDDIAG_ERR_BAD_CONDITIONAL,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static void typecheck_conditional_expr(struct midpar_Expr *expr,
                                       struct mid_DiagVec *diags)
{
    // e1 ? e2 : e3

    (void)cond_one_result_void_err(expr->tok);
    (void)expr;
    (void)diags;
    MID_CRASH("haven't implemented typechecking the conditional operator");

#if 0
    auto e2 = &expr->info.args.arr[1];
    auto e3 = &expr->info.args.arr[2];

    bool e2_void =
        e2->ret.spec == MIDPAR_TYPESPEC_VOID && midsema_n_indir(&e2->ret) == 0;
    bool e3_void =
        e3->ret.spec == MIDPAR_TYPESPEC_VOID && midsema_n_indir(&e3->ret) == 0;

    if (e2_void && e3_void) {
        expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
        expr->ret = midpar_copy_type(&e2->ret);
    } else if (e2_void) {
        if (e3->type != MIDPAR_EXPRTYPE_THROW)
            midgen_dynpush(diags, cond_one_result_void_err(e3->tok));
        expr->valtype = e3->valtype;
        expr->ret = midpar_copy_type(&e3->ret);
    } else if (e3_void) {
        if (e2->type != MIDPAR_EXPRTYPE_THROW)
            midgen_dynpush(diags, cond_one_result_void_err(e2->tok));
        expr->valtype = e2->valtype;
        expr->ret = midpar_copy_type(&e2->ret);
    }
#endif
}

static struct mid_Diag bad_operands(const struct midpar_Expr *expr,
                                    const char *type,
                                    enum middiag_ErrT err_type)
{
    bool unary = expr->info.args.len == 1;

    auto lhs = &expr->info.args.arr[0];
    auto rhs = &expr->info.args.arr[1];

    char *lhs_tname = midsema_type_to_str(&lhs->ret, nullptr);
    char *rhs_tname = unary ? NULL : midsema_type_to_str(&rhs->ret, nullptr);
    struct mid_Diag ret;
    if (unary) {
        ret = (struct mid_Diag){
            .pos = expr->tok->pos,
            .line = expr->tok->line,
            .msg = midcmd_fmt_to_str("%s operator can not operate on '%s'",
                                     type, lhs_tname),
            .err = err_type,
            .type = MIDDIAG_TYPE_ERROR,
        };
    } else {
        ret = (struct mid_Diag){
            .pos = expr->tok->pos,
            .line = expr->tok->line,
            .msg = midcmd_fmt_to_str(
                "%s operator can not operate on '%s' and '%s'", type, lhs_tname,
                rhs_tname),
            .err = err_type,
            .type = MIDDIAG_TYPE_ERROR,
        };
    }
    free(lhs_tname);
    free(rhs_tname);

    return ret;
}

static enum midpar_TypeSpec op_prom_typespec(enum midpar_TypeSpec spec)
{
    if (midsema_typespec_is_integral(spec))
        return midsema_integral_typespec_prom(spec);
    else if (midsema_typespec_is_floating(spec))
        return spec;
    else {
        // stack trace generator
        // *(volatile int *)0 = 10;
        MID_CRASH("can't promote type spec");
    }
}

static struct midpar_Type op_prom_type(struct midpar_Type *type)
{
    auto ret = midpar_copy_type(type);
    ret.spec = op_prom_typespec(ret.spec);
    return ret;
}

static bool is_ptr_arith_op(enum midpar_ExprType op)
{
    return op == MIDPAR_EXPRTYPE_ADD || op == MIDPAR_EXPRTYPE_SUB;
}

static bool is_flt_arith_op(enum midpar_ExprType op)
{
    return op == MIDPAR_EXPRTYPE_ADD || op == MIDPAR_EXPRTYPE_SUB ||
           op == MIDPAR_EXPRTYPE_MUL || op == MIDPAR_EXPRTYPE_DIV ||
           op == MIDPAR_EXPRTYPE_UNARY_PLUS ||
           op == MIDPAR_EXPRTYPE_UNARY_MINUS;
}

// implicitly converts all of expr's children to expr's return type
static void implicit_conv_children(struct midpar_Expr *expr,
                                   const struct midsema_Scope *scope,
                                   struct mid_DiagVec *diags)
{
    for (mid_isize i = 0; i < expr->info.args.len; ++i) {
        struct midpar_Expr *child = &expr->info.args.arr[i];

        struct midpar_FuncDecl *conv;
        enum midsema_TypeConvRank rank = midsema_get_implicit_conv_rank(
            &expr->ret, child, true, true, &conv, scope, diags);
        if (rank != MIDSEMA_TYPE_CONV_FAILURE &&
            rank != MIDSEMA_TYPE_CONV_EXACT_MATCH)
            midsema_add_implicit_cast(&expr->ret, child, conv, rank, scope);
    }
}

static void typecheck_arith_bin_op_expr(struct midpar_Expr *expr,
                                        const struct midsema_Scope *scope,
                                        struct mid_DiagVec *diags)
{
    auto lhs = &expr->info.args.arr[0];
    auto rhs = &expr->info.args.arr[1];

    bool lhs_ptr = midsema_n_indir(&lhs->ret) > 0;
    bool rhs_ptr = midsema_n_indir(&rhs->ret) > 0;

    bool bad_op_types;
    if (midsema_type_is_void(&lhs->ret) || midsema_type_is_void(&rhs->ret)) {
        bad_op_types = true;
    } else if (is_ptr_arith_op(expr->type)) {
        if (lhs_ptr && rhs_ptr)
            bad_op_types = true;
        else if (lhs_ptr)
            bad_op_types = !midsema_typespec_is_integral(rhs->ret.spec);
        else if (rhs_ptr)
            bad_op_types = midsema_typespec_is_integral(lhs->ret.spec);
        else
            bad_op_types = false;
    } else {
        bad_op_types = lhs_ptr || rhs_ptr;
    }

    bool lhs_flt = !lhs_ptr && midsema_typespec_is_floating(lhs->ret.spec);
    bool rhs_flt = !rhs_ptr && midsema_typespec_is_floating(rhs->ret.spec);

    if (bad_op_types) {
        midgen_dynpush(diags, bad_operands(expr, "arithmetic",
                                           MIDDIAG_ERR_BAD_ARITHMETIC_OP));
        expr->ret = midpar_create_unknown_type();
    } else if (lhs_ptr) {
        expr->ret = midpar_copy_type(&lhs->ret);
    } else if (rhs_ptr) {
        expr->ret = midpar_copy_type(&rhs->ret);
    } else if ((lhs_flt || rhs_flt) && !is_flt_arith_op(expr->type)) {
        const char *name =
            expr->type == MIDPAR_EXPRTYPE_MOD ? "module" : "bitwise";
        midgen_dynpush(diags,
                       bad_operands(expr, name, MIDDIAG_ERR_BAD_ARITHMETIC_OP));
        expr->ret = midpar_create_unknown_type();
    } else {
        int32_t lhs_rank =
            midsema_typespec_conv_rank(op_prom_typespec(lhs->ret.spec));
        int32_t rhs_rank =
            midsema_typespec_conv_rank(op_prom_typespec(rhs->ret.spec));
        expr->ret = lhs_rank > rhs_rank ? op_prom_type(&lhs->ret)
                                        : op_prom_type(&rhs->ret);
        implicit_conv_children(expr, scope, diags);
    }
}

static void typecheck_arith_unary_op_expr(struct midpar_Expr *expr,
                                          struct mid_DiagVec *diags)
{
    auto arg = &expr->info.args.arr[0];
    expr->ret = op_prom_type(&arg->ret);

    bool arg_ptr = midsema_n_indir(&arg->ret) > 0;

    bool bad_op_types = arg_ptr;

    if (bad_op_types) {
        midgen_dynpush(diags, bad_operands(expr, "arithmetic",
                                           MIDDIAG_ERR_BAD_ARITHMETIC_OP));
    }
}

static void typecheck_arith_op_expr(struct midpar_Expr *expr,
                                    const struct midsema_Scope *scope,
                                    struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    if (midsema_is_unaryop(expr->type))
        typecheck_arith_unary_op_expr(expr, diags);
    else
        typecheck_arith_bin_op_expr(expr, scope, diags);
}

// TODO: implement these
static void typecheck_logical_unary_op_expr(struct midpar_Expr *expr,
                                            struct mid_DiagVec *diags)
{
    (void)expr;
    (void)diags;
}

static void typecheck_logical_bin_op_expr(struct midpar_Expr *expr,
                                          struct mid_DiagVec *diags)
{
    (void)expr;
    (void)diags;
}

static void typecheck_logical_op_expr(struct midpar_Expr *expr,
                                      struct mid_DiagVec *diags)
{
    MID_CRASH("typechecking logical op exprs hasn't been implemented yet");

    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    expr->ret = midpar_toktype_to_type(MIDLEX_TOKENTYPE_BOOL);

    if (midsema_is_unaryop(expr->type))
        typecheck_logical_unary_op_expr(expr, diags);
    else
        typecheck_logical_bin_op_expr(expr, diags);
}

static void typecheck_comp_op_expr(struct midpar_Expr *expr,
                                   struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    expr->ret = midpar_toktype_to_type(MIDLEX_TOKENTYPE_BOOL);

    auto lhs = &expr->info.args.arr[0];
    auto rhs = &expr->info.args.arr[1];

    bool lhs_ptr = midsema_n_indir(&lhs->ret) > 0;
    bool lhs_void_ptr =
        lhs->ret.spec == MIDPAR_TYPESPEC_VOID && midsema_n_indir(&lhs->ret);
    bool rhs_ptr = midsema_n_indir(&rhs->ret) > 0;
    bool rhs_void_ptr =
        rhs->ret.spec == MIDPAR_TYPESPEC_VOID && midsema_n_indir(&rhs->ret);

    bool eq = lhs->ret.spec == rhs->ret.spec && midsema_n_indir(&lhs->ret) &&
              midsema_n_indir(&rhs->ret);

    // an arithmetic operator can operate on primitives, ptrs of the same type,
    // or a ptr and a void ptr
    bool bad_op_types =
        (lhs_ptr || rhs_ptr) && (!eq && (!lhs_void_ptr && !rhs_void_ptr));

    if (bad_op_types) {
        midgen_dynpush(
            diags, bad_operands(expr, "comp", MIDDIAG_ERR_BAD_COMPARISON_OP));
    }
}

static struct mid_Diag ident_not_nce_err(const char *ident,
                                         const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "identifier '%s' does not refer to a namespace, class or enum",
            ident),
        .err = MIDDIAG_ERR_BAD_IDENTIFIER,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static void bin_scope_res_scope(struct midpar_Expr *expr,
                                struct midsema_Scope *scope,
                                struct mid_DiagVec *diags);

// returns NULL on failure
static struct midsema_IdentPtr bin_scope_get_lhs(struct midpar_Expr *lhs,
                                                 struct midsema_Scope *scope,
                                                 struct mid_DiagVec *diags)
{
    struct midsema_IdentPtr ident = {};
    if (lhs->type == MIDPAR_EXPRTYPE_IDENTIFIER) {
        struct midsema_Ident *raw = midsema_find_ident(scope, lhs->info.ident);

        if (!raw) {
            midgen_dynpush(diags, middiag_ident_undeclared_err(
                                      lhs->info.ident, lhs->tok,
                                      MIDDIAG_ERR_UNDECLARED_IDENTIFIER));
        } else if (!midsema_is_nce_ident(raw->type)) {
            midgen_dynpush(diags, ident_not_nce_err(lhs->info.ident, lhs->tok));
        } else {
            ident = midsema_create_identptr(raw);
        }
    } else {
        bin_scope_res_scope(lhs, scope, diags);
        ident = lhs->scope_res_ident;
    }

    return ident;
}

static void bin_scope_res_scope(struct midpar_Expr *expr,
                                struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    assert(expr->type == MIDPAR_EXPRTYPE_BIN_SCOPE_RES);

    struct midpar_Expr *lhs = &expr->info.args.arr[0];
    const struct midpar_Expr *rhs = &expr->info.args.arr[1];
    assert(rhs->type == MIDPAR_EXPRTYPE_IDENTIFIER);

    struct midsema_IdentPtr lhs_ident = bin_scope_get_lhs(lhs, scope, diags);
    if (midsema_is_identptr_null(&lhs_ident))
        return;

    const struct midsema_Scope *lhs_scope =
        midsema_ident_child_scope(midsema_deref_identptr(&lhs_ident));

    struct midsema_Ident *raw =
        midsema_find_local_ident(lhs_scope, rhs->info.ident);
    if (!raw) {
        midgen_dynpush(diags, middiag_ident_undeclared_err(
                                  rhs->info.ident, rhs->tok,
                                  MIDDIAG_ERR_UNDECLARED_IDENTIFIER));
        return;
    }

    expr->scope_res_ident = midsema_create_identptr(raw);
}

static void unary_scope_res_scope(struct midpar_Expr *expr,
                                  struct midsema_Scope *scope,
                                  struct mid_DiagVec *diags)
{
    const struct midpar_Expr *child = &expr->info.args.arr[0];
    assert(child->type == MIDPAR_EXPRTYPE_IDENTIFIER);

    struct midsema_Ident *raw =
        midsema_find_local_ident(scope->parent, child->info.ident);
    if (!raw) {
        midgen_dynpush(diags, middiag_ident_undeclared_err(
                                  child->info.ident, child->tok,
                                  MIDDIAG_ERR_UNDECLARED_IDENTIFIER));
        return;
    }

    expr->scope_res_ident = midsema_create_identptr(raw);
}

static void typecheck_scope_res_expr(struct midpar_Expr *expr,
                                     struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    if (expr->type == MIDPAR_EXPRTYPE_BIN_SCOPE_RES)
        bin_scope_res_scope(expr, scope, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_UNARY_SCOPE_RES)
        unary_scope_res_scope(expr, scope, diags);

    if (midsema_is_identptr_null(&expr->scope_res_ident)) {
        expr->ret = midpar_create_unknown_type();
        return;
    }

    typecheck_expr_via_ident(expr,
                             midsema_deref_identptr(&expr->scope_res_ident));
}

static struct mid_Diag
memb_sel_lhs_not_class_err(const struct midpar_Expr *memb_sel)
{
    char *lhs_type =
        midsema_type_to_str(&memb_sel->info.args.arr[0].ret, nullptr);

    struct mid_Diag ret = {
        .pos = memb_sel->tok->pos,
        .line = memb_sel->tok->line,
        .msg = midcmd_fmt_to_str(
            "member select lhs '%s' is not a class or union", lhs_type),
        .err = MIDDIAG_ERR_BAD_MEMB_SEL,
        .type = MIDDIAG_TYPE_ERROR};

    free(lhs_type);
    return ret;
}

static struct mid_Diag
memb_sel_expects_ptr_err(const struct midpar_Expr *memb_sel)
{
    char *lhs_type =
        midsema_type_to_str(&memb_sel->info.args.arr[0].ret, nullptr);

    struct mid_Diag ret = {
        .pos = memb_sel->tok->pos,
        .line = memb_sel->tok->line,
        .msg = midcmd_fmt_to_str("member select lhs '%s' is not a pointer",
                                 lhs_type),
        .err = MIDDIAG_ERR_BAD_MEMB_SEL,
        .type = MIDDIAG_TYPE_ERROR};

    free(lhs_type);
    return ret;
}

static struct mid_Diag
memb_sel_expects_non_ptr_err(const struct midpar_Expr *memb_sel)
{
    char *lhs_type =
        midsema_type_to_str(&memb_sel->info.args.arr[0].ret, nullptr);

    struct mid_Diag ret = {.pos = memb_sel->tok->pos,
                           .line = memb_sel->tok->line,
                           .msg = midcmd_fmt_to_str(
                               "member select lhs '%s' is a pointer", lhs_type),
                           .err = MIDDIAG_ERR_BAD_MEMB_SEL,
                           .type = MIDDIAG_TYPE_ERROR};

    free(lhs_type);
    return ret;
}

static bool memb_sel_expects_ptr(enum midpar_ExprType type)
{
    return type == MIDPAR_EXPRTYPE_PTR_MEMB_SEL ||
           type == MIDPAR_EXPRTYPE_PTR_TO_PTR_MEMB_SEL;
}

static struct mid_Diag unknown_field_err(const char *field, const char *class_,
                                         bool is_union,
                                         const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("unknown field '%s' in %s '%s'", field,
                                 is_union ? "union" : "class", class_),
        .err = MIDDIAG_ERR_BAD_IDENTIFIER,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static void typecheck_memb_sel(struct midpar_Expr *expr,
                               struct midsema_Scope *scope,
                               struct mid_DiagVec *diags)
{
    auto lhs = &expr->info.args.arr[0];
    auto rhs = &expr->info.args.arr[1];

    typecheck_expr(lhs, scope, diags, false);
    if (!midsema_type_is_typecheckable(&lhs->ret)) {
        mark_expr_unknown_ret(expr);
        return;
    }

    if (lhs->ret.spec != MIDPAR_TYPESPEC_STRUCT &&
        lhs->ret.spec != MIDPAR_TYPESPEC_UNION) {
        midgen_dynpush(diags, memb_sel_lhs_not_class_err(expr));
        return;
    } else if (memb_sel_expects_ptr(expr->type) &&
               midsema_n_indir(&lhs->ret) != 1) {
        midgen_dynpush(diags, memb_sel_expects_ptr_err(expr));
    } else if (!memb_sel_expects_ptr(expr->type) &&
               midsema_n_indir(&lhs->ret) != 0) {
        midgen_dynpush(diags, memb_sel_expects_non_ptr_err(expr));
    } else if (rhs->type != MIDPAR_EXPRTYPE_IDENTIFIER) {
        midgen_dynpush(
            diags, middiag_expected_token_err("identifier", expr->tok,
                                              MIDDIAG_ERR_MISSING_IDENTIFIER));
        return;
    }

    const struct midpar_Class *class_ =
        &midsema_deref_identptr(&lhs->ret.named)->decl->class_;
    const char *field_name = rhs->info.ident;
    const struct midpar_ASTNode *field =
        midsema_class_find_field(class_, field_name);
    if (!field) {
        midgen_dynpush(diags,
                       unknown_field_err(field_name, class_->name,
                                         class_->type == MIDPAR_CLASSTYPE_UNION,
                                         rhs->tok));
        return;
    }

    if (field->type == MIDPAR_ASTNODETYPE_VAR_DECL_INST) {
        expr->ret = midpar_copy_type(&field->var_inst.type);
        expr->valtype = MIDPAR_EXPRVALUE_LVALUE;
    } else {
        assert(field->type == MIDPAR_ASTNODETYPE_FUNC_DECL);
        expr->ret = midpar_create_func_type(
            midsema_deref_identptr(&class_->ident)->class_info.def_scope,
            field->func_decl.name);
        expr->valtype = MIDPAR_EXPRVALUE_LVALUE;
    }
}

static void typecheck_sizeof_expr(struct midpar_Expr *expr)
{
    expr->ret = midpar_create_simple_type(MIDPAR_TYPEALIAS_SIZET, 0);
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
}

static void typecheck_op_expr(struct midpar_Expr *expr,
                              struct midsema_Scope *scope,
                              struct mid_DiagVec *diags)
{
    if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL)
        typecheck_call_expr(expr, scope, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_FUNCTIONAL_CAST)
        typecheck_functional_cast_expr(expr, scope, diags);
    else if (midsema_is_assignment(expr->type))
        typecheck_assignment_expr(expr, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_PREFIX_INC ||
             expr->type == MIDPAR_EXPRTYPE_PREFIX_DEC ||
             expr->type == MIDPAR_EXPRTYPE_POSTFIX_INC ||
             expr->type == MIDPAR_EXPRTYPE_POSTFIX_DEC)
        typecheck_inc_dec_expr(expr, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_DEREF)
        typecheck_deref_expr(expr, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_REF)
        typecheck_ref_expr(expr, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_ARRAY_SUBSCR)
        typecheck_arr_subscr_expr(expr, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_COMMA)
        typecheck_comma_expr(expr);
    else if (expr->type == MIDPAR_EXPRTYPE_CONDITIONAL)
        typecheck_conditional_expr(expr, diags);
    else if (midsema_is_arith_op(expr->type))
        typecheck_arith_op_expr(expr, scope, diags);
    else if (midsema_is_logical_op(expr->type))
        typecheck_logical_op_expr(expr, diags);
    else if (midsema_is_comp_op(expr->type))
        typecheck_comp_op_expr(expr, diags);
    else if (midsema_is_scope_res(expr->type))
        typecheck_scope_res_expr(expr, scope, diags);
    else if (midsema_is_memb_sel(expr->type))
        typecheck_memb_sel(expr, scope, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_SIZEOF)
        typecheck_sizeof_expr(expr);
    else if (expr->type == MIDPAR_EXPRTYPE_INVALID)
        return;
    else {
        printf("expr type = %s\n", midpar_exprtype_name(expr->type));
        printf("op at %" PRId32 ":%" PRId32 "\n", expr->tok->pos.line,
               expr->tok->pos.column);
        printf("op type = %d\n", expr->type);
        MID_CRASH("typechecking op not implemented");
    }
}

static void typecheck_overloaded_op(struct midpar_Expr *expr,
                                    struct midpar_FuncDecl *overload)
{
#ifdef MIDPAR_DEBUG_LOG_CALLS
    printf("found op overload at %d:%d\n", expr->tok->pos.line,
           expr->tok->pos.column);
    printf("op overload decl at %d:%d\n", MIDPAR_GET_START(overload)->pos.line,
           MIDPAR_GET_START(overload)->pos.column);
#endif

    expr->overloaded = true;
    expr->node = MIDPAR_GET_NODE(overload);
    expr->ret = midpar_copy_type(&overload->ret);

    if (overload->ret.lv_ref)
        expr->valtype = MIDPAR_EXPRVALUE_LVALUE;
    else if (overload->ret.rv_ref)
        expr->valtype = MIDPAR_EXPRVALUE_XVALUE;
    else
        expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
}

static bool has_no_untypecheckable_args(struct midpar_Expr *expr)
{
    for (mid_isize i = 0; i < expr->info.args.len; ++i) {
        if (!midsema_type_is_typecheckable(&expr->info.args.arr[i].ret))
            return false;
    }

    return true;
}

static void typecheck_init_list_expr(struct midpar_Expr *expr,
                                     struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    for (mid_isize i = 0; i < expr->info.args.len; ++i) {
        struct midpar_Expr *arg = &expr->info.args.arr[i];
        // each arg acts like its own expr tree
        typecheck_expr(arg, scope, diags, true);
    }
}

// root - is expr the root of the expression tree
static void typecheck_expr(struct midpar_Expr *expr,
                           struct midsema_Scope *scope,
                           struct mid_DiagVec *diags, bool root)
{
    if (expr->typechecked)
        return;

    if (midsema_is_numlit(expr->type)) {
        typecheck_lit_expr(expr);
    } else if (expr->type == MIDPAR_EXPRTYPE_IDENTIFIER) {
        typecheck_ident_expr(expr, scope, diags);
    } else if (expr->type == MIDPAR_EXPRTYPE_THIS) {
        typecheck_this_expr(expr, scope, diags);
    } else if (expr->type == MIDPAR_EXPRTYPE_INIT_LIST) {
        typecheck_init_list_expr(expr, scope, diags);
    } else {
        // some operators are weird
        bool typecheck_args = !midsema_is_scope_res(expr->type) &&
                              !midsema_is_memb_sel(expr->type);
        if (typecheck_args) {
            for (mid_isize i = 0; i < expr->info.args.len; ++i)
                typecheck_expr(&expr->info.args.arr[i], scope, diags, false);

            if (!has_no_untypecheckable_args(expr)) {
                mark_expr_unknown_ret(expr);
                expr->typechecked = true;
                return;
            }
        }

        bool ambiguous;
        struct midpar_FuncDecl *overload =
            midsema_find_op_overload(expr->type, expr->info.args.arr,
                                     expr->info.args.len, scope, &ambiguous);
        if (ambiguous)
            midgen_dynpush(diags, middiag_ambiguous_special_func_call_err(
                                      "operator overload", expr->tok));

        if (!overload)
            typecheck_op_expr(expr, scope, diags);
        else
            typecheck_overloaded_op(expr, overload);
    }

    expr->typechecked = true;

    if (root)
        midsema_const_fold_expr(expr, scope, false);
}

void midsema_typecheck_expr(struct midpar_Expr *expr,
                            struct midsema_Scope *scope,
                            struct mid_DiagVec *diags)
{
    typecheck_expr(expr, scope, diags, true);
}

static struct mid_Diag
var_not_initable_err(const struct midpar_VarDeclInst *inst,
                     const char *init_kind)
{
    const char *name = inst->name ? inst->name : "(anonymous)";

    return (struct mid_Diag){
        .pos = MIDPAR_GET_START(inst)->pos,
        .line = MIDPAR_GET_START(inst)->line,
        .msg = midcmd_fmt_to_str("%svariable '%s' is not %s initializable",
                                 midsema_type_is_ref(&inst->type) ? ""
                                 : midsema_var_is_constexpr(inst) ? "constexpr "
                                 : midsema_var_is_const(inst)     ? "const "
                                                                  : "",
                                 name, init_kind),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct midpar_FuncDecl *get_default_ctor(const struct midpar_Type *type)
{
    if (!midsema_type_is_class(type))
        return nullptr;

    const struct midpar_Class *class_ =
        &midsema_deref_identptr(&type->named)->def->class_;
    if (!class_)
        return nullptr;

    return midsema_class_default_ctor(class_);
}

// returns true if the var uses default initialization
static bool check_default_init(struct midpar_VarDeclInst *inst,
                               const struct midsema_Scope *scope,
                               struct mid_DiagVec *diags)
{
    if (inst->uses_init_list)
        return false;
    if (inst->init.expr)
        return false;

    bool is_ctorible;
    if (midsema_var_is_class_field(inst) || midsema_var_is_func_param(inst))
        is_ctorible = true;
    else if (midsema_var_is_constexpr(inst))
        is_ctorible =
            midsema_type_is_constexpr_default_constructible(&inst->type, scope);
    else if (midsema_var_is_const(inst))
        is_ctorible =
            midsema_type_is_const_default_constructible(&inst->type, scope);
    else
        is_ctorible = midsema_type_is_default_constructible(&inst->type, scope);

    if (!is_ctorible) {
        midgen_dynpush(diags, var_not_initable_err(inst, "default"));
        return true;
    }

    inst->init_kind = MIDSEMA_INIT_DEFAULT_INIT;
    inst->ctor = get_default_ctor(&inst->type);
    printf("default init\n");
    return true;
}

// can a variable of the type T be initialized by a temporary prvalue
// instance of cvref unqualified T.
// tok                  - the token the temporary was created at.
// out_ctor             - optional, the copy or move ctor that needed to be
//                        used if one was needed.
static bool can_init_from_tmp(const struct midpar_Type *type,
                              const struct midlex_Token *tok,
                              struct midpar_FuncDecl **out_ctor,
                              const struct midsema_Scope *scope,
                              struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    if (!midsema_type_is_class(type))
        return true;
    if (type->rv_ref)
        return true;
    if (type->lv_ref)
        return type->dquals.arr[0].is_const;

    const struct midpar_Class *class_ =
        &midsema_deref_identptr(&type->named)->def->class_;
    if (!class_)
        return false;

    struct midpar_Expr tmp = {.tok = tok,
                              .ret = midsema_cvref_unqualify_type(type),
                              .valtype = MIDPAR_EXPRVALUE_PRVALUE};
    bool success =
        midsema_class_can_copy_init(class_, &tmp, out_ctor, scope, diags);
    midpar_type_deinit(&tmp.ret);
    return success;
}

static struct mid_Diag
excess_elements_in_aggr_init(mid_isize init_list_len, mid_isize n_expected,
                             const struct midpar_Type *type,
                             const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(type, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "aggregate initializer for type '%s' expects %" MID_PRIdsz
            " elements, got %" MID_PRIdsz,
            type_str, n_expected, init_list_len),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(type_str);
    return ret;
}

static struct mid_Diag
non_narrowing_conv_failed_err(const struct midpar_Type *dest,
                              const struct midpar_Type *src,
                              const struct midlex_Token *tok, bool is_implicit)
{
    char *dest_str = midsema_type_to_str(dest, nullptr);
    char *src_str = midsema_type_to_str(src, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("can not do a non-narrowing%s type "
                                 "conversion from '%s' to '%s'",
                                 is_implicit ? " implicit" : "", src_str,
                                 dest_str),
        .err = MIDDIAG_ERR_BAD_TYPE,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(src_str);
    free(dest_str);
    return ret;
}

static struct mid_Diag
can_not_default_init_remaining_fields_err(const struct midpar_Type *type,
                                          const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(type, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "can't default initialize the remaining fields of '%s'", type_str),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(type_str);
    return ret;
}

static struct mid_Diag
missing_init_list_for_sub_object_err(const struct midpar_Type *sub_obj,
                                     const struct midlex_Token *tok)
{
    char *sub_obj_str = midsema_type_to_str(sub_obj, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "expected an initializer list around sub object of type '%s'",
            sub_obj_str),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(sub_obj_str);
    return ret;
}

static struct mid_Diag unexpected_init_list_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("unexpected initializer list"),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static bool typecheck_aggregate_init(const struct midpar_Type *type,
                                     struct midpar_Expr *exprs,
                                     mid_isize n_exprs,
                                     const struct midlex_Token *start,
                                     const struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags);

// returns true on success, false on failure
// init                     - the field of the init list corresponding to the
//                            sub obj
static bool handle_init_list_sub_obj(const struct midpar_Type *sub_obj,
                                     struct midpar_Expr *init,
                                     const struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    assert(midsema_type_is_aggregate(sub_obj));

    if (init->type != MIDPAR_EXPRTYPE_INIT_LIST) {
        midgen_dynpush(
            diags, missing_init_list_for_sub_object_err(sub_obj, init->tok));
        return false;
    }

    if (!typecheck_aggregate_init(sub_obj, init->info.args.arr,
                                  init->info.args.len, init->tok, scope, diags))
        return false;

    init->type = MIDPAR_EXPRTYPE_AGGR_INIT;
    init->ret = midsema_cv_unqualify_type(sub_obj);
    return true;
}

static bool typecheck_arr_aggr_init(const struct midpar_Type *type,
                                    struct midpar_Expr *exprs,
                                    mid_isize n_exprs,
                                    const struct midlex_Token *start,
                                    const struct midsema_Scope *scope,
                                    struct mid_DiagVec *diags)
{
    if (type->array->len_expr && (size_t)n_exprs > type->array->len) {
        midgen_dynpush(diags, excess_elements_in_aggr_init(
                                  n_exprs, type->array->len, type, start));
        return false;
    } else if (type->array->len_expr && (size_t)n_exprs < type->array->len) {
        if (!midsema_type_is_default_constructible(&type->array->elem, scope)) {
            midgen_dynpush(
                diags, can_not_default_init_remaining_fields_err(type, start));
            return false;
        }
    }

    const struct midpar_Type *elem = &type->array->elem;
    bool elem_is_aggr = midsema_type_is_aggregate(elem);

    for (mid_isize i = 0; i < n_exprs; ++i) {
        if (elem_is_aggr) {
            if (!handle_init_list_sub_obj(elem, &exprs[i], scope, diags))
                return false;
            continue;
        } else if (exprs[i].type == MIDPAR_EXPRTYPE_INIT_LIST) {
            midgen_dynpush(diags, unexpected_init_list_err(exprs[i].tok));
            return false;
        }

        struct midpar_FuncDecl *conv;
        enum midsema_TypeConvRank rank =
            midsema_get_non_narrowing_implicit_conv_rank(
                elem, &exprs[i], true, true, &conv, scope, diags);

        if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
            midgen_dynpush(diags, non_narrowing_conv_failed_err(
                                      elem, &exprs[i].ret, exprs[i].tok, true));
            return false;
        } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
            midsema_add_implicit_cast(elem, &exprs[i], conv, rank, scope);
        }
    }

    return true;
}

static bool typecheck_class_aggr_init(const struct midpar_Type *type,
                                      struct midpar_Expr *exprs,
                                      mid_isize n_exprs,
                                      const struct midlex_Token *start,
                                      const struct midsema_Scope *scope,
                                      struct mid_DiagVec *diags)
{
    const struct midpar_Class *class_ =
        &midsema_deref_identptr(&type->named)->def->class_;

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(class_);

    mid_isize max_exprs =
        class_->type == MIDPAR_CLASSTYPE_UNION ? 1 : dfields.len;

    if (n_exprs > max_exprs) {
        midgen_dynpush(diags, excess_elements_in_aggr_init(n_exprs, max_exprs,
                                                           type, start));
        goto failure;
    }

    for (mid_isize i = 0; i < n_exprs; ++i) {
        const struct midpar_Type *field = &dfields.arr[i]->type;

        if (midsema_type_is_aggregate(field)) {
            if (!handle_init_list_sub_obj(field, &exprs[i], scope, diags))
                goto failure;
            continue;
        } else if (exprs[i].type == MIDPAR_EXPRTYPE_INIT_LIST) {
            midgen_dynpush(diags, unexpected_init_list_err(exprs[i].tok));
            goto failure;
        }

        struct midpar_FuncDecl *conv;
        enum midsema_TypeConvRank rank =
            midsema_get_non_narrowing_implicit_conv_rank(
                field, &exprs[i], true, true, &conv, scope, diags);

        if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
            midgen_dynpush(diags, non_narrowing_conv_failed_err(
                                      &dfields.arr[i]->type, &exprs[i].ret,
                                      exprs[i].tok, true));
            goto failure;
        } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
            midsema_add_implicit_cast(field, &exprs[i], conv, rank, scope);
        }
    }

    midgen_dyndeinit(&dfields);
    return true;

failure:
    midgen_dyndeinit(&dfields);
    return false;
}

// returns true on success, false if there were any errors
static bool typecheck_aggregate_init(const struct midpar_Type *type,
                                     struct midpar_Expr *exprs,
                                     mid_isize n_exprs,
                                     const struct midlex_Token *start,
                                     const struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    if (midsema_type_is_array(type))
        return typecheck_arr_aggr_init(type, exprs, n_exprs, start, scope,
                                       diags);
    else
        return typecheck_class_aggr_init(type, exprs, n_exprs, start, scope,
                                         diags);
}

static bool check_aggregate_init(struct midpar_VarDeclInst *inst,
                                 const struct midsema_Scope *scope,
                                 struct mid_DiagVec *diags)
{
    if (!inst->uses_init_list || !inst->init_list.braced)
        return false;
    if (!midsema_type_is_aggregate(&inst->type))
        return false;

    struct midpar_Expr *args = inst->init_list.args.arr;
    mid_isize n_args = inst->init_list.args.len;

    if (!typecheck_aggregate_init(&inst->type, args, n_args,
                                  MIDPAR_GET_START(inst), scope, diags))
        return true;

    inst->init_kind = MIDSEMA_INIT_AGGREGATE_INIT;
    printf("aggregate init\n");
    return true;
}

static bool check_copy_aggregate_init(struct midpar_VarDeclInst *inst,
                                      const struct midsema_Scope *scope,
                                      struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type != MIDPAR_EXPRTYPE_INIT_LIST)
        return false;
    if (!midsema_type_is_aggregate(&inst->type))
        return false;

    struct midpar_Expr *args = inst->init.expr->info.args.arr;
    mid_isize n_args = inst->init.expr->info.args.len;

    if (!typecheck_aggregate_init(&inst->type, args, n_args,
                                  MIDPAR_GET_START(inst), scope, diags))
        return true;

    if (!can_init_from_tmp(&inst->type, MIDPAR_GET_START(inst), &inst->ctor,
                           scope, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        return true;
    }

    inst->init_kind = MIDSEMA_INIT_COPY_AGGREGATE_INIT;
    printf("copy aggregate init\n");
    return true;
}

static bool check_value_init(struct midpar_VarDeclInst *inst,
                             const struct midsema_Scope *scope,
                             struct mid_DiagVec *diags)
{
    if (!inst->uses_init_list || inst->init_list.args.len != 0)
        return false;

    if (!midsema_type_is_value_constructible(&inst->type, scope))
        midgen_dynpush(diags, var_not_initable_err(inst, "value"));
    else
        inst->init_kind = MIDSEMA_INIT_VALUE_INIT;

    printf("value init\n");
    return true;
}

static bool check_copy_value_init(struct midpar_VarDeclInst *inst,
                                  const struct midsema_Scope *scope,
                                  struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type != MIDPAR_EXPRTYPE_INIT_LIST)
        return false;
    if (inst->init.expr->info.args.len != 0)
        return false;

    if (!midsema_type_is_value_constructible(&inst->type, scope)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "value"));
        return true;
    } else if (!can_init_from_tmp(&inst->type, inst->init.expr->tok,
                                  &inst->ctor, scope, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        return true;
    }

    inst->init_kind = MIDSEMA_INIT_COPY_VALUE_INIT;
    printf("copy value init\n");
    return true;
}

static bool check_copy_init(struct midpar_VarDeclInst *inst,
                            const struct midsema_Scope *scope,
                            struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type == MIDPAR_EXPRTYPE_INIT_LIST)
        return false;
    if (midsema_type_is_ref(&inst->type))
        return false;

    struct midpar_Expr *other = inst->init.expr;

    if (!midsema_apply_copy_init(&inst->type, other, &inst->ctor, scope,
                                 diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        return true;
    }

    inst->init_kind = MIDSEMA_INIT_COPY_INIT;
    printf("copy init\n");
    return true;
}

static bool check_ref_copy_init(struct midpar_VarDeclInst *inst,
                                const struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type == MIDPAR_EXPRTYPE_INIT_LIST)
        return false;
    if (!midsema_type_is_ref(&inst->type))
        return false;

    struct midpar_Expr *other = inst->init.expr;

    struct midpar_FuncDecl *conv;
    enum midsema_TypeConvRank rank = midsema_get_implicit_ref_bind_rank(
        &inst->type, other, inst->type.lv_ref, true, &conv, scope, diags);

    if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        return true;
    } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
        midsema_add_implicit_cast(&inst->type, other, conv, rank, scope);
    }

    inst->init_kind = MIDSEMA_INIT_REF_COPY_INIT;
    printf("ref copy init\n");
    return true;
}

static struct mid_Diag
excess_elements_in_scalar_init_err(const struct midpar_Type *scalar,
                                   const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(scalar, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "excess elements in the scalar initializer of '%s'", type_str),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(type_str);
    return ret;
}

// automatically adds implicit casts to the arguments as necessary.
// returns whether or not the direct initialization succeeded
// is_list                  - are we looking for a direct list or just a direct
//                            init?
// tok                      - token to refer to for diagnostics.
static bool generic_direct_init_class(
    const struct midpar_Type *type, struct midpar_Expr *args, mid_isize n_args,
    struct midpar_FuncDecl **out_ctor, bool is_list,
    const struct midlex_Token *tok, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    const struct midpar_Class *class_ =
        &midsema_deref_identptr(&type->named)->def->class_;

    struct midpar_FuncDecl *ctor;
    auto direct_init = is_list ? midsema_class_can_direct_list_init
                               : midsema_class_can_direct_init;
    if (!class_ ||
        !direct_init(class_, args, n_args, tok, &ctor, scope, diags)) {
        midgen_dynpush(diags, no_matching_ctor_err(type, tok));
        return false;
    }

    if (ctor)
        add_call_implicit_casts(ctor, args, n_args, scope, diags);

    if (out_ctor)
        *out_ctor = ctor;
    return true;
}

// automatically adds implicit casts to the arguments as necessary.
// returns whether or not the direct initialization succeeded
// is_list                  - are we looking for a direct list or just a direct
//                            init?
// tok                      - token to refer to for diagnostics.
static bool generic_direct_init(const struct midpar_Type *type,
                                struct midpar_Expr *args, mid_isize n_args,
                                struct midpar_FuncDecl **out_ctor, bool is_list,
                                const struct midlex_Token *tok,
                                const struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    if (midsema_type_is_class(type)) {
        if (!generic_direct_init_class(type, args, n_args, out_ctor, is_list,
                                       tok, scope, diags)) {
            midgen_dynpush(diags, no_matching_ctor_err(type, tok));
            return false;
        }
    } else if (midsema_type_is_array(type)) {
        midgen_dynpush(diags, no_matching_ctor_err(type, tok));
        return false;
    } else if (n_args == 1) {
        struct midpar_Expr *src = &args[0];

        // direct initializations allow explicit conversions
        auto get_conv_rank = is_list
                                 ? midsema_get_non_narrowing_explicit_conv_rank
                                 : midsema_get_explicit_conv_rank;

        struct midpar_FuncDecl *conv;
        enum midsema_TypeConvRank rank =
            get_conv_rank(type, src, true, true, &conv, scope, diags);
        if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
            midgen_dynpush(diags, no_matching_ctor_err(type, tok));
            return false;
        } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
            midsema_add_implicit_cast(type, src, conv, rank, scope);
        }
    } else {
        midgen_dynpush(diags, excess_elements_in_scalar_init_err(type, tok));
        return false;
    }

    return true;
}

static bool check_direct_init(struct midpar_VarDeclInst *inst,
                              const struct midsema_Scope *scope,
                              struct mid_DiagVec *diags)
{
    if (!inst->uses_init_list || inst->init_list.args.len == 0)
        return false;
    if (midsema_type_is_ref(&inst->type))
        return false;

    bool is_list = inst->init_list.braced;

    struct midpar_Expr *args = inst->init_list.args.arr;
    mid_isize n_args = inst->init_list.args.len;

    if (!generic_direct_init(&inst->type, args, n_args, &inst->ctor, is_list,
                             MIDPAR_GET_START(inst), scope, diags))
        return true;

    inst->init_kind =
        is_list ? MIDSEMA_INIT_DIRECT_LIST_INIT : MIDSEMA_INIT_DIRECT_INIT;
    if (is_list)
        printf("direct list init\n");
    else
        printf("direct init\n");
    return true;
}

// automatically adds implicit casts to the arguments as necessary.
// returns whether or not the direct initialization succeeded
// is_list                  - are we looking for a direct list or just a direct
//                            init?
// tok                      - token to refer to for diagnostics.
static bool generic_ref_direct_init(const struct midpar_Type *type,
                                    struct midpar_Expr *args, mid_isize n_args,
                                    struct midpar_FuncDecl **out_ctor,
                                    bool is_list,
                                    const struct midlex_Token *tok,
                                    const struct midsema_Scope *scope,
                                    struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    if (n_args == 1) {
        auto get_rank = is_list ? midsema_get_non_narrowing_explicit_conv_rank
                                : midsema_get_explicit_conv_rank;

        struct midpar_FuncDecl *conv;
        enum midsema_TypeConvRank rank =
            get_rank(type, &args[0], type->lv_ref, true, &conv, scope, diags);

        if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
            midgen_dynpush(diags, no_matching_ctor_err(type, tok));
            return false;
        } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
            midsema_add_implicit_cast(type, &args[0], conv, rank, scope);
        }
    } else {
        if (!generic_direct_init(type, args, n_args, out_ctor, is_list, tok,
                                 scope, diags))
            return false;

        if (!can_init_from_tmp(type, tok, nullptr, scope, diags)) {
            midgen_dynpush(diags, no_matching_ctor_err(type, tok));
            return false;
        }
    }

    return true;
}

static bool check_ref_direct_init(struct midpar_VarDeclInst *inst,
                                  const struct midsema_Scope *scope,
                                  struct mid_DiagVec *diags)
{
    if (!inst->uses_init_list || inst->init_list.args.len == 0)
        return false;
    if (!midsema_type_is_ref(&inst->type))
        return false;

    bool is_list = inst->init_list.braced;

    struct midpar_Expr *args = inst->init_list.args.arr;
    mid_isize n_args = inst->init_list.args.len;

    if (!generic_ref_direct_init(&inst->type, args, n_args, &inst->ctor,
                                 is_list, MIDPAR_GET_START(inst), scope, diags))
        return true;

    inst->init_kind = is_list ? MIDSEMA_INIT_REF_DIRECT_LIST_INIT
                              : MIDSEMA_INIT_REF_DIRECT_INIT;
    if (is_list)
        printf("ref direct list init\n");
    else
        printf("ref direct init\n");
    return true;
}

static void
remove_copy_direct_list_init_list(struct midpar_Expr *init_list,
                                  struct midpar_FuncDecl *direct_ctor,
                                  const struct midsema_Scope *scope)
{
    assert(init_list->type == MIDPAR_EXPRTYPE_INIT_LIST);

    if (direct_ctor) {
        midsema_add_implicit_ctor_call(direct_ctor, init_list, scope);
    } else {
        assert(init_list->info.args.len == 1);
        struct midpar_Expr tmp = init_list->info.args.arr[0];
        midpar_expr_deinit_shallow(init_list);
        *init_list = tmp;
    }
}

static bool check_copy_direct_list_init(struct midpar_VarDeclInst *inst,
                                        const struct midsema_Scope *scope,
                                        struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type != MIDPAR_EXPRTYPE_INIT_LIST ||
        inst->init.expr->info.args.len == 0)
        return false;
    if (midsema_type_is_ref(&inst->type))
        return false;

    struct midpar_Expr *args = inst->init.expr->info.args.arr;
    mid_isize n_args = inst->init.expr->info.args.len;

    struct midpar_FuncDecl *direct_ctor;
    if (!generic_direct_init(&inst->type, args, n_args, &direct_ctor, true,
                             MIDPAR_GET_START(inst), scope, diags))
        return true;

    // we gotta remove the initializer list to make navigating expr trees
    // simpler later on
    remove_copy_direct_list_init_list(inst->init.expr, direct_ctor, scope);

    if (!can_init_from_tmp(&inst->type, inst->init.expr->tok, &inst->ctor,
                           scope, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        return true;
    }

    inst->init_kind = MIDSEMA_INIT_COPY_DIRECT_LIST_INIT;
    printf("copy direct list init\n");
    return true;
}

static bool check_ref_copy_direct_list_init(struct midpar_VarDeclInst *inst,
                                            const struct midsema_Scope *scope,
                                            struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type != MIDPAR_EXPRTYPE_INIT_LIST ||
        inst->init.expr->info.args.len == 0)
        return false;
    if (!midsema_type_is_ref(&inst->type))
        return false;

    struct midpar_Expr *args = inst->init.expr->info.args.arr;
    mid_isize n_args = inst->init.expr->info.args.len;

    struct midpar_FuncDecl *direct_ctor;
    if (!generic_direct_init(&inst->type, args, n_args, &direct_ctor, true,
                             MIDPAR_GET_START(inst), scope, diags))
        return true;

    // we gotta remove the initializer list to make navigating expr trees
    // simpler later on
    remove_copy_direct_list_init_list(inst->init.expr, direct_ctor, scope);

    if (!can_init_from_tmp(&inst->type, inst->init.expr->tok, &inst->ctor,
                           scope, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        return true;
    }

    inst->init_kind = MIDSEMA_INIT_REF_COPY_DIRECT_LIST_INIT;
    printf("ref copy direct list init\n");
    return true;
}

static void set_vdecl_init_kind(struct midpar_VarDeclInst *inst,
                                const struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    if (check_default_init(inst, scope, diags))
        return;
    if (check_aggregate_init(inst, scope, diags))
        return;
    if (check_copy_aggregate_init(inst, scope, diags))
        return;
    if (check_value_init(inst, scope, diags))
        return;
    if (check_copy_value_init(inst, scope, diags))
        return;
    if (check_copy_init(inst, scope, diags))
        return;
    if (check_ref_copy_init(inst, scope, diags))
        return;
    if (check_direct_init(inst, scope, diags))
        return;
    if (check_ref_direct_init(inst, scope, diags))
        return;
    if (check_copy_direct_list_init(inst, scope, diags))
        return;
    if (check_ref_copy_direct_list_init(inst, scope, diags))
        return;

    midgen_dynpush(diags,
                   ((struct mid_Diag){
                       .pos = MIDPAR_GET_START(inst)->pos,
                       .line = MIDPAR_GET_START(inst)->line,
                       .msg = midcmd_fmt_to_str("invalid initialization"),
                       .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
                       .type = MIDDIAG_TYPE_ERROR,
                   }));
}

static struct mid_Diag
constexpr_var_init_not_constexpr_err(const char *name,
                                     const struct midlex_Token *tok)
{
    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "constexpr variable '%s' must have a constexpr initializer", name),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };

    return ret;
}

static struct mid_Diag
constexpr_var_not_literal_type_err(const char *name,
                                   const struct midpar_Type *type,
                                   const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(type, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("constexpr variable '%s' is of type '%s' "
                                 "which is not a literal type",
                                 name, type_str),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(type_str);
    return ret;
}

static void typecheck_constexpr_var(struct midpar_VarDeclInst *inst,
                                    struct mid_DiagVec *diags)
{
    if (!midsema_type_is_literal(&inst->type))
        midgen_dynpush(
            diags, constexpr_var_not_literal_type_err(inst->name, &inst->type,
                                                      MIDPAR_GET_START(inst)));

    // constexpr rvalue references can only be bound to temporaries
    // with static storage, which requires the variable to be static
    // itself.
    // FIXME: check whether the initializer is an rvalue instead of checking
    //        whether the type is an rvalue ref. also just fix all the bugs
    //        with constexpr references in general.
    if (inst->type.rv_ref &&
        inst->flags.storage != MIDSEMA_STORAGE_DURATION_STATIC)
        midgen_dynpush(diags, constexpr_var_init_not_constexpr_err(
                                  inst->name, MIDPAR_GET_START(inst)));

    struct midlit_Value val;
    if (!midsema_var_initialize(inst, &val)) {
        midgen_dynpush(diags, constexpr_var_init_not_constexpr_err(
                                  inst->name, MIDPAR_GET_START(inst)));
    } else {
        inst->constexpr_val = mid_malloc(sizeof(*inst->constexpr_val));
        *inst->constexpr_val = val;
    }
}

static bool valid_param_init_kind(enum midsema_InitKind kind)
{
    return kind == MIDSEMA_INIT_DEFAULT_INIT ||
           kind == MIDSEMA_INIT_COPY_INIT ||
           kind == MIDSEMA_INIT_REF_COPY_INIT ||
           kind == MIDSEMA_INIT_COPY_DIRECT_LIST_INIT ||
           kind == MIDSEMA_INIT_REF_COPY_DIRECT_LIST_INIT ||
           kind == MIDSEMA_INIT_COPY_AGGREGATE_INIT;
}

static struct mid_Diag
invalid_param_init_kind_err(enum midsema_InitKind kind,
                            const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("can not %s initialize a function parameter",
                                 midsema_init_kind_to_pretty_str(kind)),
        .err = MIDDIAG_ERR_NO_MATCHING_CTOR,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static void set_vdecl_storage(struct midpar_VarDeclInst *inst)
{
    if (midsema_var_is_in_nmspace_scope(inst)) {
        inst->flags.storage = MIDSEMA_STORAGE_DURATION_STATIC;
    } else {
        if (inst->type.squals.is_static || inst->type.squals.is_extern)
            inst->flags.storage = MIDSEMA_STORAGE_DURATION_STATIC;
        else
            inst->flags.storage = MIDSEMA_STORAGE_DURATION_AUTO;
    }
}

static void set_vdecl_flags(struct midpar_VarDeclInst *inst)
{
    set_vdecl_storage(inst);
}

static bool var_is_constexpr(const struct midpar_VarDeclInst *inst)
{
    if (inst->type.squals.is_constexpr)
        return true;

    // only const non-volatile integral or enum types are eligible for implicit
    // constexpr.
    if (midsema_n_indir(&inst->type) != 0)
        return false;
    else if (midsema_type_is_ref(&inst->type))
        return false;
    else if (!inst->type.dquals.arr[0].is_const)
        return false;
    else if (inst->type.dquals.arr[0].is_volatile)
        return false;
    else if (!midsema_type_is_integral(&inst->type) &&
             inst->type.spec != MIDPAR_TYPESPEC_ENUM)
        return false;

    assert(!inst->ctor);

    const struct midsema_Scope *scope = inst->ident.parent;
    if (inst->init_kind == MIDSEMA_INIT_DEFAULT_INIT) {
        return midsema_type_is_constexpr_default_constructible(&inst->type,
                                                               scope);
    } else if (inst->init_kind == MIDSEMA_INIT_VALUE_INIT) {
        return midsema_type_is_constexpr_value_constructible(&inst->type,
                                                             scope);
    } else if (inst->uses_init_list) {
        if (inst->init_list.args.len != 1)
            return false;
        return inst->init_list.args.arr[0].constant;
    } else {
        assert(inst->init.expr);
        return inst->init.expr->constant;
    }
}

static bool var_is_const(const struct midpar_VarDeclInst *self)
{
    return self->type.dquals.arr[0].is_const || self->type.squals.is_constexpr;
}

// changes the qualifiers on the var's type, like making it const if the var
// is constexpr and such
static void correct_vdecl_type(struct midpar_VarDeclInst *inst)
{
    inst->type.squals.is_constexpr = var_is_constexpr(inst);
    inst->type.dquals.arr[0].is_const = var_is_const(inst);
}

void midsema_typecheck_var_decl_inst(struct midpar_VarDeclInst *inst,
                                     struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    inst->typechecked = true;

    if (inst->init.expr)
        midsema_typecheck_expr(inst->init.expr, scope, diags);

    set_vdecl_init_kind(inst, scope, diags);

    if (midsema_var_is_func_param(inst) &&
        !valid_param_init_kind(inst->init_kind) &&
        inst->init_kind != MIDSEMA_INIT_ERROR) {
        midgen_dynpush(diags, invalid_param_init_kind_err(
                                  inst->init_kind, MIDPAR_GET_START(inst)));
    }

    set_vdecl_flags(inst);
    correct_vdecl_type(inst);

    if (midsema_var_is_constexpr(inst)) {
        typecheck_constexpr_var(inst, diags);
    } else if (inst->type.squals.is_static) {
        // static variables can still be referenced by constexpr pointers and
        // references, so they need to hold empty runtime values
        inst->constexpr_val = mid_malloc(sizeof(*inst->constexpr_val));
        *inst->constexpr_val = midlit_create_rtval(&inst->type);
        inst->constexpr_val->raw_ident = inst->ident;
    }
}

static struct mid_Diag
ctor_memb_init_not_in_ctor_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("constructor member initializer lists can "
                                 "only appear in constructors"),
        .err = MIDDIAG_ERR_BAD_CTOR_MEMB_INIT_LIST,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct mid_Diag
ctor_field_isnt_nonstatic_dmemb_err(const char *name,
                                    const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("field '%s' is not a non-static data member",
                                 name),
        .err = MIDDIAG_ERR_BAD_CTOR_MEMB_INIT_LIST,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static void typecheck_ctor_memb_init(struct midpar_CtorMemberInit *init,
                                     const struct midpar_Class *class,
                                     const struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    if (!midsema_class_field_is_nonstatic_data_memb(class, init->name)) {
        midgen_dynpush(diags, ctor_field_isnt_nonstatic_dmemb_err(
                                  init->name, MIDPAR_GET_START(init)));
        return;
    }

    init->field = &midsema_class_find_field(class, init->name)->var_inst;

    const struct midsema_Scope *class_scope =
        midsema_deref_identptr(&class->ident)->class_info.def_scope;

    init->init_kind =
        init->n_args == 0 ? MIDSEMA_INIT_VALUE_INIT
        : midsema_type_is_ref(&init->field->type)
            ? (init->uses_curlies ? MIDSEMA_INIT_REF_DIRECT_LIST_INIT
                                  : MIDSEMA_INIT_REF_DIRECT_INIT)
        : init->uses_curlies ? MIDSEMA_INIT_DIRECT_LIST_INIT
                             : MIDSEMA_INIT_DIRECT_INIT;

    if (init->n_args == 0) {
        if (!midsema_type_is_value_constructible(&init->field->type, scope))
            midgen_dynpush(diags, no_matching_ctor_err(&init->field->type,
                                                       MIDPAR_GET_START(init)));
    } else if (!typecheck_ctor_call(&init->field->type, init->args,
                                    init->n_args, MIDPAR_GET_START(init),
                                    &init->ctor, class_scope, diags)) {
        midgen_dynpush(diags, no_matching_ctor_err(&init->field->type,
                                                   MIDPAR_GET_START(init)));
    }
}

static void typecheck_ctor_memb_init_list(const struct midpar_FuncDecl *func,
                                          struct mid_DiagVec *diags)
{
    if (!midsema_func_is_ctor(func)) {
        midgen_dynpush(diags, ctor_memb_init_not_in_ctor_err(
                                  MIDPAR_GET_START(func->memb_inits.arr[0])));
        return;
    }

    const struct midpar_ASTNode *class = MIDPAR_GET_PARENT(func);
    assert(class->type == MIDPAR_ASTNODETYPE_CLASS);

    const struct midsema_Scope *scope =
        midpar_func_ident(func)->func_info.def_scope;
    assert(scope);

    for (mid_isize i = 0; i < func->memb_inits.len; ++i) {
        typecheck_ctor_memb_init(func->memb_inits.arr[i], &class->class_, scope,
                                 diags);
    }
}

static struct mid_Diag constexpr_unsuitable_err(const char *name,
                                                const char *reason,
                                                const struct midlex_Token *tok)
{
    const char *fmt = reason
                          ? "function '%s' is not constexpr suitable because %s"
                          : "function '%s' is not constexpr suitable";

    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(fmt, name, reason),
        .err = MIDDIAG_ERR_BAD_CONSTEXPR,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

// check_body       - if false, only the declaration is checked for constexpr
//                    suitability, otherwise only the body is checked
static void verify_constexpr_suitability(const struct midpar_FuncDecl *self,
                                         bool check_body,
                                         struct mid_DiagVec *diags)
{
    auto suitability = check_body
                           ? midsema_func_body_constexpr_suitability(self)
                           : midsema_func_decl_constexpr_suitability(self);

    switch (suitability) {
    case MIDSEMA_FUNC_CONSTEXPR_SUITABLE:
        break;

    case MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_RET:
        midgen_dynpush(diags, constexpr_unsuitable_err(
                                  self->name, "its return type is non-literal",
                                  MIDPAR_GET_START(self)));
        break;

    case MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_PARAM:
        midgen_dynpush(diags,
                       constexpr_unsuitable_err(
                           self->name, "it has a non-literal parameter type",
                           MIDPAR_GET_START(self)));
        break;

    case MIDSEMA_FUNC_CONSTEXPR_VIRTUAL:
        midgen_dynpush(diags,
                       constexpr_unsuitable_err(self->name, "it's virtual",
                                                MIDPAR_GET_START(self)));
        break;

    case MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_CTOR:
        midgen_dynpush(diags, constexpr_unsuitable_err(
                                  self->name,
                                  "it's a constructor of a non-literal class",
                                  MIDPAR_GET_START(self)));
        break;

    case MIDSEMA_FUNC_CONSTEXPR_RET_IN_CTOR:
        midgen_dynpush(diags, constexpr_unsuitable_err(
                                  self->name, "it has a return statement",
                                  MIDPAR_GET_START(self)));
        break;

    case MIDSEMA_FUNC_CONSTEXPR_MULTIPLE_RET:
        midgen_dynpush(
            diags, constexpr_unsuitable_err(self->name,
                                            "it has multiple return statements",
                                            MIDPAR_GET_START(self)));
        break;

    case MIDSEMA_FUNC_CONSTEXPR_BAD_BODY:
        midgen_dynpush(diags, constexpr_unsuitable_err(self->name, nullptr,
                                                       MIDPAR_GET_START(self)));
        break;
    }
}

static struct mid_Diag out_of_line_wo_def_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "an out of line declaration of a member must be its definition"),
        .err = MIDDIAG_ERR_MISSING_DEFINITION,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct mid_Diag tor_outside_class_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg =
            midcmd_fmt_to_str("a constructor cant be declared outside a class"),
        .type = MIDDIAG_TYPE_ERROR,
    };
}

void midsema_typecheck_func_decl(struct midpar_FuncDecl *func,
                                 struct mid_DiagVec *diags)
{
    if (func->quals.is_constexpr)
        verify_constexpr_suitability(func, false, diags);

    if (func->has_qualified_name && !func->has_def)
        midgen_dynpush(diags, out_of_line_wo_def_err(MIDPAR_GET_START(func)));

    if (func->is_tor && !midsema_func_is_method(func))
        midgen_dynpush(diags, tor_outside_class_err(MIDPAR_GET_START(func)));
}

static struct mid_Diag func_can_not_use_def_spec(const char *spec,
                                                 const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("can not explicitly %s this function", spec),
        .err = MIDDIAG_ERR_BAD_DEFINITION_SPECIFIER,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct mid_Diag
defaulted_func_is_deleted_warn(const char *func_kind,
                               const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "explicitly defaulted %s is implicitly deleted", func_kind),
        .warn = MIDDIAG_WARN_DEFAULTED_FUNC_IS_DELETED,
        .type = MIDDIAG_TYPE_WARNING,
    };
}

static void typecheck_defaulted_func(struct midpar_FuncDecl *func,
                                     struct mid_DiagVec *diags)
{
    if (!midsema_func_is_special_memb_func(func)) {
        midgen_dynpush(diags,
                       func_can_not_use_def_spec("default", func->def_start));
        return;
    } else if (!midsema_func_is_method(func)) {
        return;
    }

    const struct midpar_Class *parent = midsema_get_method_class(func);
    bool deleted = false;
    if (midsema_func_is_default_ctor(func) &&
        midsema_class_implicit_default_ctor_is_deleted(parent)) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn(
                                  "default constructor", func->def_start));
        deleted = true;
    } else if (midsema_func_is_copy_ctor(func) &&
               midsema_class_implicit_copy_ctor_is_deleted(parent)) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn("copy constructor",
                                                             func->def_start));
        deleted = true;
    } else if (midsema_func_is_move_ctor(func) &&
               midsema_class_implicit_move_ctor_is_deleted(parent)) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn("move constructor",
                                                             func->def_start));
        deleted = true;
    } else if (midsema_func_is_dtor(func) &&
               midsema_class_implicit_dtor_is_deleted(parent)) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn("destructor",
                                                             func->def_start));
        deleted = true;
    }

    if (deleted) {
        func->quals.is_default = false;
        func->quals.is_delete = true;
    }
}

void midsema_typecheck_func_body(struct midpar_FuncDecl *func,
                                 struct mid_DiagVec *diags)
{
    if (func->memb_inits.len > 0)
        typecheck_ctor_memb_init_list(func, diags);

    if (func->quals.is_constexpr)
        verify_constexpr_suitability(func, true, diags);

    if (func->quals.is_default)
        typecheck_defaulted_func(func, diags);
}

static struct mid_Diag
invalid_return_stmt_type_err(const struct midpar_Type *func_type,
                             const struct midpar_Type *ret_type,
                             const struct midlex_Token *tok)
{
    char *func_type_str = midsema_type_to_str(func_type, nullptr);

    struct mid_Diag ret;

    if (ret_type) {
        char *ret_type_str = midsema_type_to_str(ret_type, nullptr);

        ret = (struct mid_Diag){
            .pos = tok->pos,
            .line = tok->line,
            .msg = midcmd_fmt_to_str("returning '%s' in function of type '%s'",
                                     ret_type_str, func_type_str),
            .err = MIDDIAG_ERR_BAD_RETURN_STMT_TYPE,
            .type = MIDDIAG_TYPE_ERROR,
        };

        free(ret_type_str);
    } else {
        ret = (struct mid_Diag){
            .pos = tok->pos,
            .line = tok->line,
            .msg = midcmd_fmt_to_str(
                "expected a return value in function of type '%s'",
                func_type_str),
            .err = MIDDIAG_ERR_BAD_RETURN_STMT_TYPE,
            .type = MIDDIAG_TYPE_ERROR,
        };
    }

    free(func_type_str);

    return ret;
}

static struct mid_Diag return_outside_func_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("return statement outside a function"),
        .err = MIDDIAG_ERR_RETURN_OUTSIDE_FUNC,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

void midsema_typecheck_return(struct midpar_Return *self,
                              const struct midsema_Scope *scope,
                              struct mid_DiagVec *diags)
{
    auto func_scope =
        midsema_closest_scope_of_type_const(scope, MIDSEMA_SCOPETYPE_FUNC);
    if (!func_scope) {
        midgen_dynpush(diags, return_outside_func_err(MIDPAR_GET_START(self)));
        return;
    }

    const struct midpar_Type *func_type = &func_scope->node->func_decl.ret;
    if (!midsema_type_is_typecheckable(func_type))
        return;

    bool is_void = func_type->spec == MIDPAR_TYPESPEC_VOID &&
                   midsema_n_indir(func_type) == 0;

    if (self->expr) {
        if (!midsema_type_is_typecheckable(&self->expr->ret))
            return;
        if (!midsema_can_convert(&self->expr->ret, self->expr->valtype,
                                 func_type))
            midgen_dynpush(
                diags, invalid_return_stmt_type_err(func_type, &self->expr->ret,
                                                    MIDPAR_GET_START(self)));
    } else if (!is_void) {
        midgen_dynpush(diags, invalid_return_stmt_type_err(
                                  func_type, NULL, MIDPAR_GET_START(self)));
    }
}

static bool is_valid_array_to_ptr(const struct midpar_Type *src,
                                  const struct midpar_Type *dest)
{
    if (src->spec != MIDPAR_TYPESPEC_ARRAY)
        return false;

    // an array to ptr conversion becomes a prvalue so it can't be passed to a
    // non-const lvalue reference
    if (dest->lv_ref && !dest->dquals.arr[0].is_const)
        return false;

    mid_isize src_indir = midsema_n_indir(src);
    mid_isize elem_indir = midsema_n_indir(&src->array->elem);
    mid_isize dest_indir = midsema_n_indir(dest);

    if (src_indir != 0 || elem_indir + 1 != dest_indir)
        return false;
    else if (src->array->elem.spec != dest->spec)
        return false;
    else if (!midsema_type_dquals_are_same(
                 src->array->elem.dquals.arr, src->array->elem.dquals.len,
                 &dest->dquals.arr[1], dest->dquals.len - 1))
        return false;

    return true;
}

bool midsema_can_convert(const struct midpar_Type *src,
                         enum midpar_ExprValueType src_valtype,
                         const struct midpar_Type *dest)
{
    // rv references cannot take lvalues and non-const lv rereferences
    // cannot take rvalues
    if ((dest->rv_ref && !midsema_is_rvalue(src_valtype)) ||
        (dest->lv_ref && !dest->dquals.arr[0].is_const &&
         midsema_is_rvalue(src_valtype)))
        return false;

    bool src_ptr = midsema_n_indir(src) > 0;
    bool dest_ptr = midsema_n_indir(dest) > 0;

    if (!src_ptr && !dest_ptr && midsema_type_is_scalar(src) &&
        midsema_type_is_scalar(dest))
        return true;
    else if (midsema_n_indir(src) == midsema_n_indir(dest) &&
             src->spec == dest->spec)
        return true;
    else if (src_ptr && midsema_type_is_void_ptr(dest))
        return true;
    else if (midsema_type_is_nullptr_t(src) && dest_ptr)
        return true;
    else if (is_valid_array_to_ptr(src, dest))
        return true;

    return false;
}

int midsema_conversion_rank(const struct midpar_Type *src,
                            const struct midpar_Type *dest)
{
    bool same_indir = midsema_n_indir(src) == midsema_n_indir(dest);
    bool no_indir = midsema_n_indir(src) == 0 && midsema_n_indir(dest) == 0;

    bool src_int = midsema_typespec_is_integral(src->spec);
    bool dest_int = midsema_typespec_is_integral(dest->spec);
    bool src_flt = midsema_typespec_is_floating(src->spec);
    bool dest_flt = midsema_typespec_is_floating(dest->spec);

    if (same_indir && src->spec == dest->spec)
        return 1;
    else if (no_indir && ((src_int && dest_int) || (src_flt && dest_flt)))
        return 2;
    else
        return 3;
}
