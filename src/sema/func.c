#include "sema/func.h"
#include "ast/ast.h"
#include "ast/class.h"
#include "ast/expr.h"
#include "ast/func_decl.h"
#include "ast/type.h"
#include "ast/var_decl.h"
#include "diag.h"
#include "ints.h"
#include "sema/class.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/type.h"
#include "sema/typecheck.h"

enum midsema_FuncConstexprSuitability
midsema_func_body_constexpr_suitability(const struct midast_FuncDecl *self)
{
    self = midsema_get_func_definition(self);
    assert(self);

    if (self->quals.is_delete || self->quals.is_default)
        return MIDSEMA_FUNC_CONSTEXPR_SUITABLE;

    // FIXME: add support for static_assert and using

    bool ret_found = false;
    for (mid_isize i = 0; i < self->nodes.len; ++i) {
        const struct midast_Node *node = self->nodes.arr[i];

        if (node->kind == MIDAST_NODE_RETURN) {
            if (midsema_func_is_ctor(self))
                return MIDSEMA_FUNC_CONSTEXPR_RET_IN_CTOR;
            else if (ret_found)
                return MIDSEMA_FUNC_CONSTEXPR_MULTIPLE_RET;
            ret_found = true;
        } else if (node->kind == MIDAST_NODE_VAR_DECL) {
            if (node->var_decl.type.squals.is_typedef)
                return MIDSEMA_FUNC_CONSTEXPR_BAD_BODY;
        } else if (node->kind == MIDAST_NODE_EXPR_STMT) {
            if (node->expr_stmt.expr_tree)
                return MIDSEMA_FUNC_CONSTEXPR_BAD_BODY;
        } else {
            return MIDSEMA_FUNC_CONSTEXPR_BAD_BODY;
        }
    }

    return MIDSEMA_FUNC_CONSTEXPR_SUITABLE;
}

enum midsema_FuncConstexprSuitability
midsema_func_decl_constexpr_suitability(const struct midast_FuncDecl *self)
{
    if (self->quals.is_virtual)
        return MIDSEMA_FUNC_CONSTEXPR_VIRTUAL;

    if (midsema_func_is_ctor(self)) {
        const struct midast_Node *parent = MIDAST_GET_PARENT(self);
        assert(parent->kind == MIDAST_NODE_CLASS);
        if (!midsema_class_is_literal(&parent->class_))
            return MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_CTOR;
    } else if (!midsema_type_is_literal(&self->ret)) {
        return MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_RET;
    }

    for (int i = 0; i < self->params.len; ++i) {
        const struct midast_VarDecl *param = self->params.arr[i];
        if (!midsema_type_is_literal(&param->type))
            return MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_PARAM;
    }

    return MIDSEMA_FUNC_CONSTEXPR_SUITABLE;
}

bool midsema_func_is_method(const struct midast_FuncDecl *self)
{
    // in case the func has been declared out-of-line, we check its identifier's
    // parent instead of the scope it itself is placed in.
    return midast_func_ident(self)->parent->type == MIDSEMA_SCOPETYPE_CLASS;
}

bool midsema_func_is_ctor(const struct midast_FuncDecl *self)
{
    return self->is_tor && !self->is_dtor;
}

bool midsema_func_is_dtor(const struct midast_FuncDecl *self)
{
    return self->is_dtor;
}

static bool can_take_no_args(const struct midast_FuncDecl *self)
{
    if (self->params.len == 0)
        return true;

    struct midast_VarDecl **defaults =
        midast_func_ident(self)->func_info.default_args;
    if (!defaults)
        return false;

    return defaults[0] != nullptr;
}

static bool can_take_one_arg(const struct midast_FuncDecl *self)
{
    if (self->params.len == 0)
        return false;

    struct midast_VarDecl **defaults =
        midast_func_ident(self)->func_info.default_args;
    if (!defaults)
        return false;

    if (defaults[0])
        return true;
    // if there are multiple parameters we gotta check if all the rest of them
    // have default arguments
    return self->params.len == 1 || defaults[1];
}

bool midsema_func_is_default_ctor(const struct midast_FuncDecl *self)
{
    if (!midsema_func_is_ctor(self))
        return false;

    return can_take_no_args(self);
}

bool midsema_func_is_copy_ctor(const struct midast_FuncDecl *self)
{
    if (!midsema_func_is_ctor(self))
        return false;
    if (!can_take_one_arg(self))
        return false;

    const struct midast_Class *class = midsema_get_method_class(self);

    // copy constructors have the signature
    // Class(Class &)
    // with optional cv qualifiers

    const struct midast_Type *param = &self->params.arr[0]->type;
    if (!midsema_type_is_class(param))
        return false;
    if (!param->lv_ref)
        return false;

    return midsema_are_identptrs_eq(&param->named, &class->ident);
}

bool midsema_func_is_move_ctor(const struct midast_FuncDecl *self)
{
    if (!midsema_func_is_ctor(self))
        return false;
    if (!can_take_one_arg(self))
        return false;

    const struct midast_Class *class = midsema_get_method_class(self);

    // move constructors have the signature
    // Class(Class &&)
    // with optional cv qualifiers

    const struct midast_Type *param = &self->params.arr[0]->type;
    if (!midsema_type_is_class(param))
        return false;
    if (!param->rv_ref)
        return false;

    return midsema_are_identptrs_eq(&param->named, &class->ident);
}

bool midsema_func_is_copy_assign(const struct midast_FuncDecl *self)
{
    if (!midsema_func_is_method(self))
        return false;
    if (!self->is_op_overload || self->op_overload != MIDAST_EXPR_ASSIGN)
        return false;
    if (self->params.len != 1)
        return false;

    const struct midast_Class *class = midsema_get_method_class(self);

    // copy assignment overloads have the signature
    // <return-type> operator=(Class)
    // with optional cvref qualifiers so long as its not an rvalue ref

    const struct midast_Type *param = &self->params.arr[0]->type;
    if (!midsema_type_is_class(param))
        return false;
    if (param->rv_ref)
        return false;

    return midsema_are_identptrs_eq(&param->named, &class->ident);
}

bool midsema_func_is_move_assign(const struct midast_FuncDecl *self)
{
    if (!midsema_func_is_method(self))
        return false;
    if (!self->is_op_overload || self->op_overload != MIDAST_EXPR_ASSIGN)
        return false;
    if (self->params.len != 1)
        return false;

    const struct midast_Class *class = midsema_get_method_class(self);

    // move assignment overloads have the signature
    // <return-type> operator=(Class &&)
    // with optional cv qualifiers

    const struct midast_Type *param = &self->params.arr[0]->type;
    if (!midsema_type_is_class(param))
        return false;
    if (!param->rv_ref)
        return false;

    return midsema_are_identptrs_eq(&param->named, &class->ident);
}

bool midsema_func_is_special_memb_func(const struct midast_FuncDecl *self)
{
    return midsema_func_is_dtor(self) || midsema_func_is_default_ctor(self) ||
           midsema_func_is_copy_ctor(self) || midsema_func_is_move_ctor(self) ||
           midsema_func_is_copy_assign(self) ||
           midsema_func_is_move_assign(self);
}

bool midsema_func_takes_implicit_this(const struct midast_FuncDecl *self)
{
    return midsema_func_is_method(self) && !midsema_func_is_ctor(self) &&
           !self->ret.squals.is_static;
}

struct midast_Type
midsema_func_implicit_this_type(const struct midast_FuncDecl *self)
{
    const struct midsema_Scope *parent = midast_func_parent(self);
    return midsema_node_type(parent->node);
}

bool midsema_func_is_main(const struct midast_FuncDecl *self)
{
    return self->param_scope->parent->type == MIDSEMA_SCOPETYPE_ROOT &&
           self->name && !strcmp(self->name, "main");
}

bool midsema_func_is_user_provided(const struct midast_FuncDecl *self)
{
    if (MIDAST_GET_IS_IMPLICIT(self))
        return false;

    self = midsema_get_func_definition(self);
    if (!self)
        return true;

    return !self->quals.is_default && !self->quals.is_delete;
}

struct midast_FuncDecl *
midsema_get_func_definition(const struct midast_FuncDecl *self)
{
    return &midast_func_ident(self)->def->func_decl;
}

struct midast_Class *
midsema_get_method_class(const struct midast_FuncDecl *self)
{
    // check the identifier's parent instead of the declaration's parent in case
    // the func has been redeclared out-of-line
    struct midsema_Scope *parent = midast_func_ident(self)->parent;
    assert(parent->node->kind == MIDAST_NODE_CLASS);

    return &parent->node->class_;
}

enum midast_ExprValueCat
midsema_func_ret_val_cat(const struct midast_FuncDecl *self)
{
    if (midsema_type_is_func(&self->ret) || midsema_type_is_fptr(&self->ret))
        return MIDAST_EXPRVALUE_LVALUE;
    else if (self->ret.lv_ref)
        return MIDAST_EXPRVALUE_LVALUE;
    else if (self->ret.rv_ref)
        return MIDAST_EXPRVALUE_XVALUE;
    else
        return MIDAST_EXPRVALUE_PRVALUE;
}

// default_args can't be const cuz of sum discarding qualifiers in nested ptrs
// stuff idk.
// returns true if there's a missing default argument
// out_bad_idx        - idx of the bad argument if there is one
static bool missing_default_args(struct midast_VarDecl **default_args,
                                 mid_isize n, mid_isize *out_bad_idx)
{
    bool found_default = false;
    for (mid_isize i = 0; i < n; ++i) {
        if (default_args[i])
            found_default = true;
        else if (found_default) {
            if (out_bad_idx)
                *out_bad_idx = i;
            return true;
        }
    }

    return false;
}

void midsema_register_default_args(struct midast_FuncDecl *self,
                                   struct mid_DiagVec *diags)
{
    struct midast_VarDecl **default_args =
        midast_func_ident(self)->func_info.default_args;

    for (mid_isize i = 0; i < self->params.len; ++i) {
        struct midast_VarDecl *arg = default_args[i];

        struct midast_VarDecl *param = self->params.arr[i];
        if (param->init_kind == MIDSEMA_INIT_DEFAULT_INIT ||
            param->init_kind == MIDSEMA_INIT_ERROR) // not a default arg
            continue;

        if (arg) {
            midgen_dynpush(diags, middiag_ident_redefined_err(
                                      param->name, MIDAST_GET_START(param)));
            continue;
        }

        arg = param;
    }

    mid_isize bad;
    if (missing_default_args(default_args, self->params.len, &bad)) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR,
                                  MIDAST_GET_START(self->params.arr[bad]),
                                  "function '%s' is missing default arguments",
                                  self->name));
        MIDAST_GET_ERR(self) = true;
    }
}

bool midsema_funcs_have_same_type(const struct midast_FuncDecl *a,
                                  const struct midast_FuncDecl *b)
{
    if (a->quals.is_constexpr != b->quals.is_constexpr)
        return false;
    if (a->variadic != b->variadic)
        return false;
    if (a->quals.is_const != b->quals.is_const)
        return false;
    if (a->quals.is_volatile != b->quals.is_volatile)
        return false;
    if (a->quals.lv_ref != b->quals.lv_ref)
        return false;
    if (a->quals.rv_ref != b->quals.rv_ref)
        return false;
    if (a->params.len != b->params.len)
        return false;

    if (!midsema_types_are_same(&a->ret, &b->ret))
        return false;

    for (mid_isize i = 0; i < a->params.len; ++i) {
        if (!midsema_types_are_same(&a->ret, &b->ret))
            return false;
    }

    return true;
}

bool midsema_func_is_out_of_line(const struct midast_FuncDecl *self)
{
    return self->has_qualified_name;
}

bool midsema_func_is_type_cast_overload(const struct midast_FuncDecl *self)
{
    return self->is_op_overload &&
           self->op_overload == MIDAST_EXPR_TYPE_CAST_OVERLOAD;
}

bool midsema_func_is_static(const struct midast_FuncDecl *self)
{
    return self->ret.squals.is_static;
}
