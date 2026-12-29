#include "sema/typecheck.h"
#include "diag.h"
#include "dynstr.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "literal.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/astvec.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/expr_vec.h"
#include "parser/func_decl.h"
#include "parser/return.h"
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
#include "sema/template.h"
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
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags);

static void set_err(struct midpar_Expr *expr)
{
    MIDPAR_GET_ERR(expr) = true;
}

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
        assert(node->tmplt_param.kind != MIDPAR_TMPLTPARAM_TMPLT);
        if (node->tmplt_param.kind == MIDPAR_TMPLTPARAM_NONTYPE) {
            return midpar_copy_type(&node->tmplt_param.non_type.type);
        } else {
            struct midsema_Ident *ident =
                midsema_tmplt_param_ident(&node->tmplt_param);
            return midpar_create_templated_type(midsema_create_identptr(ident));
        }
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

    expr->ret.array = mid_calloc(1, sizeof(*expr->ret.array));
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
    if (ident->decl->err) {
        set_err(expr);
        return;
    }

    assert(!midsema_ident_is_type_name(ident->type));

    // template non-type parameters are prvalues, all other identifiers are
    // lvalues
    expr->valtype = ident->decl->type == MIDPAR_ASTNODETYPE_TMPLT_PARAM
                        ? MIDPAR_EXPRVALUE_PRVALUE
                        : MIDPAR_EXPRVALUE_LVALUE;

    assert(midsema_get_ident_type(ident, &expr->ret));
    expr->ret.lv_ref = false;
    expr->ret.rv_ref = false;
    expr->ret.squals = (struct midpar_TypeStorQual){};
}

static void typecheck_ident_expr(struct midpar_Expr *expr,
                                 struct midsema_Scope *scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    assert(expr->type == MIDPAR_EXPRTYPE_IDENTIFIER);

    const struct midsema_Ident *ident =
        midsema_find_ident(scope, expr->info.ident);
    if (!ident) {
        midgen_dynpush(diags, middiag_ident_undeclared_err(
                                  expr->info.ident, MIDPAR_GET_START(expr)));
        set_err(expr);
        return;
    }
    assert(ident->decl);

    typecheck_expr_via_ident(expr, ident);

    bool is_field = ident->type == MIDSEMA_IDENTTYPE_VAR &&
                    ident->parent->type == MIDSEMA_SCOPETYPE_CLASS;
    if (is_field)
        midsema_add_this_memb_sel(expr, scope, allocs);
}

static struct mid_Diag
this_outside_nonstatic_method_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "can't use 'this' outside of a non-static member function");
}

static struct mid_Diag
implicitly_capture_this_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "can't implicitly capture 'this'");
}

static struct midpar_LambdaCapture *
get_this_capture(const struct midpar_LambdaCapturePVec *captures)
{
    for (mid_isize i = 0; i < captures->len; ++i) {
        if (MIDPAR_GET_ERR(captures->arr[i]))
            continue;

        if (captures->arr[i]->is_this)
            return captures->arr[i];
    }

    return nullptr;
}

// returns the class "this" refers to. if "this" can't be accessed in the scope,
// an appropriate error is logged and the function returns NULL
// tok                      - the token to refer to for diagnostics.
// out_dquals               - optional, the data qualifiers of the class in
//                            the scope.
static struct midpar_Class *get_this_class(
    const struct midsema_Scope *scope, const struct midlex_Token *tok,
    struct midpar_TypeDataQual *out_dquals, struct mid_DiagVec *diags);

static struct midpar_Class *
get_this_class_from_closure(const struct midpar_Class *closure,
                            struct midpar_TypeDataQual *out_dquals)
{
    // dont log an error cuz closures are implicitly generated anyway from a
    // lambda anyway, so the error should already have been logged in the
    // lambda
    if (!closure->closure_this_field)
        return nullptr;

    const struct midpar_Type *this_type = &closure->closure_this_field->type;

    assert(midsema_n_indir(this_type) == 1);
    if (out_dquals)
        *out_dquals = this_type->dquals.arr[1];

    return &midsema_deref_identptr(&this_type->named)->def->class_;
}

static struct midpar_Class *get_this_class_from_func(
    const struct midsema_Scope *func_scope, const struct midlex_Token *tok,
    struct midpar_TypeDataQual *out_dquals, struct mid_DiagVec *diags)
{
    const struct midpar_FuncDecl *func = &func_scope->node->func_decl;
    if (MIDPAR_GET_ERR(func) || !midsema_func_is_method(func) ||
        func->ret.squals.is_static) {
        midgen_dynpush(diags, this_outside_nonstatic_method_err(tok));
        return nullptr;
    }

    assert(midpar_func_parent(func)->type == MIDSEMA_SCOPETYPE_CLASS);
    struct midpar_Class *class_ = &midpar_func_parent(func)->node->class_;

    if (class_->is_closure)
        return get_this_class_from_closure(class_, out_dquals);

    if (out_dquals) {
        out_dquals->is_const = func->quals.is_const;
        out_dquals->is_volatile = func->quals.is_volatile;
    }
    return class_;
}

static struct midpar_Class *
lambda_captured_this_class(struct midpar_ExprLambda *lambda,
                           struct midpar_TypeDataQual *out_dquals)
{
    if (out_dquals)
        *out_dquals = lambda->this_type.dquals.arr[1];
    return &midsema_deref_identptr(&lambda->this_type.named)->def->class_;
}

static struct midpar_Class *get_this_class_from_lambda(
    const struct midsema_Scope *lambda_scope, const struct midlex_Token *tok,
    struct midpar_TypeDataQual *out_dquals, struct mid_DiagVec *diags)
{
    struct midpar_Expr *lambda_expr = &lambda_scope->node->expr;
    assert(lambda_expr->type == MIDPAR_EXPRTYPE_LAMBDA);
    struct midpar_ExprLambda *lambda = &lambda_expr->info.lambda;

    if (lambda->implicitly_cap_this)
        return lambda_captured_this_class(lambda, out_dquals);

    const struct midpar_LambdaCapture *cap =
        get_this_capture(&lambda->captures);
    if (cap) {
        return lambda_captured_this_class(lambda, out_dquals);
    } else if (lambda->cap_default == MIDPAR_LAMBDA_CAPTURE_DEFAULT_NONE) {
        midgen_dynpush(diags, implicitly_capture_this_err(tok));
        return nullptr;
    } else {
        struct midpar_TypeDataQual dquals;
        struct midpar_Class *class =
            get_this_class(lambda_scope->parent, tok, &dquals, diags);
        if (out_dquals)
            *out_dquals = dquals;

        if (class) {
            lambda->implicitly_cap_this = true;
            lambda->this_type = midpar_create_class_type(class);
            midgen_dynpush(&lambda->this_type.dquals, dquals);
        }
        return class;
    }
}

static struct midpar_Class *get_this_class(
    const struct midsema_Scope *scope, const struct midlex_Token *tok,
    struct midpar_TypeDataQual *out_dquals, struct mid_DiagVec *diags)
{
    enum midsema_ScopeType search[] = {MIDSEMA_SCOPETYPE_FUNC,
                                       MIDSEMA_SCOPETYPE_FUNC_PARAMS};
    const struct midsema_Scope *func_scope =
        midsema_closest_scope_of_type_const(scope, search, MID_SARRLEN(search));

    if (!func_scope) {
        midgen_dynpush(diags, this_outside_nonstatic_method_err(tok));
        return nullptr;
    }

    if (func_scope->node->type == MIDPAR_ASTNODETYPE_FUNC_DECL) {
        return get_this_class_from_func(func_scope, tok, out_dquals, diags);
    } else {
        assert(func_scope->node->type == MIDPAR_ASTNODETYPE_EXPR);
        return get_this_class_from_lambda(func_scope, tok, out_dquals, diags);
    }
}

static void typecheck_this_expr(struct midpar_Expr *expr,
                                const struct midsema_Scope *scope,
                                struct mid_DiagVec *diags)
{
    assert(expr->type == MIDPAR_EXPRTYPE_THIS);

    // "this" is a prvalue
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    struct midpar_TypeDataQual dquals;
    const struct midpar_Class *class_ =
        get_this_class(scope, MIDPAR_GET_START(expr), &dquals, diags);
    if (!class_) {
        set_err(expr);
        return;
    }

    expr->ret = midpar_create_class_type(class_);
    midgen_dynpush(&expr->ret.dquals, dquals);

    return;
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
            expr->type == MIDPAR_EXPRTYPE_UNARY_SCOPE_RES ? nullptr
                                                          : expr->info.bin.lhs;
        struct midpar_Expr *child =
            expr->type == MIDPAR_EXPRTYPE_UNARY_SCOPE_RES ? expr->info.child
                                                          : expr->info.bin.rhs;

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

static struct mid_Diag bad_overload_call_err(const char *name,
                                             const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "call to nonexistent overload of '%s'", name);
}

static const struct midpar_TypeDataQual *
method_call_this_quals(struct midpar_Expr *call)
{
    const struct midpar_Expr *lhs = call->info.call.callee;

    assert(midsema_is_memb_sel(lhs->type));
    const struct midpar_TypeDataQualVec *quals = &lhs->info.bin.lhs->ret.dquals;
    return &quals->arr[quals->len - 1];
}

static void add_call_implicit_casts(const struct midpar_FuncDecl *callee,
                                    struct midpar_ExprSpan *args,
                                    const struct midsema_Scope *scope,
                                    struct midpar_Allocators *allocs,
                                    struct mid_DiagVec *diags);

// returns whether or not it succeeded.
// non_narrowing                - if true, only non-narrowing conversions are
//                                allowed.
static bool apply_copy_init(const struct midpar_Type *dest,
                            struct midpar_Expr *src,
                            struct midpar_FuncDecl **out_ctor,
                            const struct midsema_Scope *scope,
                            struct midpar_Allocators *allocs,
                            struct mid_DiagVec *diags, bool non_narrowing)
{
    if (out_ctor)
        *out_ctor = nullptr;

    const struct midpar_Class *dest_class =
        midsema_type_is_class(dest)
            ? &midsema_deref_identptr(&dest->named)->def->class_
            : nullptr;

    struct midpar_ExprSpan args = {.arr = &src, .len = 1};

    if (midsema_type_is_or_derives_from_base(&src->ret, dest)) {
        struct midpar_FuncDecl *ctor;
        if (!dest_class || !midsema_class_can_implicit_direct_init(
                               dest_class, &args, MIDPAR_GET_START(src), &ctor,
                               scope, diags)) {
            return false;
        } else if (out_ctor) {
            *out_ctor = ctor;
        }

        add_call_implicit_casts(ctor, &args, scope, allocs, diags);
    } else if (midsema_type_is_class(dest) ||
               midsema_type_is_class(&src->ret)) {
        auto conv_sequence =
            non_narrowing ? midsema_apply_non_narrowing_implicit_conv_sequence
                          : midsema_apply_implicit_conv_sequence;
        if (!conv_sequence(dest, src, true, true, scope, allocs, diags)) {
            return true;
        }

        if (midsema_type_is_class(dest)) {
            // src now refers to the result of the conversion so we can directly
            // refer to src for the direct init
            struct midpar_FuncDecl *ctor;
            if (!dest_class || !midsema_class_can_direct_init(
                                   dest_class, &args, MIDPAR_GET_START(src),
                                   &ctor, scope, diags)) {
                return false;
            } else if (out_ctor) {
                *out_ctor = ctor;
            }
        }
    } else if (non_narrowing) {
        return midsema_apply_non_narrowing_implicit_conv_sequence(
            dest, src, true, false, scope, allocs, diags);
    } else {
        return midsema_apply_implicit_conv_sequence(dest, src, true, false,
                                                    scope, allocs, diags);
    }

    return true;
}

static void add_call_implicit_casts(const struct midpar_FuncDecl *callee,
                                    struct midpar_ExprSpan *args,
                                    const struct midsema_Scope *scope,
                                    struct midpar_Allocators *allocs,
                                    struct mid_DiagVec *diags)
{
    for (mid_isize i = 0; i < args->len; ++i) {
        // FIXME: add implicit casts for default argument promotions
        if (i >= callee->params.len)
            continue;

        const struct midpar_Type *param =
            &callee->params.arr[i]->insts.arr[0]->type;

        if (midsema_type_is_ref(param)) {
            midsema_apply_implicit_ref_bind(param, args->arr[i], param->lv_ref,
                                            true, scope, allocs, diags);
        } else {
            apply_copy_init(param, args->arr[i], nullptr, scope, allocs, diags,
                            false);
        }
    }
}

static struct mid_Diag no_matching_ctor_err(const struct midpar_Type *type,
                                            const struct midlex_Token *tok)
{
    char *str = midsema_type_to_str(type, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok, "no matching constructor for '%s'", str);

    free(str);
    return ret;
}

static struct mid_Diag
non_narrowing_conv_failed_err(const struct midpar_Type *dest,
                              const struct midpar_Type *src,
                              const struct midlex_Token *tok, bool is_implicit)
{
    char *dest_str = midsema_type_to_str(dest, nullptr);
    char *src_str = midsema_type_to_str(src, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "can not do a non-narrowing%s type "
        "conversion from '%s' to '%s'",
        is_implicit ? " implicit" : "", src_str, dest_str);

    free(src_str);
    free(dest_str);
    return ret;
}

// is_list          - does this ctor call use a direct list?
static bool typecheck_class_type_ctor_call(
    const struct midpar_Type *type, struct midpar_ExprSpan *args,
    const struct midlex_Token *start, struct midpar_FuncDecl **out_ctor,
    bool is_list, const struct midsema_Scope *scope,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->type == MIDSEMA_IDENTTYPE_CLASS);
    const struct midpar_Class *class_ = &ident->def->class_;
    if (!class_) {
        midgen_dynpush(
            diags, middiag_create_simple(MIDDIAG_TYPE_ERROR, start,
                                         "can't construct an incomplete type"));
        return false;
    }

    struct midpar_FuncDecl *ctor;
    auto can_init = is_list ? midsema_class_can_direct_list_init
                            : midsema_class_can_direct_init;
    bool success = can_init(class_, args, start, &ctor, scope, diags);
    if (out_ctor)
        *out_ctor = ctor;

    add_call_implicit_casts(ctor, args, scope, allocs, diags);
    return success;
}

// is_list          - does this ctor call use a direct list?
static bool typecheck_generic_type_ctor_call(const struct midpar_Type *type,
                                             struct midpar_ExprSpan *args,
                                             const struct midlex_Token *start,
                                             bool is_list,
                                             const struct midsema_Scope *scope,
                                             struct midpar_Allocators *allocs,
                                             struct mid_DiagVec *diags)
{
    if (args->len > 1)
        return false;
    else if (args->len == 0)
        return midsema_type_is_value_constructible(type, scope);

    struct midpar_FuncDecl *conv;
    enum midsema_TypeConvRank rank;
    if (midsema_type_is_ref(type)) {
        rank = midsema_get_implicit_ref_bind_rank(
            type, args->arr[0], type->lv_ref, true, &conv, scope, diags);
    } else {
        rank = midsema_get_implicit_conv_rank(type, args->arr[0], true, true,
                                              &conv, scope, diags);
    }

    // important that this is done BEFORE adding the implicit cast, else the arg
    // type will always appear to be the same as the dest type.
    if (rank == MIDSEMA_TYPE_CONV_CONVERSION && is_list &&
        midsema_is_conv_narrowing(type, args->arr[0], scope)) {
        midgen_dynpush(diags, non_narrowing_conv_failed_err(
                                  type, &args->arr[0]->ret, start, true));
    }

    if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH &&
        rank != MIDSEMA_TYPE_CONV_FAILURE) {
        midsema_add_implicit_cast(type, args->arr[0], conv, rank, scope,
                                  allocs);
    }

    return rank != MIDSEMA_TYPE_CONV_FAILURE;
}

// returns true if a ctor was found, false otherwise.
// out_ctor         - optional, set to NULL if there isn't a ctor, tho
//                    that doesn't necessarily mean the function failed.
// is_list          - does this ctor call use a direct list?
static bool typecheck_ctor_call(const struct midpar_Type *type,
                                struct midpar_ExprSpan *args,
                                const struct midlex_Token *start,
                                struct midpar_FuncDecl **out_ctor, bool is_list,
                                const struct midsema_Scope *scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    for (mid_isize i = 0; i < args->len; ++i) {
        if (MIDPAR_GET_ERR(args->arr[i]))
            return false;
    }

    if (midsema_type_is_class(type)) {
        return typecheck_class_type_ctor_call(type, args, start, out_ctor,
                                              is_list, scope, allocs, diags);
    } else {
        return typecheck_generic_type_ctor_call(type, args, start, is_list,
                                                scope, allocs, diags);
    }
}

static struct mid_Diag note_func_candidate(const struct midpar_FuncDecl *func)
{
    return middiag_create_simple(MIDDIAG_TYPE_NOTE, MIDPAR_GET_START(func),
                                 "candidate not viable");
}

static void note_func_candidates(const char *name,
                                 const struct midpar_ExprSpan *args,
                                 struct midsema_Scope *scope, bool is_qualified,
                                 struct mid_DiagVec *diags)
{
    auto funcs = midsema_find_candidate_funcs(name, args, scope, is_qualified);

    for (mid_isize i = 0; i < funcs.len; ++i) {
        midgen_dynpush(diags,
                       middiag_create_simple(MIDDIAG_TYPE_NOTE,
                                             MIDPAR_GET_START(funcs.arr[i]),
                                             "candidate not viable"));
    }

    midgen_dyndeinit(&funcs);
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

static struct mid_Diag ambiguous_func_call_err(const char *name,
                                               const struct midlex_Token *tok)
{
    if (!name)
        name = "(anonymous)";

    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "ambiguous call to function '%s'", name);
}

static struct mid_Diag type_not_callable_err(const struct midpar_Type *type,
                                             const struct midpar_ExprSpan *args,
                                             const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(type, nullptr);

    struct mid_Dynstr arg_types = {};
    if (args->len == 0)
        midstr_append(&arg_types, "void");

    for (mid_isize i = 0; i < args->len; ++i) {
        if (i > 0)
            midstr_append(&arg_types, ", ");

        char *param_str = midsema_type_to_str(&args->arr[i]->ret, nullptr);
        midstr_append(&arg_types, param_str);
        free(param_str);
    }

    struct mid_Diag diag = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "type '%s' is not callable with arguments of type (%s)", type_str,
        arg_types.str);

    midstr_deinit(&arg_types);
    return diag;
}

static void set_func_call_node(struct midpar_Expr *expr,
                               struct midsema_Scope *scope,
                               struct mid_DiagVec *diags)
{
    struct midpar_Expr *callee = expr->info.call.callee;

    bool qualified =
        midsema_is_scope_res(callee->type) || midsema_is_memb_sel(callee->type);
    char *qual_name = scope_res_name(callee);

    struct midsema_Scope *res = callee->ret.spec == MIDPAR_TYPESPEC_FUNC
                                    ? callee->ret.func.scope
                                    : scope;

    if (callee->ret.spec == MIDPAR_TYPESPEC_FUNC) {
        // bum ass code
        bool is_method = midsema_is_memb_sel(callee->type);

        bool ambiguous;
        if (is_method)
            expr->node = MIDPAR_GET_NODE(midsema_find_method(
                callee->ret.func.name, &MIDPAR_EXPRSPAN(expr->info.call.args),
                res, method_call_this_quals(expr), &ambiguous));
        else
            expr->node = MIDPAR_GET_NODE(midsema_find_func(
                callee->ret.func.name, &MIDPAR_EXPRSPAN(expr->info.call.args),
                res, qualified, &ambiguous));

        if (ambiguous) {
            midgen_dynpush(diags,
                           ambiguous_func_call_err(callee->ret.func.name,
                                                   MIDPAR_GET_START(expr)));
            set_err(expr);
        } else if (!expr->node) {
            midgen_dynpush(diags, bad_overload_call_err(
                                      qual_name, MIDPAR_GET_START(callee)));
            if (is_method)
                note_method_candidates(callee->ret.func.name, res, diags);
            else
                note_func_candidates(callee->ret.func.name,
                                     &MIDPAR_EXPRSPAN(callee->info.call.args),
                                     res, qualified, diags);
            set_err(expr);
        } else {
#ifdef MIDPAR_DEBUG_LOG_CALLS
            printf("calling func at %d:%d\n", expr->node->start->pos.line,
                   expr->node->start->pos.column);
#endif
        }
    } else if (callee->ret.spec == MIDPAR_TYPESPEC_FPTR) {
        MID_CRASH("calling function ptrs not implemented");
    } else {
        midgen_dynpush(
            diags, type_not_callable_err(&callee->ret,
                                         &MIDPAR_EXPRSPAN(expr->info.call.args),
                                         MIDPAR_GET_START(expr)));
        set_err(callee);
        set_err(expr);
    }

    free(qual_name);
}

static void typecheck_functional_cast_expr(struct midpar_Expr *cast,
                                           const struct midsema_Scope *scope,
                                           struct midpar_Allocators *allocs,
                                           struct mid_DiagVec *diags)
{
    cast->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    const struct midpar_Type *type = &cast->ret;
    cast->ret = midpar_copy_type(type);

    struct midpar_FuncDecl *ctor;
    if (!typecheck_ctor_call(type, &MIDPAR_EXPRSPAN(cast->info.args),
                             MIDPAR_GET_START(cast), &ctor,
                             cast->uses_list_init, scope, allocs, diags)) {
        midgen_dynpush(diags,
                       no_matching_ctor_err(type, MIDPAR_GET_START(cast)));
        set_err(cast);
        return;
    }

    cast->node = MIDPAR_GET_NODE(ctor);
}

static void typecheck_call_expr(struct midpar_Expr *expr,
                                struct midsema_Scope *scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags)
{
    set_func_call_node(expr, scope, diags);
    if (!expr->node)
        return;

    add_call_implicit_casts(&expr->node->func_decl,
                            &MIDPAR_EXPRSPAN(expr->info.call.args), scope,
                            allocs, diags);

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
    const struct midpar_Expr *lhs = expr->info.bin.lhs;

    if (lhs->valtype != MIDPAR_EXPRVALUE_LVALUE) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                                  "%s are unassignable",
                                  lhs->valtype == MIDPAR_EXPRVALUE_XVALUE
                                      ? "xvalues"
                                      : "prvalues"));
        set_err(expr);
    } else {
        expr->ret = midpar_copy_type(&lhs->ret);
        expr->ret.lv_ref = true;
        expr->ret.rv_ref = false;
    }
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

    const struct midpar_Expr *child = expr->info.child;

    if (child->valtype != MIDPAR_EXPRVALUE_LVALUE) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                                  "%s %s requires an lvalue",
                                  is_prefix ? "prefix" : "postfix",
                                  is_inc ? "increment" : "decrement"));
        set_err(expr);
    } else {
        expr->ret = midpar_copy_type(&child->ret);
    }
}

static void typecheck_deref_expr(struct midpar_Expr *expr,
                                 struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_LVALUE;

    const struct midpar_Expr *child = expr->info.child;

    if (midsema_n_indir(&child->ret) == 0) {
        char *tname = midsema_type_to_str(&child->ret, nullptr);
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                                  "cannot dereference type '%s'", tname));
        free(tname);
        set_err(expr);
    } else {
        bool failed;
        expr->ret = midsema_deref_type(&child->ret, &failed);
        assert(!failed);
    }
}

static void typecheck_ref_expr(struct midpar_Expr *expr,
                               struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    const struct midpar_Expr *child = expr->info.child;

    if (child->valtype != MIDPAR_EXPRVALUE_LVALUE) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                                  "cannot reference an rvalue"));
        set_err(expr);
    }

    bool failed;
    expr->ret = midsema_ref_type(&child->ret, &failed);
    assert(!failed);
}

static void typecheck_arr_subscr_expr(struct midpar_Expr *expr,
                                      struct mid_DiagVec *diags)
{
    const struct midpar_Expr *lhs = expr->info.bin.lhs;
    const struct midpar_Expr *rhs = expr->info.bin.rhs;

    bool lhs_valid = lhs->ret.spec == MIDPAR_TYPESPEC_ARRAY ||
                     midsema_n_indir(&lhs->ret) > 0;
    bool rhs_valid = rhs->ret.spec == MIDPAR_TYPESPEC_ARRAY ||
                     midsema_n_indir(&rhs->ret) > 0;

    bool lhs_int = midsema_type_is_integral(&lhs->ret);
    bool rhs_int = midsema_type_is_integral(&rhs->ret);

    if (!(lhs_valid && rhs_int) && !(rhs_valid && lhs_int)) {
        char *lhs_tname = midsema_type_to_str(&lhs->ret, nullptr);
        char *rhs_tname = midsema_type_to_str(&rhs->ret, nullptr);
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                                  "cannot subscript types '%s' and '%s'",
                                  lhs_tname, rhs_tname));
        free(lhs_tname);
        free(rhs_tname);
        set_err(expr);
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
    const struct midpar_Expr *rhs = expr->info.bin.rhs;

    expr->valtype = rhs->valtype;
    expr->ret = midpar_copy_type(&rhs->ret);
}

static struct mid_Diag
no_contextual_conv_to_bool_err(const struct midpar_Type *src,
                               const struct midlex_Token *tok)
{
    char *src_str = midsema_type_to_str(src, nullptr);

    struct mid_Diag diag = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "no contextual conversion from type '%s' to bool", src_str);

    free(src_str);
    return diag;
}

static enum midpar_TypeSpec arith_prom_typespec(enum midpar_TypeSpec spec)
{
    if (midsema_typespec_is_integral(spec))
        return midsema_integral_typespec_prom(spec);
    else if (midsema_typespec_is_floating(spec))
        return spec;
    else
        MID_CRASH("can't promote type spec");
}

static struct midpar_Type arith_prom_type(struct midpar_Type *type)
{
    struct midpar_Type ret = midpar_copy_type(type);
    ret.spec = arith_prom_typespec(ret.spec);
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

// returns true on success, false on failure.
// out_type                 - required. the resulting type of the arithmetic
//                            promotion.
static bool apply_implicit_unary_arith_conv(struct midpar_Expr *child,
                                            const struct midsema_Scope *scope,
                                            struct midpar_Allocators *allocs,
                                            struct mid_DiagVec *diags,
                                            struct midpar_Type *out_type)
{
    *out_type = arith_prom_type(&child->ret);

    if (!midsema_apply_implicit_conv_sequence(out_type, child, true, true,
                                              scope, allocs, diags)) {
        midpar_type_deinit(out_type);
        *out_type = (struct midpar_Type){};
        return false;
    }

    return true;
}

// returns true on success, false on failure.
// out_type                 - required. the resulting type of the arithmetic
//                            promotion.
static bool apply_implicit_bin_arith_conv(struct midpar_Expr *lhs,
                                          struct midpar_Expr *rhs,
                                          const struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags,
                                          struct midpar_Type *out_type)
{
    int32_t lhs_rank =
        midsema_typespec_conv_rank(arith_prom_typespec(lhs->ret.spec));
    int32_t rhs_rank =
        midsema_typespec_conv_rank(arith_prom_typespec(rhs->ret.spec));
    *out_type = lhs_rank > rhs_rank ? arith_prom_type(&lhs->ret)
                                    : arith_prom_type(&rhs->ret);

    if (!midsema_apply_implicit_conv_sequence(out_type, lhs, true, true, scope,
                                              allocs, diags)) {
        midpar_type_deinit(out_type);
        *out_type = (struct midpar_Type){};
        return false;
    }

    if (!midsema_apply_implicit_conv_sequence(out_type, rhs, true, true, scope,
                                              allocs, diags)) {
        midpar_type_deinit(out_type);
        *out_type = (struct midpar_Type){};
        return false;
    }

    return true;
}

static void conv_cond_e1_to_bool(struct midpar_Expr *cond,
                                 const struct midsema_Scope *scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    struct midpar_Type boolean =
        midpar_create_simple_type(MIDPAR_TYPESPEC_BOOL, 0);

    struct midpar_Expr *e1 = cond->info.tri.args[0];

    if (!midsema_apply_explicit_conv_sequence(&boolean, e1, true, true, scope,
                                              allocs, diags)) {
        midgen_dynpush(diags, no_contextual_conv_to_bool_err(
                                  &e1->ret, MIDPAR_GET_START(e1)));
        set_err(cond);
    }

    midpar_type_deinit(&boolean);
}

static struct mid_Diag type_mismatch_in_cond_err(const struct midpar_Expr *cond)
{
    char *e2_str = midsema_type_to_str(&cond->info.tri.args[1]->ret, nullptr);
    char *e3_str = midsema_type_to_str(&cond->info.tri.args[2]->ret, nullptr);

    struct mid_Diag diag = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(cond),
        "can't supply operand types '%s' and '%s' to a conditional operator",
        e2_str, e3_str);

    free(e3_str);
    free(e2_str);
    return diag;
}

// if true, proceed to stage 2, otherwise end the sequence
static bool conditional_stage_1(struct midpar_Expr *cond,
                                struct midpar_Expr *e2, struct midpar_Expr *e3,
                                struct mid_DiagVec *diags)
{
    bool e2_void = midsema_type_is_void(&e2->ret);
    bool e3_void = midsema_type_is_void(&e3->ret);

    if (e2_void && e3_void) {
        cond->ret = midpar_create_simple_type(MIDPAR_TYPESPEC_VOID, 0);
        cond->valtype = MIDPAR_EXPRVALUE_PRVALUE;
        return true;
    } else if (e2_void) {
        if (e2->type == MIDPAR_EXPRTYPE_THROW) {
            cond->ret = midpar_copy_type(&e3->ret);
            cond->valtype = e3->valtype;
        } else {
            midgen_dynpush(diags, type_mismatch_in_cond_err(cond));
            set_err(cond);
        }
        return true;
    } else if (e3_void) {
        if (e3->type == MIDPAR_EXPRTYPE_THROW) {
            cond->ret = midpar_copy_type(&e2->ret);
            cond->valtype = e2->valtype;
        } else {
            midgen_dynpush(diags, type_mismatch_in_cond_err(cond));
            set_err(cond);
        }
        return true;
    } else {
        return false;
    }
}

// if true, proceed to stage 3, otherwise proceed to stage 4
static bool conditional_stage_2(struct midpar_Expr *e2, struct midpar_Expr *e3)
{
    if (midsema_types_are_same(&e2->ret, &e3->ret))
        return false;

    if (midsema_type_is_class(&e2->ret) || midsema_type_is_class(&e3->ret))
        return false;

    bool glvals =
        midsema_is_glvalue(e2->valtype) && midsema_is_glvalue(e3->valtype);
    if (glvals && e2->valtype == e3->valtype &&
        midsema_types_are_similar(&e2->ret, &e3->ret)) {
        return false;
    }

    return true;
}

enum CondConvSequence {
    CONDITIONAL_CONV_FAILURE,
    CONDITIONAL_CONV_TY_LVALUE_REF,
    CONDITIONAL_CONV_TY_RVALUE_REF,
    CONDITIONAL_CONV_TY,
    CONDITIONAL_CONV_TY_WITH_CV_OF_TX,
    CONDITIONAL_CONV_Z,
};

static enum CondConvSequence
check_cond_conv_sequence(struct midpar_Expr *x, struct midpar_Expr *y,
                         const struct midsema_Scope *scope)
{
    if (midsema_is_glvalue(y->valtype)) {
        bool lvalue = y->valtype == MIDPAR_EXPRVALUE_LVALUE;

        enum midsema_TypeConvRank rank = midsema_get_implicit_ref_bind_rank(
            &y->ret, x, lvalue, true, nullptr, scope, nullptr);
        if (rank != MIDSEMA_TYPE_CONV_FAILURE)
            return lvalue ? CONDITIONAL_CONV_TY_LVALUE_REF
                          : CONDITIONAL_CONV_TY_RVALUE_REF;
    }

    bool tx_class = midsema_type_is_class(&x->ret);
    bool ty_class = midsema_type_is_class(&y->ret);
    if (!tx_class && !ty_class)
        return CONDITIONAL_CONV_FAILURE;

    bool both_class = tx_class && ty_class;
    if (both_class && midsema_are_identptrs_eq(&x->ret.named, &y->ret.named)) {
        return midsema_dquals_are_gteq(&y->ret.dquals.arr[0],
                                       &x->ret.dquals.arr[0])
                   ? CONDITIONAL_CONV_TY
                   : CONDITIONAL_CONV_FAILURE;
    } else if (midsema_type_is_or_derives_from_base(&y->ret, &x->ret)) {
        return CONDITIONAL_CONV_TY_WITH_CV_OF_TX;
    } else {
        return CONDITIONAL_CONV_Z;
    }
}

static void perform_cond_conv_sequence(struct midpar_Expr *x,
                                       struct midpar_Expr *y,
                                       enum CondConvSequence sequence,
                                       const struct midsema_Scope *scope,
                                       struct midpar_Allocators *allocs)
{
    switch (sequence) {
    case CONDITIONAL_CONV_TY:
        assert(midsema_apply_implicit_conv_sequence(&y->ret, x, true, true,
                                                    scope, allocs, nullptr));
        break;

    case CONDITIONAL_CONV_TY_LVALUE_REF:
        assert(midsema_apply_implicit_ref_bind(&y->ret, x, true, true, scope,
                                               allocs, nullptr));
        break;

    case CONDITIONAL_CONV_TY_RVALUE_REF:
        assert(midsema_apply_implicit_ref_bind(&y->ret, x, false, true, scope,
                                               allocs, nullptr));
        break;

    case CONDITIONAL_CONV_TY_WITH_CV_OF_TX: {
        struct midpar_Type tmp = midpar_copy_type(&y->ret);
        tmp.dquals.arr[0] = x->ret.dquals.arr[0];
        assert(midsema_apply_implicit_conv_sequence(&tmp, x, true, true, scope,
                                                    allocs, nullptr));
        midpar_type_deinit(&tmp);
    } break;

    case CONDITIONAL_CONV_Z: {
        struct midpar_Type z;
        assert(midsema_lvalue_transform(&z, &y->ret, &x->ret));
        assert(midsema_apply_implicit_conv_sequence(&z, x, true, true, scope,
                                                    allocs, nullptr));
        midpar_type_deinit(&z);
    } break;

    case CONDITIONAL_CONV_FAILURE:
        MID_CRASH("cant perform conditional operator conv sequence");
    }
}

// if false, proceed to stage 4
static bool conditional_stage_3(struct midpar_Expr *cond,
                                struct midpar_Expr *e2, struct midpar_Expr *e3,
                                const struct midsema_Scope *scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags)
{
    enum CondConvSequence e2_to_e3 = check_cond_conv_sequence(e2, e3, scope);
    enum CondConvSequence e3_to_e2 = check_cond_conv_sequence(e3, e2, scope);

    bool a_success = e2_to_e3 != CONDITIONAL_CONV_FAILURE;
    bool b_success = e3_to_e2 != CONDITIONAL_CONV_FAILURE;
    if (!a_success && !b_success)
        return false;

    if (a_success && b_success) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(cond),
                                  "ambiguous implicit conversion between the "
                                  "operands of the conditional operator"));
        return true;
    } else if (a_success) {
        perform_cond_conv_sequence(e2, e3, e2_to_e3, scope, allocs);
    } else {
        perform_cond_conv_sequence(e3, e2, e2_to_e3, scope, allocs);
    }

    return false;
}

// if true proceed to stage 5, else go to stage 6
static bool conditional_stage_4(const struct midpar_Expr *e2,
                                const struct midpar_Expr *e3)
{
    if (midsema_types_are_same(&e2->ret, &e3->ret))
        return false;

    return midsema_type_is_class(&e2->ret) || midsema_type_is_class(&e3->ret);
}

// if false proceed to stage 6
static bool conditional_stage_5(struct midpar_Expr *e2, struct midpar_Expr *e3)
{
    // TODO: implement this
    (void)e2;
    (void)e3;
    return false;
}

static void apply_cond_stage_6_conv(struct midpar_Expr *arg,
                                    const struct midsema_Scope *scope,
                                    struct midpar_Allocators *allocs)
{
    // TODO: check for func to fptr conversions too once i add those
    if (midsema_type_is_array(&arg->ret)) {
        struct midpar_Type ptr = midsema_conv_arr_to_ptr(&arg->ret);
        midsema_add_implicit_cast(&ptr, arg, nullptr,
                                  MIDSEMA_TYPE_CONV_ALMOST_EXACT_MATCH, scope,
                                  allocs);
        midpar_type_deinit(&ptr);
    }
}

static enum midpar_ExprValueType lowest_val_cat(enum midpar_ExprValueType a,
                                                enum midpar_ExprValueType b)
{
    if (a == MIDPAR_EXPRVALUE_PRVALUE || b == MIDPAR_EXPRVALUE_PRVALUE)
        return MIDPAR_EXPRVALUE_PRVALUE;
    else if (a == MIDPAR_EXPRVALUE_XVALUE || b == MIDPAR_EXPRVALUE_XVALUE)
        return MIDPAR_EXPRVALUE_XVALUE;
    else
        return MIDPAR_EXPRVALUE_LVALUE;
}

static bool is_arith_or_enum(const struct midpar_Type *type)
{
    return midsema_type_is_arithmetic(type) || midsema_type_is_enum(type);
}

// returns whether or not the stage succeeded
static bool conditional_stage_6(struct midpar_Expr *cond,
                                struct midpar_Expr *e2, struct midpar_Expr *e3,
                                const struct midsema_Scope *scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags)
{
    apply_cond_stage_6_conv(e2, scope, allocs);
    apply_cond_stage_6_conv(e3, scope, allocs);

    if (midsema_types_are_same(&e2->ret, &e3->ret)) {
        cond->ret = midpar_copy_type(&e2->ret);
        cond->valtype = lowest_val_cat(e2->valtype, e3->valtype);
    } else if (is_arith_or_enum(&e2->ret) && is_arith_or_enum(&e3->ret)) {
        assert(apply_implicit_bin_arith_conv(e2, e3, scope, allocs, diags,
                                             &cond->ret));
        cond->valtype = lowest_val_cat(e2->valtype, e3->valtype);
    } else if (midsema_n_indir(&e2->ret) > 0 || midsema_n_indir(&e2->ret) > 0) {
        if (!midsema_composite_ptr(&cond->ret, e2, e3)) {
            midgen_dynpush(diags, type_mismatch_in_cond_err(cond));
            set_err(cond);
            return false;
        }

        assert(midsema_apply_implicit_conv_sequence(&cond->ret, e2, true, true,
                                                    scope, allocs, diags));
        assert(midsema_apply_implicit_conv_sequence(&cond->ret, e3, true, true,
                                                    scope, allocs, diags));
        cond->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    } else if (midsema_type_is_nullptr_t(&e2->ret) &&
               midsema_type_is_nullptr_t(&e3->ret)) {
        cond->ret = midpar_create_simple_type(MIDPAR_TYPESPEC_NULLPTR, 0);
        cond->valtype = lowest_val_cat(e2->valtype, e3->valtype);
    } else if (midsema_type_is_nullptr_t(&e2->ret) &&
               (midsema_type_is_nullptr_t(&e3->ret) ||
                midsema_is_null_pointer_constant(e3))) {
        cond->ret = midpar_create_simple_type(MIDPAR_TYPESPEC_NULLPTR, 0);
        midsema_apply_implicit_conv_sequence(&cond->ret, e3, true, true, scope,
                                             allocs, diags);

        cond->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    } else if (midsema_type_is_nullptr_t(&e3->ret) &&
               (midsema_type_is_nullptr_t(&e2->ret) ||
                midsema_is_null_pointer_constant(e2))) {
        cond->ret = midpar_create_simple_type(MIDPAR_TYPESPEC_NULLPTR, 0);
        midsema_apply_implicit_conv_sequence(&cond->ret, e2, true, true, scope,
                                             allocs, diags);

        cond->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    } else {
        midgen_dynpush(diags, type_mismatch_in_cond_err(cond));
        set_err(cond);
        return false;
    }

    return true;
}

static void typecheck_conditional_expr(struct midpar_Expr *cond,
                                       const struct midsema_Scope *scope,
                                       struct midpar_Allocators *allocs,
                                       struct mid_DiagVec *diags)
{
    // see the cppreference entry for the conditional operator
    // FIXME: add support for bitfields when i implement those

    // why is this so complicated

    conv_cond_e1_to_bool(cond, scope, allocs, diags);

    struct midpar_Expr *e2 = cond->info.tri.args[1];
    struct midpar_Expr *e3 = cond->info.tri.args[2];

    if (conditional_stage_1(cond, e2, e3, diags))
        return;

    if (conditional_stage_2(e2, e3)) {
        if (conditional_stage_3(cond, e2, e3, scope, allocs, diags))
            return;
    }

    if (conditional_stage_4(e2, e3)) {
        if (conditional_stage_5(e2, e3))
            return;
    }

    conditional_stage_6(cond, e2, e3, scope, allocs, diags);
}

static struct mid_Diag bad_operands_err(const struct midpar_Expr *expr,
                                        const char *type)
{
    struct mid_Diag ret;
    if (midsema_is_unaryop(expr->type)) {
        char *child_type = midsema_type_to_str(&expr->info.child->ret, nullptr);

        ret = middiag_create_simple(MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                                    "%s operator can not operate on '%s'", type,
                                    child_type);

        free(child_type);
    } else {
        char *lhs_type = midsema_type_to_str(&expr->info.bin.lhs->ret, nullptr);
        char *rhs_type = midsema_type_to_str(&expr->info.bin.rhs->ret, nullptr);

        ret = middiag_create_simple(
            MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
            "%s operator can not operate on '%s' and '%s'", type, lhs_type,
            rhs_type);

        free(lhs_type);
        free(rhs_type);
    }
    return ret;
}

static void typecheck_arith_bin_op_expr(struct midpar_Expr *expr,
                                        const struct midsema_Scope *scope,
                                        struct midpar_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    struct midpar_Expr *lhs = expr->info.bin.lhs;
    struct midpar_Expr *rhs = expr->info.bin.rhs;

    bool lhs_ptr = midsema_n_indir(&lhs->ret) > 0;
    bool rhs_ptr = midsema_n_indir(&rhs->ret) > 0;

    bool bad_op_types;
    if (midsema_type_is_void(&lhs->ret) || midsema_type_is_void(&rhs->ret)) {
        bad_op_types = true;
    } else if (is_ptr_arith_op(expr->type) && (lhs_ptr || rhs_ptr)) {
        if (lhs_ptr && rhs_ptr)
            bad_op_types = true;
        else if (lhs_ptr)
            bad_op_types = !midsema_type_is_integral(&rhs->ret);
        else
            bad_op_types = !midsema_type_is_integral(&lhs->ret);
    } else {
        bad_op_types = !midsema_type_is_arithmetic(&lhs->ret) ||
                       !midsema_type_is_arithmetic(&rhs->ret);
    }

    bool lhs_flt = midsema_type_is_floating(&lhs->ret);
    bool rhs_flt = midsema_type_is_floating(&rhs->ret);

    if (bad_op_types) {
        midgen_dynpush(diags, bad_operands_err(expr, "arithmetic"));
        set_err(expr);
    } else if (lhs_ptr) {
        expr->ret = midpar_copy_type(&lhs->ret);
    } else if (rhs_ptr) {
        expr->ret = midpar_copy_type(&rhs->ret);
    } else if ((lhs_flt || rhs_flt) && !is_flt_arith_op(expr->type)) {
        const char *name =
            expr->type == MIDPAR_EXPRTYPE_MOD ? "module" : "bitwise";
        midgen_dynpush(diags, bad_operands_err(expr, name));
        set_err(expr);
    } else {
        if (!apply_implicit_bin_arith_conv(lhs, rhs, scope, allocs, diags,
                                           &expr->ret)) {
            midgen_dynpush(diags, bad_operands_err(expr, "arithmetic"));
            set_err(expr);
        }
    }
}

static void typecheck_arith_unary_op_expr(struct midpar_Expr *expr,
                                          const struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;

    struct midpar_Expr *child = expr->info.child;

    if (!midsema_type_is_arithmetic(&child->ret)) {
        midgen_dynpush(diags, bad_operands_err(expr, "arithmetic"));
        set_err(expr);
    } else {
        if (!apply_implicit_unary_arith_conv(child, scope, allocs, diags,
                                             &expr->ret)) {
            midgen_dynpush(diags, bad_operands_err(expr, "arithmetic"));
            set_err(expr);
        }
    }
}

static void typecheck_arith_op_expr(struct midpar_Expr *expr,
                                    const struct midsema_Scope *scope,
                                    struct midpar_Allocators *allocs,
                                    struct mid_DiagVec *diags)
{
    if (midsema_is_unaryop(expr->type))
        typecheck_arith_unary_op_expr(expr, scope, allocs, diags);
    else
        typecheck_arith_bin_op_expr(expr, scope, allocs, diags);
}

// assumes logical_op->ret currently holds a bool type
static void conv_logical_arg_to_bool(struct midpar_Expr *logical_op,
                                     struct midpar_Expr *arg,
                                     const struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    if (!midsema_apply_explicit_conv_sequence(&logical_op->ret, arg, true, true,
                                              scope, allocs, diags)) {
        midgen_dynpush(diags, no_contextual_conv_to_bool_err(
                                  &arg->ret, MIDPAR_GET_START(arg)));
        set_err(logical_op);
    }
}

static void typecheck_logical_unary_op_expr(struct midpar_Expr *expr,
                                            const struct midsema_Scope *scope,
                                            struct midpar_Allocators *allocs,
                                            struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    expr->ret = midpar_create_simple_type(MIDPAR_TYPESPEC_BOOL, 0);

    conv_logical_arg_to_bool(expr, expr->info.child, scope, allocs, diags);
}

static void typecheck_logical_bin_op_expr(struct midpar_Expr *expr,
                                          const struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    expr->ret = midpar_create_simple_type(MIDPAR_TYPESPEC_BOOL, 0);

    struct midpar_Expr *lhs = expr->info.bin.lhs;
    struct midpar_Expr *rhs = expr->info.bin.rhs;

    conv_logical_arg_to_bool(expr, lhs, scope, allocs, diags);
    conv_logical_arg_to_bool(expr, rhs, scope, allocs, diags);
}

static void typecheck_logical_op_expr(struct midpar_Expr *expr,
                                      const struct midsema_Scope *scope,
                                      struct midpar_Allocators *allocs,
                                      struct mid_DiagVec *diags)
{
    if (midsema_is_unaryop(expr->type))
        typecheck_logical_unary_op_expr(expr, scope, allocs, diags);
    else
        typecheck_logical_bin_op_expr(expr, scope, allocs, diags);
}

static void typecheck_comp_op_expr(struct midpar_Expr *expr,
                                   const struct midsema_Scope *scope,
                                   struct midpar_Allocators *allocs,
                                   struct mid_DiagVec *diags)
{
    expr->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    expr->ret = midpar_create_simple_type(MIDPAR_TYPESPEC_BOOL, 0);

    struct midpar_Expr *lhs = expr->info.bin.lhs;
    struct midpar_Expr *rhs = expr->info.bin.rhs;

    bool lhs_arith = midsema_type_is_arithmetic(&lhs->ret) ||
                     midsema_type_is_enum(&lhs->ret);
    bool rhs_arith = midsema_type_is_arithmetic(&rhs->ret) ||
                     midsema_type_is_enum(&rhs->ret);

    // TODO: implement ptr comparisons

    if (lhs_arith && rhs_arith) {
        struct midpar_Type tmp;
        apply_implicit_bin_arith_conv(lhs, rhs, scope, allocs, diags, &tmp);
        midpar_type_deinit(&tmp);
    } else {
        midgen_dynpush(diags, bad_operands_err(expr, "comparison"));
        set_err(expr);
    }
}

static struct mid_Diag ident_not_nce_err(const char *ident,
                                         const struct midlex_Token *tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "'%s' does not refer to a namespace, class or enum", ident);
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
                                      lhs->info.ident, MIDPAR_GET_START(lhs)));
            set_err(lhs);
        } else if (!midsema_is_nce_ident(raw->type)) {
            midgen_dynpush(diags, ident_not_nce_err(lhs->info.ident,
                                                    MIDPAR_GET_START(lhs)));
            set_err(lhs);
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

    struct midpar_Expr *lhs = expr->info.bin.lhs;
    const struct midpar_Expr *rhs = expr->info.bin.rhs;
    assert(rhs->type == MIDPAR_EXPRTYPE_IDENTIFIER);

    struct midsema_IdentPtr lhs_ident = bin_scope_get_lhs(lhs, scope, diags);
    if (midsema_is_identptr_null(&lhs_ident)) {
        set_err(expr);
        return;
    }

    const struct midsema_Scope *lhs_scope =
        midsema_ident_child_scope(midsema_deref_identptr(&lhs_ident));

    struct midsema_Ident *raw =
        midsema_find_local_ident(lhs_scope, rhs->info.ident);
    if (!raw) {
        midgen_dynpush(diags, middiag_ident_undeclared_err(
                                  rhs->info.ident, MIDPAR_GET_START(rhs)));
        set_err(expr);
        return;
    }

    expr->scope_res_ident = midsema_create_identptr(raw);
}

static void unary_scope_res_scope(struct midpar_Expr *expr,
                                  struct midsema_Scope *scope,
                                  struct mid_DiagVec *diags)
{
    struct midpar_Expr *child = expr->info.child;
    assert(child->type == MIDPAR_EXPRTYPE_IDENTIFIER);

    struct midsema_Ident *raw =
        midsema_find_local_ident(scope->parent, child->info.ident);
    if (!raw) {
        midgen_dynpush(diags, middiag_ident_undeclared_err(
                                  child->info.ident, MIDPAR_GET_START(child)));
        set_err(child);
        set_err(expr);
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

    if (midsema_is_identptr_null(&expr->scope_res_ident))
        return;

    typecheck_expr_via_ident(expr,
                             midsema_deref_identptr(&expr->scope_res_ident));
}

static struct mid_Diag
memb_sel_lhs_not_class_err(const struct midpar_Expr *memb_sel)
{
    char *lhs_type = midsema_type_to_str(&memb_sel->info.bin.lhs->ret, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(memb_sel),
        "member select lhs '%s' is not a class or union", lhs_type);

    free(lhs_type);
    return ret;
}

static struct mid_Diag
memb_sel_expects_ptr_err(const struct midpar_Expr *memb_sel)
{
    char *lhs_type = midsema_type_to_str(&memb_sel->info.bin.lhs->ret, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(memb_sel),
        "member select lhs '%s' is not a pointer", lhs_type);

    free(lhs_type);
    return ret;
}

static struct mid_Diag
memb_sel_expects_non_ptr_err(const struct midpar_Expr *memb_sel)
{
    char *lhs_type = midsema_type_to_str(&memb_sel->info.bin.lhs->ret, nullptr);

    struct mid_Diag ret =
        middiag_create_simple(MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(memb_sel),
                              "member select lhs '%s' is a pointer", lhs_type);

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
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "unknown field '%s' in %s '%s'", field,
                                 is_union ? "union" : "class", class_);
}

static void typecheck_memb_sel(struct midpar_Expr *expr,
                               struct midsema_Scope *scope,
                               struct midpar_Allocators *allocs,
                               struct mid_DiagVec *diags)
{
    struct midpar_Expr *lhs = expr->info.bin.lhs;
    struct midpar_Expr *rhs = expr->info.bin.rhs;
    rhs->typechecked = true;

    typecheck_expr(lhs, scope, allocs, diags);
    if (!midsema_type_is_typecheckable(&lhs->ret)) {
        mark_expr_unknown_ret(expr);
        return;
    }

    if (lhs->ret.spec != MIDPAR_TYPESPEC_STRUCT &&
        lhs->ret.spec != MIDPAR_TYPESPEC_UNION) {
        midgen_dynpush(diags, memb_sel_lhs_not_class_err(expr));
        set_err(expr);
        return;
    } else if (memb_sel_expects_ptr(expr->type) &&
               midsema_n_indir(&lhs->ret) != 1) {
        midgen_dynpush(diags, memb_sel_expects_ptr_err(expr));
        set_err(expr);
    } else if (!memb_sel_expects_ptr(expr->type) &&
               midsema_n_indir(&lhs->ret) != 0) {
        midgen_dynpush(diags, memb_sel_expects_non_ptr_err(expr));
        set_err(expr);
    } else if (rhs->type != MIDPAR_EXPRTYPE_IDENTIFIER) {
        midgen_dynpush(diags, middiag_expected_token_err(
                                  "identifier", MIDPAR_GET_START(expr)));
        set_err(expr);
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
                                         MIDPAR_GET_START(rhs)));
        set_err(expr);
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
                              struct midpar_Allocators *allocs,
                              struct mid_DiagVec *diags)
{
    if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL)
        typecheck_call_expr(expr, scope, allocs, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_FUNCTIONAL_CAST)
        typecheck_functional_cast_expr(expr, scope, allocs, diags);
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
        typecheck_conditional_expr(expr, scope, allocs, diags);
    else if (midsema_is_arith_op(expr->type))
        typecheck_arith_op_expr(expr, scope, allocs, diags);
    else if (midsema_is_logical_op(expr->type))
        typecheck_logical_op_expr(expr, scope, allocs, diags);
    else if (midsema_is_comp_op(expr->type))
        typecheck_comp_op_expr(expr, scope, allocs, diags);
    else if (midsema_is_scope_res(expr->type))
        typecheck_scope_res_expr(expr, scope, diags);
    else if (midsema_is_memb_sel(expr->type))
        typecheck_memb_sel(expr, scope, allocs, diags);
    else if (expr->type == MIDPAR_EXPRTYPE_SIZEOF)
        typecheck_sizeof_expr(expr);
    else if (expr->type == MIDPAR_EXPRTYPE_INVALID)
        return;
    else
        MID_CRASH("typechecking op not implemented");
}

static void typecheck_overloaded_op(struct midpar_Expr *expr,
                                    struct midpar_FuncDecl *overload,
                                    struct mid_DiagVec *diags)
{
#ifdef MIDPAR_DEBUG_LOG_CALLS
    printf("found op overload at %d:%d\n", expr->tok->pos.line,
           expr->tok->pos.column);
    printf("op overload decl at %d:%d\n", MIDPAR_GET_START(overload)->pos.line,
           MIDPAR_GET_START(overload)->pos.column);
#endif

    if (overload->quals.is_delete) {
        if (MIDPAR_GET_IS_IMPLICIT(overload)) {
            midgen_dynpush(diags,
                           middiag_create_simple(
                               MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                               "call to implicitly deleted operator overload"));
        } else {
            midgen_dynpush(diags,
                           middiag_create_simple(
                               MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                               "call to deleted operator overload"));
            midgen_dynpush(diags, middiag_using_this_func_note(overload));
        }

        set_err(expr);
        return;
    }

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

// do all the children of the expr meet the given condition
static bool children_meet_cond(const struct midpar_Expr *expr,
                               bool cond(const struct midpar_Expr *))
{
    if (midsema_is_unaryop(expr->type)) {
        return cond(expr->info.child);
    } else if (midsema_is_binop(expr->type)) {
        return cond(expr->info.bin.lhs) && cond(expr->info.bin.rhs);
    } else if (midsema_is_ternaryop(expr->type)) {
        for (int i = 0; i < MID_SARRLEN(expr->info.tri.args); ++i) {
            if (!cond(expr->info.tri.args[i]))
                return false;
        }

        return true;
    } else if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL) {
        if (!cond(expr->info.call.callee))
            return false;

        for (mid_isize i = 0; i < expr->info.call.args.len; ++i) {
            if (!cond(expr->info.call.args.arr[i]))
                return false;
        }

        return true;
    } else {
        assert(midsema_expr_uses_args(expr->type));

        for (mid_isize i = 0; i < expr->info.args.len; ++i) {
            if (!cond(expr->info.args.arr[i]))
                return false;
        }

        return true;
    }
}

static void note_lambda_ret_stmts(const struct midpar_ExprLambda *lambda,
                                  struct mid_DiagVec *diags)
{
    for (mid_isize i = 0; i < lambda->ret_stmts.len; ++i) {
        const struct midpar_Return *ret_stmt = lambda->ret_stmts.arr[i];

        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_NOTE, MIDPAR_GET_START(ret_stmt),
                                  "found a return statement here"));
    }
}

static struct mid_Diag
lambda_ret_not_deducible_from_src(const struct midpar_Type *src,
                                  const struct midlex_Token *tok)
{
    char *src_str = midsema_type_to_str(src, nullptr);

    struct mid_Diag diag = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "can't deduce the return type of a lambda from the type '%s'", src_str);

    free(src_str);
    return diag;
}

static void deduce_lambda_ret(struct midpar_ExprLambda *lambda,
                              struct mid_DiagVec *diags)
{
    bool all_empty = true;
    const struct midpar_Return *full = nullptr;
    for (mid_isize i = 0; i < lambda->ret_stmts.len; ++i) {
        const struct midpar_Return *ret_stmt = lambda->ret_stmts.arr[i];
        if (MIDPAR_GET_ERR(ret_stmt) || !ret_stmt->expr ||
            MIDPAR_GET_ERR(ret_stmt->expr)) {
            continue;
        }

        all_empty = false;
        full = ret_stmt;
    }

    if (all_empty) {
        lambda->ret = midpar_create_simple_type(MIDPAR_TYPESPEC_VOID, 0);
    } else if (lambda->ret_stmts.len == 1) {
        bool failed =
            !midsema_lvalue_transform(&lambda->ret, &full->expr->ret, nullptr);
        if (failed) {
            midgen_dynpush(diags,
                           lambda_ret_not_deducible_from_src(
                               &full->expr->ret, MIDPAR_GET_START(full->expr)));
            MIDPAR_GET_ERR(lambda) = true;
        }
    } else {
        MIDPAR_GET_ERR(lambda) = true;
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(lambda),
                                  "can't deduce the return type of a lambda "
                                  "with multiple return statements"));
        note_lambda_ret_stmts(lambda, diags);
    }
}

static void typecheck_lambda_expr(struct midpar_Expr *lambda,
                                  struct midsema_Scope *scope,
                                  struct midpar_Allocators *allocs,
                                  struct mid_DiagVec *diags)
{
    struct midpar_ExprLambda *info = &lambda->info.lambda;

    if (!info->explicit_ret_type)
        deduce_lambda_ret(info, diags);

    midsema_class_create_closure(info, scope, allocs);

    lambda->valtype = MIDPAR_EXPRVALUE_PRVALUE;
    lambda->ret = midpar_create_class_type(info->closure);
}

static bool not_infected_by_err(const struct midpar_Expr *expr)
{
    return !MIDPAR_GET_ERR(expr);
}

// does the expr have any children that have been infected by an error
static bool has_err_children(const struct midpar_Expr *expr)
{
    return !children_meet_cond(expr, not_infected_by_err);
}

static bool is_typecheckable(const struct midpar_Expr *expr)
{
    return midsema_type_is_typecheckable(&expr->ret);
}

static bool has_untypecheckable_children(const struct midpar_Expr *expr)
{
    return !children_meet_cond(expr, is_typecheckable);
}

static void typecheck_init_list_expr(struct midpar_Expr *expr,
                                     struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    for (mid_isize i = 0; i < expr->info.args.len; ++i) {
        struct midpar_Expr *arg = expr->info.args.arr[i];
        typecheck_expr(arg, scope, allocs, diags);
    }
}

static void typecheck_args(struct midpar_Expr *expr,
                           struct midsema_Scope *scope,
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags)
{
    if (midsema_is_unaryop(expr->type)) {
        typecheck_expr(expr->info.child, scope, allocs, diags);
    } else if (midsema_is_binop(expr->type)) {
        typecheck_expr(expr->info.bin.lhs, scope, allocs, diags);
        typecheck_expr(expr->info.bin.rhs, scope, allocs, diags);
    } else if (midsema_is_ternaryop(expr->type)) {
        for (int i = 0; i < MID_SARRLEN(expr->info.tri.args); ++i)
            typecheck_expr(expr->info.tri.args[i], scope, allocs, diags);
    } else if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL) {
        typecheck_expr(expr->info.call.callee, scope, allocs, diags);
        for (mid_isize i = 0; i < expr->info.call.args.len; ++i) {
            typecheck_expr(expr->info.call.args.arr[i], scope, allocs, diags);
        }
    } else {
        assert(midsema_expr_uses_args(expr->type));
        for (mid_isize i = 0; i < expr->info.args.len; ++i)
            typecheck_expr(expr->info.args.arr[i], scope, allocs, diags);
    }
}

// failed               - required.
static struct midpar_FuncDecl *
check_for_overloads(const struct midpar_Expr *expr,
                    const struct midsema_Scope *scope,
                    struct mid_DiagVec *diags, bool *out_failed)
{
    *out_failed = false;

    bool ambiguous = false;
    struct midpar_FuncDecl *overload = nullptr;

    if (midsema_is_unaryop(expr->type)) {
        overload = midsema_find_op_overload(
            expr->type,
            &(struct midpar_ExprSpan){.arr = &expr->info.child, .len = 1},
            scope, &ambiguous);
    } else if (midsema_is_binop(expr->type)) {
        overload = midsema_find_op_overload(
            expr->type,
            &(struct midpar_ExprSpan){.arr =
                                          (struct midpar_Expr *[2]){
                                              expr->info.bin.lhs,
                                              expr->info.bin.rhs,
                                          },
                                      .len = 2},
            scope, &ambiguous);
    } else if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL &&
               midsema_type_is_class(&expr->info.call.callee->ret)) {
        const struct midpar_ExprCall *call = &expr->info.call;
        overload = midsema_find_call_overload(&call->callee->ret,
                                              &MIDPAR_EXPRSPAN(call->args),
                                              scope, &ambiguous);
    }

    if (ambiguous) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                                  "ambiguous operator overload call"));
        *out_failed = true;
    } else if (overload && overload->quals.is_delete) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(expr),
                                  "call to deleted operator overload"));
        *out_failed = true;
    }

    return overload;
}

static void typecheck_expr(struct midpar_Expr *expr,
                           struct midsema_Scope *scope,
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags)
{
    if (MIDPAR_GET_ERR(expr) || expr->typechecked)
        return;

    if (midsema_is_numlit(expr->type)) {
        typecheck_lit_expr(expr);
    } else if (expr->type == MIDPAR_EXPRTYPE_IDENTIFIER) {
        typecheck_ident_expr(expr, scope, allocs, diags);
    } else if (expr->type == MIDPAR_EXPRTYPE_THIS) {
        typecheck_this_expr(expr, scope, diags);
    } else if (expr->type == MIDPAR_EXPRTYPE_LAMBDA) {
        typecheck_lambda_expr(expr, scope, allocs, diags);
    } else if (expr->type == MIDPAR_EXPRTYPE_INIT_LIST) {
        if (has_err_children(expr))
            set_err(expr);
        else
            typecheck_init_list_expr(expr, scope, allocs, diags);
    } else {
        // some operators arent typechecked fully recursively so they handle
        // typechecking their children themselves
        bool check_args = !midsema_is_scope_res(expr->type) &&
                          !midsema_is_memb_sel(expr->type);
        if (check_args) {
            typecheck_args(expr, scope, allocs, diags);

            if (has_err_children(expr)) {
                set_err(expr);
                return;
            } else if (has_untypecheckable_children(expr)) {
                mark_expr_unknown_ret(expr);
                expr->typechecked = true;
                return;
            }
        }

        bool failed;
        struct midpar_FuncDecl *overload =
            check_for_overloads(expr, scope, diags, &failed);
        if (failed) {
            set_err(expr);
            return;
        }

        if (!overload)
            typecheck_op_expr(expr, scope, allocs, diags);
        else
            typecheck_overloaded_op(expr, overload, diags);
    }

    expr->typechecked = true;

    if (midsema_is_root_of_expr_tree(expr))
        midsema_const_fold_expr(expr, scope, false);
}

void midsema_typecheck_expr(struct midpar_Expr *expr,
                            struct midsema_Scope *scope,
                            struct midpar_Allocators *allocs,
                            struct mid_DiagVec *diags)
{
    typecheck_expr(expr, scope, allocs, diags);
}

static struct mid_Diag
var_not_initable_err(const struct midpar_VarDeclInst *inst,
                     const char *init_kind)
{
    const char *name = inst->name ? inst->name : "(anonymous)";

    return middiag_create_simple(MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(inst),
                                 "%svariable '%s' is not %s initializable",
                                 midsema_type_is_ref(&inst->type) ? ""
                                 : midsema_var_is_constexpr(inst) ? "constexpr "
                                 : midsema_var_is_const(inst)     ? "const "
                                                                  : "",
                                 name, init_kind);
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
    if (inst->uses_init_list || inst->init.expr)
        return false;

    inst->init_kind = MIDSEMA_INIT_DEFAULT_INIT;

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
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    inst->ctor = get_default_ctor(&inst->type);
#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("default init\n");
#endif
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

    struct midpar_Type unqual = midsema_cvref_unqualify_type(type);

    bool success = midsema_class_can_copy_init_ex(
        class_, &unqual, MIDPAR_EXPRVALUE_PRVALUE, tok, out_ctor, scope, diags);
    midpar_type_deinit(&unqual);
    return success;
}

static struct mid_Diag
excess_elements_in_aggr_init(mid_isize init_list_len, mid_isize n_expected,
                             const struct midpar_Type *type,
                             const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(type, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "aggregate initializer for type '%s' expects %" MID_PRIdsz
        " elements, got %" MID_PRIdsz,
        type_str, n_expected, init_list_len);

    free(type_str);
    return ret;
}

static struct mid_Diag
can_not_default_init_remaining_fields_err(const struct midpar_Type *type,
                                          const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(type, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "can't default initialize the remaining fields of type '%s'", type_str);

    free(type_str);
    return ret;
}

static struct mid_Diag
missing_init_list_for_sub_object_err(const struct midpar_Type *sub_obj,
                                     const struct midlex_Token *tok)
{
    char *sub_obj_str = midsema_type_to_str(sub_obj, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "expected an initializer list around sub object of type '%s'",
        sub_obj_str);

    free(sub_obj_str);
    return ret;
}

static struct mid_Diag unexpected_init_list_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "unexpected initializer list");
}

static bool typecheck_aggregate_init(const struct midpar_Type *type,
                                     struct midpar_ExprSpan *exprs,
                                     const struct midlex_Token *start,
                                     const struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags);

// returns true on success, false on failure
// init                     - the field of the init list corresponding to the
//                            sub obj
static bool handle_init_list_sub_obj(const struct midpar_Type *sub_obj,
                                     struct midpar_Expr *init,
                                     const struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    assert(midsema_type_is_aggregate(sub_obj));

    if (init->type != MIDPAR_EXPRTYPE_INIT_LIST) {
        midgen_dynpush(diags, missing_init_list_for_sub_object_err(
                                  sub_obj, MIDPAR_GET_START(init)));
        MIDPAR_GET_ERR(init) = true;
        return false;
    }

    if (!typecheck_aggregate_init(sub_obj, &MIDPAR_EXPRSPAN(init->info.args),
                                  MIDPAR_GET_START(init), scope, allocs,
                                  diags)) {
        MIDPAR_GET_ERR(init) = true;
        return false;
    }

    init->type = MIDPAR_EXPRTYPE_AGGR_INIT;
    init->ret = midsema_cv_unqualify_type(sub_obj);
    return true;
}

static bool typecheck_arr_aggr_init(const struct midpar_Type *type,
                                    struct midpar_ExprSpan *exprs,
                                    const struct midlex_Token *start,
                                    const struct midsema_Scope *scope,
                                    struct midpar_Allocators *allocs,
                                    struct mid_DiagVec *diags)
{
    if (type->array->len_expr && (size_t)exprs->len > type->array->len) {
        midgen_dynpush(diags, excess_elements_in_aggr_init(
                                  exprs->len, type->array->len, type, start));
        return false;
    } else if (type->array->len_expr && (size_t)exprs->len < type->array->len) {
        if (!midsema_type_is_default_constructible(&type->array->elem, scope)) {
            midgen_dynpush(
                diags, can_not_default_init_remaining_fields_err(type, start));
            return false;
        }
    }

    const struct midpar_Type *elem = &type->array->elem;
    bool elem_is_aggr = midsema_type_is_aggregate(elem);

    for (mid_isize i = 0; i < exprs->len; ++i) {
        if (elem_is_aggr) {
            if (!handle_init_list_sub_obj(elem, exprs->arr[i], scope, allocs,
                                          diags))
                return false;
            continue;
        } else if (exprs->arr[i]->type == MIDPAR_EXPRTYPE_INIT_LIST) {
            midgen_dynpush(diags, unexpected_init_list_err(
                                      MIDPAR_GET_START(exprs->arr[i])));
            MIDPAR_GET_ERR(exprs->arr[i]) = true;
            return false;
        }

        struct midpar_FuncDecl *ctor;
        if (!apply_copy_init(elem, exprs->arr[i], &ctor, scope, allocs, diags,
                             true)) {
            midgen_dynpush(diags, non_narrowing_conv_failed_err(
                                      elem, &exprs->arr[i]->ret,
                                      MIDPAR_GET_START(exprs->arr[i]), true));
            MIDPAR_GET_ERR(exprs->arr[i]) = true;
            return false;
        }

        if (ctor)
            midsema_add_implicit_ctor_call(exprs->arr[i], ctor, scope, allocs);
    }

    return true;
}

static bool typecheck_class_aggr_init(const struct midpar_Type *type,
                                      struct midpar_ExprSpan *exprs,
                                      const struct midlex_Token *start,
                                      const struct midsema_Scope *scope,
                                      struct midpar_Allocators *allocs,
                                      struct mid_DiagVec *diags)
{
    const struct midpar_Class *class_ =
        &midsema_deref_identptr(&type->named)->def->class_;

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(class_);

    mid_isize max_exprs =
        class_->type == MIDPAR_CLASSTYPE_UNION ? 1 : dfields.len;

    if (exprs->len > max_exprs) {
        midgen_dynpush(diags, excess_elements_in_aggr_init(
                                  exprs->len, max_exprs, type, start));
        goto failure;
    }

    for (mid_isize i = 0; i < exprs->len; ++i) {
        const struct midpar_Type *field = &dfields.arr[i]->type;

        if (midsema_type_is_aggregate(field)) {
            if (!handle_init_list_sub_obj(field, exprs->arr[i], scope, allocs,
                                          diags))
                goto failure;
        } else if (exprs->arr[i]->type == MIDPAR_EXPRTYPE_INIT_LIST) {
            midgen_dynpush(diags, unexpected_init_list_err(
                                      MIDPAR_GET_START(exprs->arr[i])));
            goto failure;
        }

        struct midpar_FuncDecl *ctor;
        if (!apply_copy_init(field, exprs->arr[i], &ctor, scope, allocs, diags,
                             true)) {
            midgen_dynpush(diags, non_narrowing_conv_failed_err(
                                      field, &exprs->arr[i]->ret,
                                      MIDPAR_GET_START(exprs->arr[i]), true));
        }

        if (ctor)
            midsema_add_implicit_ctor_call(exprs->arr[i], ctor, scope, allocs);
    }

    midgen_dyndeinit(&dfields);
    return true;

failure:
    midgen_dyndeinit(&dfields);
    return false;
}

// returns true on success, false if there were any errors
static bool typecheck_aggregate_init(const struct midpar_Type *type,
                                     struct midpar_ExprSpan *exprs,
                                     const struct midlex_Token *start,
                                     const struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    if (midsema_type_is_array(type))
        return typecheck_arr_aggr_init(type, exprs, start, scope, allocs,
                                       diags);
    else
        return typecheck_class_aggr_init(type, exprs, start, scope, allocs,
                                         diags);
}

static bool args_have_err(const struct midpar_ExprPVec *args)
{
    for (mid_isize i = 0; i < args->len; ++i) {
        if (MIDPAR_GET_ERR(args->arr[i]))
            return true;
    }

    return false;
}

static bool check_aggregate_init(struct midpar_VarDeclInst *inst,
                                 const struct midsema_Scope *scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    if (!inst->uses_init_list || !inst->init_list.braced)
        return false;
    if (!midsema_type_is_aggregate(&inst->type))
        return false;

    inst->init_kind = MIDSEMA_INIT_AGGREGATE_INIT;

    if (args_have_err(&inst->init_list.args)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    if (!typecheck_aggregate_init(
            &inst->type, &MIDPAR_EXPRSPAN(inst->init_list.args),
            MIDPAR_GET_START(inst), scope, allocs, diags)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("aggregate init\n");
#endif
    return true;
}

static bool check_copy_aggregate_init(struct midpar_VarDeclInst *inst,
                                      const struct midsema_Scope *scope,
                                      struct midpar_Allocators *allocs,
                                      struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type != MIDPAR_EXPRTYPE_INIT_LIST)
        return false;
    if (!midsema_type_is_aggregate(&inst->type))
        return false;

    inst->init_kind = MIDSEMA_INIT_COPY_AGGREGATE_INIT;

    struct midpar_ExprPVec *args = &inst->init.expr->info.args;
    if (args_have_err(args)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    if (!typecheck_aggregate_init(&inst->type, &MIDPAR_EXPRSPAN(*args),
                                  MIDPAR_GET_START(inst), scope, allocs,
                                  diags)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    if (!can_init_from_tmp(&inst->type, MIDPAR_GET_START(inst), &inst->ctor,
                           scope, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("copy aggregate init\n");
#endif
    return true;
}

static bool check_value_init(struct midpar_VarDeclInst *inst,
                             const struct midsema_Scope *scope,
                             struct mid_DiagVec *diags)
{
    if (!inst->uses_init_list || inst->init_list.args.len != 0)
        return false;

    inst->init_kind = MIDSEMA_INIT_VALUE_INIT;

    if (!midsema_type_is_value_constructible(&inst->type, scope)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "value"));
        MIDPAR_GET_ERR(inst) = true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("value init\n");
#endif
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

    inst->init_kind = MIDSEMA_INIT_COPY_VALUE_INIT;

    if (!midsema_type_is_value_constructible(&inst->type, scope)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "value"));
        MIDPAR_GET_ERR(inst) = true;
        return true;
    } else if (!can_init_from_tmp(&inst->type,
                                  MIDPAR_GET_START(inst->init.expr),
                                  &inst->ctor, scope, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("copy value init\n");
#endif
    return true;
}

static bool check_copy_init(struct midpar_VarDeclInst *inst,
                            const struct midsema_Scope *scope,
                            struct midpar_Allocators *allocs,
                            struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type == MIDPAR_EXPRTYPE_INIT_LIST)
        return false;
    if (midsema_type_is_ref(&inst->type))
        return false;

    inst->init_kind = MIDSEMA_INIT_COPY_INIT;

    struct midpar_Expr *src = inst->init.expr;
    if (MIDPAR_GET_ERR(src)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    if (!apply_copy_init(&inst->type, src, &inst->ctor, scope, allocs, diags,
                         false)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("copy init\n");
#endif
    return true;
}

static bool check_ref_copy_init(struct midpar_VarDeclInst *inst,
                                const struct midsema_Scope *scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type == MIDPAR_EXPRTYPE_INIT_LIST)
        return false;
    if (!midsema_type_is_ref(&inst->type))
        return false;

    inst->init_kind = MIDSEMA_INIT_REF_COPY_INIT;

    struct midpar_Expr *other = inst->init.expr;
    if (MIDPAR_GET_ERR(other)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    if (!midsema_apply_implicit_ref_bind(&inst->type, other, inst->type.lv_ref,
                                         true, scope, allocs, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("ref copy init\n");
#endif
    return true;
}

static struct mid_Diag
excess_elements_in_scalar_init_err(const struct midpar_Type *scalar,
                                   const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(scalar, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "excess elements in the scalar initializer of type '%s'", type_str);

    free(type_str);
    return ret;
}

// automatically adds implicit casts to the arguments as necessary.
// returns whether or not the direct initialization succeeded
// is_list                  - are we looking for a direct list or just a direct
//                            init?
// tok                      - token to refer to for diagnostics.
static bool generic_direct_init_class(
    const struct midpar_Type *type, struct midpar_ExprSpan *args,
    struct midpar_FuncDecl **out_ctor, bool is_list,
    const struct midlex_Token *tok, const struct midsema_Scope *scope,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    const struct midpar_Class *class_ =
        &midsema_deref_identptr(&type->named)->def->class_;

    struct midpar_FuncDecl *ctor;
    auto direct_init = is_list ? midsema_class_can_direct_list_init
                               : midsema_class_can_direct_init;
    if (!class_ || !direct_init(class_, args, tok, &ctor, scope, diags)) {
        midgen_dynpush(diags, no_matching_ctor_err(type, tok));
        return false;
    }

    if (ctor)
        add_call_implicit_casts(ctor, args, scope, allocs, diags);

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
                                struct midpar_ExprSpan *args,
                                struct midpar_FuncDecl **out_ctor, bool is_list,
                                const struct midlex_Token *tok,
                                const struct midsema_Scope *scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    if (midsema_type_is_class(type)) {
        if (!generic_direct_init_class(type, args, out_ctor, is_list, tok,
                                       scope, allocs, diags)) {
            return false;
        }
    } else if (midsema_type_is_array(type)) {
        midgen_dynpush(diags, no_matching_ctor_err(type, tok));
        return false;
    } else if (args->len == 1) {
        struct midpar_Expr *src = args->arr[0];

        // direct initializations allow explicit conversions
        auto apply_conv =
            is_list ? midsema_apply_non_narrowing_explicit_conv_sequence
                    : midsema_apply_explicit_conv_sequence;
        if (!apply_conv(type, src, true, true, scope, allocs, diags)) {
            midgen_dynpush(diags, no_matching_ctor_err(type, tok));
            return false;
        }
    } else {
        midgen_dynpush(diags, excess_elements_in_scalar_init_err(type, tok));
        return false;
    }

    return true;
}

static bool check_direct_init(struct midpar_VarDeclInst *inst,
                              const struct midsema_Scope *scope,
                              struct midpar_Allocators *allocs,
                              struct mid_DiagVec *diags)
{
    if (!inst->uses_init_list || inst->init_list.args.len == 0)
        return false;
    if (midsema_type_is_ref(&inst->type))
        return false;

    bool is_list = inst->init_list.braced;
    inst->init_kind =
        is_list ? MIDSEMA_INIT_DIRECT_LIST_INIT : MIDSEMA_INIT_DIRECT_INIT;

    struct midpar_ExprPVec *args = &inst->init_list.args;
    if (args_have_err(args)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    if (!generic_direct_init(&inst->type, &MIDPAR_EXPRSPAN(*args), &inst->ctor,
                             is_list, MIDPAR_GET_START(inst), scope, allocs,
                             diags)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    if (is_list)
        printf("direct list init\n");
    else
        printf("direct init\n");
#endif
    return true;
}

// automatically adds implicit casts to the arguments as necessary.
// returns whether or not the direct initialization succeeded
// is_list                  - are we looking for a direct list or just a direct
//                            init?
// tok                      - token to refer to for diagnostics.
static bool generic_ref_direct_init(
    const struct midpar_Type *type, struct midpar_ExprSpan *args,
    struct midpar_FuncDecl **out_ctor, bool is_list,
    const struct midlex_Token *tok, const struct midsema_Scope *scope,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    if (args->len == 1) {
        struct midpar_Expr *src = args->arr[0];

        auto apply_ref_bind =
            is_list ? midsema_apply_non_narrowing_explicit_ref_bind
                    : midsema_apply_explicit_ref_bind;
        if (!apply_ref_bind(type, src, type->lv_ref, true, scope, allocs,
                            diags)) {
            midgen_dynpush(diags, no_matching_ctor_err(type, tok));
            return false;
        }
    } else {
        if (!generic_direct_init(type, args, out_ctor, is_list, tok, scope,
                                 allocs, diags)) {
            return false;
        }

        if (!can_init_from_tmp(type, tok, nullptr, scope, diags)) {
            midgen_dynpush(diags, no_matching_ctor_err(type, tok));
            return false;
        }
    }

    return true;
}

static bool check_ref_direct_init(struct midpar_VarDeclInst *inst,
                                  const struct midsema_Scope *scope,
                                  struct midpar_Allocators *allocs,
                                  struct mid_DiagVec *diags)
{
    if (!inst->uses_init_list || inst->init_list.args.len == 0)
        return false;
    if (!midsema_type_is_ref(&inst->type))
        return false;

    bool is_list = inst->init_list.braced;
    inst->init_kind = is_list ? MIDSEMA_INIT_REF_DIRECT_LIST_INIT
                              : MIDSEMA_INIT_REF_DIRECT_INIT;

    struct midpar_ExprPVec *args = &inst->init_list.args;
    if (args_have_err(args)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    if (!generic_ref_direct_init(&inst->type, &MIDPAR_EXPRSPAN(*args),
                                 &inst->ctor, is_list, MIDPAR_GET_START(inst),
                                 scope, allocs, diags)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    if (is_list)
        printf("ref direct list init\n");
    else
        printf("ref direct init\n");
#endif
    return true;
}

static void
remove_copy_direct_list_init_list(struct midpar_Expr *init_list,
                                  struct midpar_FuncDecl *direct_ctor,
                                  const struct midsema_Scope *scope)
{
    assert(init_list->type == MIDPAR_EXPRTYPE_INIT_LIST);

    if (direct_ctor) {
        midsema_init_list_to_implicit_ctor_call(direct_ctor, init_list, scope);
    } else {
        assert(init_list->info.args.len == 1);
        struct midpar_Expr *child = init_list->info.args.arr[0];
        midpar_expr_deinit(init_list);
        *init_list = *child;
    }
}

static bool check_copy_direct_list_init(struct midpar_VarDeclInst *inst,
                                        const struct midsema_Scope *scope,
                                        struct midpar_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type != MIDPAR_EXPRTYPE_INIT_LIST ||
        inst->init.expr->info.args.len == 0) {
        return false;
    }
    if (midsema_type_is_ref(&inst->type)) {
        return false;
    }

    inst->init_kind = MIDSEMA_INIT_COPY_DIRECT_LIST_INIT;

    struct midpar_ExprPVec *args = &inst->init.expr->info.args;
    if (args_have_err(args)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    struct midpar_FuncDecl *direct_ctor;
    if (!generic_direct_init(&inst->type, &MIDPAR_EXPRSPAN(*args), &direct_ctor,
                             true, MIDPAR_GET_START(inst), scope, allocs,
                             diags)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    // we gotta remove the initializer list to make navigating expr trees
    // simpler later on. also this lets us encode the direct ctor that was used
    // as an implicit ctor call expr
    remove_copy_direct_list_init_list(inst->init.expr, direct_ctor, scope);

    if (!can_init_from_tmp(&inst->type, MIDPAR_GET_START(inst->init.expr),
                           &inst->ctor, scope, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("copy direct list init\n");
#endif
    return true;
}

static bool check_ref_copy_direct_list_init(struct midpar_VarDeclInst *inst,
                                            const struct midsema_Scope *scope,
                                            struct midpar_Allocators *allocs,
                                            struct mid_DiagVec *diags)
{
    if (inst->uses_init_list || !inst->init.expr ||
        inst->init.expr->type != MIDPAR_EXPRTYPE_INIT_LIST ||
        inst->init.expr->info.args.len == 0)
        return false;
    if (!midsema_type_is_ref(&inst->type))
        return false;

    inst->init_kind = MIDSEMA_INIT_REF_COPY_DIRECT_LIST_INIT;

    struct midpar_ExprPVec *args = &inst->init.expr->info.args;
    if (args_have_err(args)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    struct midpar_FuncDecl *direct_ctor;
    if (!generic_direct_init(&inst->type, &MIDPAR_EXPRSPAN(*args), &direct_ctor,
                             true, MIDPAR_GET_START(inst), scope, allocs,
                             diags)) {
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

    // we gotta remove the initializer list to make navigating expr trees
    // simpler later on. also this lets us encode the direct ctor that was used
    // as an implicit ctor call expr
    remove_copy_direct_list_init_list(inst->init.expr, direct_ctor, scope);

    if (!can_init_from_tmp(&inst->type, MIDPAR_GET_START(inst->init.expr),
                           &inst->ctor, scope, diags)) {
        midgen_dynpush(diags, var_not_initable_err(inst, "copy"));
        MIDPAR_GET_ERR(inst) = true;
        return true;
    }

#ifdef MIDPAR_DEBUG_LOG_INIT_KINDS
    printf("ref copy direct list init\n");
#endif
    return true;
}

static void set_vdecl_init_kind(struct midpar_VarDeclInst *inst,
                                const struct midsema_Scope *scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags)
{
    if (check_default_init(inst, scope, diags))
        return;
    if (check_aggregate_init(inst, scope, allocs, diags))
        return;
    if (check_copy_aggregate_init(inst, scope, allocs, diags))
        return;
    if (check_value_init(inst, scope, diags))
        return;
    if (check_copy_value_init(inst, scope, diags))
        return;
    if (check_copy_init(inst, scope, allocs, diags))
        return;
    if (check_ref_copy_init(inst, scope, allocs, diags))
        return;
    if (check_direct_init(inst, scope, allocs, diags))
        return;
    if (check_ref_direct_init(inst, scope, allocs, diags))
        return;
    if (check_copy_direct_list_init(inst, scope, allocs, diags))
        return;
    if (check_ref_copy_direct_list_init(inst, scope, allocs, diags))
        return;

    midgen_dynpush(diags, middiag_create_simple(MIDDIAG_TYPE_ERROR,
                                                MIDPAR_GET_START(inst),
                                                "invalid initialization"));
    MIDPAR_GET_ERR(inst) = true;
}

static struct mid_Diag
constexpr_var_init_not_constexpr_err(const char *name,
                                     const struct midlex_Token *tok)
{
    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "constexpr variable '%s' must have a constexpr initializer", name);

    return ret;
}

static struct mid_Diag
constexpr_var_not_literal_type_err(const char *name,
                                   const struct midpar_Type *type,
                                   const struct midlex_Token *tok)
{
    char *type_str = midsema_type_to_str(type, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "constexpr variable '%s' has type '%s' which is not a literal type",
        name, type_str);

    free(type_str);
    return ret;
}

static void typecheck_constexpr_var(struct midpar_VarDeclInst *inst,
                                    struct mid_DiagVec *diags)
{
    if (!midsema_type_is_literal(&inst->type)) {
        midgen_dynpush(
            diags, constexpr_var_not_literal_type_err(inst->name, &inst->type,
                                                      MIDPAR_GET_START(inst)));
        MIDPAR_GET_ERR(inst) = true;
        return;
    }

    // constexpr rvalue references can only be bound to temporaries
    // with static storage, which requires the variable to be static
    // itself.
    // FIXME: check whether the initializer is an rvalue instead of checking
    //        whether the type is an rvalue ref. also just fix all the bugs
    //        with constexpr references in general.
    if (inst->type.rv_ref &&
        inst->flags.storage != MIDSEMA_STORAGE_DURATION_STATIC) {
        midgen_dynpush(diags, constexpr_var_init_not_constexpr_err(
                                  inst->name, MIDPAR_GET_START(inst)));
        MIDPAR_GET_ERR(inst) = true;
    }

    struct midlit_Value val;
    if (!midsema_var_initialize(inst, &val)) {
        midgen_dynpush(diags, constexpr_var_init_not_constexpr_err(
                                  inst->name, MIDPAR_GET_START(inst)));
        MIDPAR_GET_ERR(inst) = true;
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
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "can not %s initialize a function parameter",
                                 midsema_init_kind_to_pretty_str(kind));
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

    // constant integral types shouldnt ever use a ctor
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
        return inst->init_list.args.arr[0]->constant;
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
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    if (MIDPAR_GET_ERR(inst))
        return;

    inst->typechecked = true;

    if (!inst->uses_init_list && inst->init.expr)
        midsema_typecheck_expr(inst->init.expr, scope, allocs, diags);

    set_vdecl_init_kind(inst, scope, allocs, diags);

    if (midsema_var_is_func_param(inst) &&
        !valid_param_init_kind(inst->init_kind) &&
        inst->init_kind != MIDSEMA_INIT_ERROR) {
        midgen_dynpush(diags, invalid_param_init_kind_err(
                                  inst->init_kind, MIDPAR_GET_START(inst)));
        MIDPAR_GET_ERR(inst) = true;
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
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "constructor member initializer lists can only appear in constructors");
}

static struct mid_Diag
ctor_field_isnt_nonstatic_dmemb_err(const char *name,
                                    const struct midlex_Token *tok)
{
    if (!name)
        name = "(anonymous)";

    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "field '%s' is not a non-static data member",
                                 name);
}

static void typecheck_ctor_memb_init_kind(struct midpar_CtorMemberInit *init,
                                          const struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags)
{
    const struct midpar_Type *ftype = &init->field->type;

    if (init->init_kind == MIDSEMA_INIT_ARRAY_INIT) {
        if (init->args.len == 0 || !midsema_type_is_array(ftype)) {
            midgen_dynpush(diags,
                           middiag_create_simple(
                               MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(init),
                               "array initializer expects an array argument"));
            MIDPAR_GET_ERR(init) = true;
        }
        return;
    }

    init->init_kind =
        init->args.len == 0 ? MIDSEMA_INIT_VALUE_INIT
        : midsema_type_is_ref(ftype)
            ? (init->uses_curlies ? MIDSEMA_INIT_REF_DIRECT_LIST_INIT
                                  : MIDSEMA_INIT_REF_DIRECT_INIT)
        : init->uses_curlies ? MIDSEMA_INIT_DIRECT_LIST_INIT
                             : MIDSEMA_INIT_DIRECT_INIT;

    if (init->args.len == 0) {
        if (!midsema_type_is_value_constructible(ftype, scope)) {
            midgen_dynpush(diags,
                           no_matching_ctor_err(ftype, MIDPAR_GET_START(init)));
            MIDPAR_GET_ERR(init) = true;
        }
    } else if (!typecheck_ctor_call(ftype, &MIDPAR_EXPRSPAN(init->args),
                                    MIDPAR_GET_START(init), &init->ctor,
                                    init->uses_curlies, scope, allocs, diags)) {
        midgen_dynpush(diags,
                       no_matching_ctor_err(ftype, MIDPAR_GET_START(init)));
        MIDPAR_GET_ERR(init) = true;
    }
}

static void typecheck_ctor_memb_init(struct midpar_CtorMemberInit *init,
                                     const struct midpar_Class *class,
                                     const struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    if (MIDPAR_GET_ERR(init))
        return;

    if (!midsema_class_field_is_nonstatic_data_memb(class, init->name)) {
        midgen_dynpush(diags, ctor_field_isnt_nonstatic_dmemb_err(
                                  init->name, MIDPAR_GET_START(init)));
        MIDPAR_GET_ERR(init) = true;
        return;
    }

    init->field = &midsema_class_find_field(class, init->name)->var_inst;
    if (!init->field) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, MIDPAR_GET_START(init),
                                  "unknown field '%s'", init->name));
        MIDPAR_GET_ERR(init) = true;
        return;
    }

    typecheck_ctor_memb_init_kind(init, scope, allocs, diags);
}

void midsema_typecheck_ctor_memb_init_list(struct midpar_FuncDecl *func,
                                           struct midpar_Allocators *allocs,
                                           struct mid_DiagVec *diags)
{
    if (MIDPAR_GET_ERR(func))
        return;

    if (!midsema_func_is_ctor(func)) {
        midgen_dynpush(diags, ctor_memb_init_not_in_ctor_err(
                                  MIDPAR_GET_START(func->memb_inits.arr[0])));
        MIDPAR_GET_ERR(func) = true;
        return;
    }

    const struct midpar_Class *parent = midsema_get_method_class(func);
    const struct midsema_Scope *scope =
        midpar_func_ident(func)->func_info.def_scope;
    assert(scope);

    for (mid_isize i = 0; i < func->memb_inits.len; ++i) {
        typecheck_ctor_memb_init(func->memb_inits.arr[i], parent, scope, allocs,
                                 diags);
    }
}

static struct mid_Diag constexpr_unsuitable_err(const char *name,
                                                const char *reason,
                                                const struct midlex_Token *tok)
{
    if (!name)
        name = "(anonymous)";

    if (reason) {
        return middiag_create_simple(
            MIDDIAG_TYPE_ERROR, tok,
            "function '%s' is not constexpr suitable because %s", name, reason);
    } else {
        return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                     "function '%s' is not constexpr suitable",
                                     name);
    }
}

// check_body       - if false, only the declaration is checked for constexpr
//                    suitability, otherwise only the body is checked
static void verify_constexpr_suitability(struct midpar_FuncDecl *self,
                                         bool check_body,
                                         struct mid_DiagVec *diags)
{
    auto suitability = check_body
                           ? midsema_func_body_constexpr_suitability(self)
                           : midsema_func_decl_constexpr_suitability(self);

    if (suitability != MIDSEMA_FUNC_CONSTEXPR_SUITABLE)
        MIDPAR_GET_ERR(self) = true;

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
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "an out of line declaration of a member must be its definition");
}

static struct mid_Diag tor_outside_class_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "a constructor cant be declared outside a class");
}

void midsema_typecheck_func_decl(struct midpar_FuncDecl *func,
                                 struct mid_DiagVec *diags)
{
    if (func->quals.is_constexpr)
        verify_constexpr_suitability(func, false, diags);

    if (func->has_qualified_name && !func->has_def) {
        midgen_dynpush(diags, out_of_line_wo_def_err(MIDPAR_GET_START(func)));
        MIDPAR_GET_ERR(func) = true;
    }

    if (func->is_tor && !midsema_func_is_method(func)) {
        midgen_dynpush(diags, tor_outside_class_err(MIDPAR_GET_START(func)));
        MIDPAR_GET_ERR(func) = true;
    }
}

static struct mid_Diag func_can_not_use_def_spec(const char *spec,
                                                 const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "can not explicitly %s this function", spec);
}

static struct mid_Diag
defaulted_func_is_deleted_warn(const char *func_kind,
                               const struct midlex_Token *tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_WARNING, tok,
        "explicitly defaulted %s is implicitly deleted", func_kind);
}

static void typecheck_defaulted_func(struct midpar_FuncDecl *func,
                                     struct mid_DiagVec *diags,
                                     struct midpar_Allocators *allocs)
{
    if (!midsema_func_is_special_memb_func(func)) {
        midgen_dynpush(diags,
                       func_can_not_use_def_spec("default", func->def_start));
        MIDPAR_GET_ERR(func) = true;
    }

    assert(midsema_func_is_method(func));

    struct midpar_TypeDataQual *arg_dqual = nullptr;
    if (func->params.len >= 1)
        arg_dqual = &func->params.arr[0]->insts.arr[0]->type.dquals.arr[0];

    const struct midpar_Class *parent = midsema_get_method_class(func);
    bool deleted = false;
    if (midsema_func_is_default_ctor(func) &&
        midsema_class_implicit_default_ctor_is_deleted(parent)) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn(
                                  "default constructor", func->def_start));
        deleted = true;
    } else if (midsema_func_is_copy_ctor(func) &&
               midsema_class_implicit_copy_ctor_is_deleted(
                   parent, *arg_dqual, MIDPAR_GET_IS_IMPLICIT(func))) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn("copy constructor",
                                                             func->def_start));
        deleted = true;
    } else if (midsema_func_is_move_ctor(func) &&
               midsema_class_implicit_move_ctor_is_deleted(parent,
                                                           *arg_dqual)) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn("move constructor",
                                                             func->def_start));
        deleted = true;
    } else if (midsema_func_is_copy_assign(func) &&
               midsema_class_implicit_copy_assign_is_deleted(
                   parent, *arg_dqual, MIDPAR_GET_IS_IMPLICIT(func))) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn("copy assignment",
                                                             func->def_start));
        deleted = true;
    } else if (midsema_func_is_move_assign(func) &&
               midsema_class_implicit_move_assign_is_deleted(parent,
                                                             *arg_dqual)) {
        midgen_dynpush(diags, defaulted_func_is_deleted_warn("move assignment",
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
    } else {
        midsema_class_define_implicit_special_memb_func(func, allocs);
    }
}

void midsema_typecheck_func_body(struct midpar_FuncDecl *func,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    if (MIDPAR_GET_ERR(func))
        return;

    if (func->memb_inits.len > 0)
        midsema_typecheck_ctor_memb_init_list(func, allocs, diags);

    if (func->quals.is_constexpr)
        verify_constexpr_suitability(func, true, diags);

    if (func->quals.is_default)
        typecheck_defaulted_func(func, diags, allocs);
}

static struct mid_Diag
invalid_return_stmt_type_err(const struct midpar_Type *func_ret,
                             const struct midpar_Type *expr_type,
                             const struct midlex_Token *tok)
{
    char *func_ret_str = midsema_type_to_str(func_ret, nullptr);

    struct mid_Diag ret;

    if (expr_type) {
        char *expr_type_str = midsema_type_to_str(expr_type, nullptr);

        ret = middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                    "returning '%s' in function of type '%s'",
                                    expr_type_str, func_ret_str);

        free(expr_type_str);
    } else {
        ret = middiag_create_simple(
            MIDDIAG_TYPE_ERROR, tok,
            "expected a return value in function of type '%s'", func_ret_str);
    }

    free(func_ret_str);
    return ret;
}

static struct mid_Diag return_outside_func_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "return statement outside a function");
}

static void typecheck_return_to_type(struct midpar_Return *self,
                                     const struct midpar_Type *dest,
                                     const struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    if (!self->expr) {
        if (!midsema_type_is_void(dest)) {
            midgen_dynpush(diags, invalid_return_stmt_type_err(
                                      dest, nullptr, MIDPAR_GET_START(self)));
            MIDPAR_GET_ERR(self) = true;
        }
        return;
    } else if (MIDPAR_GET_ERR(self->expr)) {
        MIDPAR_GET_ERR(self) = true;
        return;
    } else if (!midsema_type_is_typecheckable(&self->expr->ret)) {
        return;
    }

    bool failed = false;
    if (!midsema_type_is_ref(dest)) {
        failed = !midsema_apply_implicit_ref_bind(
            dest, self->expr, dest->lv_ref, true, scope, allocs, diags);
    } else {
        struct midpar_FuncDecl *ctor;
        if (!apply_copy_init(dest, self->expr, &ctor, scope, allocs, diags,
                             false)) {
            failed = true;
        } else if (ctor) {
            midsema_add_implicit_ctor_call(self->expr, ctor, scope, allocs);
        }
    }

    if (failed) {
        midgen_dynpush(diags,
                       invalid_return_stmt_type_err(dest, &self->expr->ret,
                                                    MIDPAR_GET_START(self)));
        MIDPAR_GET_ERR(self) = true;
    }
}

void midsema_typecheck_return(struct midpar_Return *self,
                              const struct midsema_Scope *scope,
                              struct midpar_Allocators *allocs,
                              struct mid_DiagVec *diags)
{
    if (MIDPAR_GET_ERR(self))
        return;

    enum midsema_ScopeType search[] = {MIDSEMA_SCOPETYPE_FUNC};
    const struct midsema_Scope *func_scope =
        midsema_closest_scope_of_type_const(scope, search, MID_SARRLEN(search));
    if (!func_scope) {
        midgen_dynpush(diags, return_outside_func_err(MIDPAR_GET_START(self)));
        MIDPAR_GET_ERR(self) = true;
        return;
    }

    if (func_scope->node->type == MIDPAR_ASTNODETYPE_FUNC_DECL) {
        const struct midpar_Type *func_ret = &func_scope->node->func_decl.ret;
        if (!midsema_type_is_typecheckable(func_ret))
            return;

        typecheck_return_to_type(self, func_ret, scope, allocs, diags);
    } else {
        assert(func_scope->node->type == MIDPAR_ASTNODETYPE_EXPR);
        struct midpar_Expr *lambda = &func_scope->node->expr;
        assert(lambda->type == MIDPAR_EXPRTYPE_LAMBDA);

        struct midpar_ExprLambda *info = &lambda->info.lambda;
        midgen_dynpush(&info->ret_stmts, self);

        if (!info->explicit_ret_type)
            return;
        else if (!midsema_type_is_typecheckable(&info->ret))
            return;

        typecheck_return_to_type(self, &info->ret, scope, allocs, diags);
    }
}

static struct mid_Diag
non_var_in_capture_list_err(const char *name, const struct midlex_Token *tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "'%s' in the lambda capture list is not a variable", name);
}

static struct mid_Diag
var_in_capture_list_not_auto(const char *name, const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "'%s' in the lambda capture list does not "
                                 "have automatic storage duration",
                                 name);
}

static void typecheck_lambda_capture_name(struct midpar_LambdaCapture *cap,
                                          struct midsema_Scope *scope,
                                          struct mid_DiagVec *diags)
{
    struct midsema_Ident *ident = midsema_find_ident(scope, cap->name);
    if (!ident) {
        midgen_dynpush(diags, middiag_ident_undeclared_err(
                                  cap->name, MIDPAR_GET_START(cap)));
        MIDPAR_GET_ERR(cap) = true;
        return;
    }

    if (ident->type != MIDSEMA_IDENTTYPE_VAR) {
        midgen_dynpush(diags, non_var_in_capture_list_err(
                                  ident->name, MIDPAR_GET_START(cap)));
        MIDPAR_GET_ERR(cap) = true;
        return;
    }

    const struct midpar_VarDeclInst *var = &ident->decl->var_inst;
    if (var->flags.storage != MIDSEMA_STORAGE_DURATION_AUTO) {
        midgen_dynpush(diags, var_in_capture_list_not_auto(
                                  ident->name, MIDPAR_GET_START(cap)));
        MIDPAR_GET_ERR(cap) = true;
        return;
    }

    cap->ident = midsema_create_identptr(ident);
}

static void typecheck_lambda_capture_this(struct midpar_LambdaCapture *cap,
                                          struct midpar_ExprLambda *lambda,
                                          struct midsema_Scope *scope,
                                          struct mid_DiagVec *diags)
{
    struct midpar_TypeDataQual dquals;
    const struct midpar_Class *class =
        get_this_class(scope, MIDPAR_GET_START(cap), &dquals, diags);
    if (!class) {
        MIDPAR_GET_ERR(cap) = true;
        return;
    }

    lambda->this_type = midpar_create_class_type(class);
    midgen_dynpush(&lambda->this_type.dquals, dquals);
}

static struct mid_Diag
capture_mode_and_default_mismatch(const char *mode,
                                  enum midpar_LambdaCaptureDefault cap_default,
                                  const struct midlex_Token *tok)
{
    char symbol =
        cap_default == MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_REF ? '&' : '=';

    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "can't capture by %s when the capture default is '%c'", mode, symbol);
}

static void typecheck_lambda_capture(struct midpar_LambdaCapture *cap,
                                     struct midpar_ExprLambda *lambda,
                                     struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    if (MIDPAR_GET_ERR(cap))
        return;

    if (cap->is_this)
        typecheck_lambda_capture_this(cap, lambda, scope, diags);
    else
        typecheck_lambda_capture_name(cap, scope, diags);

    if (lambda->cap_default == MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_REF &&
        cap->by_ref) {
        midgen_dynpush(diags, capture_mode_and_default_mismatch(
                                  "reference", lambda->cap_default,
                                  MIDPAR_GET_START(cap)));
    } else if (lambda->cap_default == MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_VALUE &&
               !cap->by_ref) {
        midgen_dynpush(
            diags, capture_mode_and_default_mismatch(
                       "value", lambda->cap_default, MIDPAR_GET_START(cap)));
    }
}

void midsema_typecheck_lambda_captures(struct midpar_ExprLambda *lambda,
                                       struct midsema_Scope *scope,
                                       struct mid_DiagVec *diags)
{
    for (mid_isize i = 0; i < lambda->captures.len; ++i) {
        struct midpar_LambdaCapture *cap = lambda->captures.arr[i];
        typecheck_lambda_capture(cap, lambda, scope, diags);
    }
}
