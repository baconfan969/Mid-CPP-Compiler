#include "sema/func.h"
#include "ints.h"
#include "parser/ast.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/func_decl.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/class.h"
#include "sema/ident.h"
#include "sema/type.h"
#include "sema/typecheck.h"

static bool decl_is_typedef(const struct midpar_VarDecl *decl)
{
    return decl->insts.arr[0]->type.squals.is_typedef;
}

enum midsema_FuncConstexprSuitability
midsema_func_body_constexpr_suitability(const struct midpar_FuncDecl *self)
{
    self = midsema_get_func_definition(self);
    assert(self);

    if (self->quals.is_delete || self->quals.is_default)
        return MIDSEMA_FUNC_CONSTEXPR_SUITABLE;

    // FIXME: add support for static_assert and using

    bool ret_found = false;
    for (mid_isize i = 0; i < self->nodes.len; ++i) {
        const struct midpar_ASTNode *node = self->nodes.arr[i];

        if (node->type == MIDPAR_ASTNODETYPE_RETURN) {
            if (midsema_func_is_ctor(self))
                return MIDSEMA_FUNC_CONSTEXPR_RET_IN_CTOR;
            else if (ret_found)
                return MIDSEMA_FUNC_CONSTEXPR_MULTIPLE_RET;
            ret_found = true;
        } else if (node->type == MIDPAR_ASTNODETYPE_VAR_DECL) {
            if (!decl_is_typedef(&node->var_decl))
                return MIDSEMA_FUNC_CONSTEXPR_BAD_BODY;
        } else if (node->type == MIDPAR_ASTNODETYPE_EXPR_STMT) {
            if (node->expr_stmt.expr_tree)
                return MIDSEMA_FUNC_CONSTEXPR_BAD_BODY;
        } else {
            return MIDSEMA_FUNC_CONSTEXPR_BAD_BODY;
        }
    }

    return MIDSEMA_FUNC_CONSTEXPR_SUITABLE;
}

enum midsema_FuncConstexprSuitability
midsema_func_decl_constexpr_suitability(const struct midpar_FuncDecl *self)
{
    if (self->quals.is_virtual)
        return MIDSEMA_FUNC_CONSTEXPR_VIRTUAL;

    if (midsema_func_is_ctor(self)) {
        const struct midpar_ASTNode *parent = MIDPAR_GET_PARENT(self);
        assert(parent->type == MIDPAR_ASTNODETYPE_CLASS);
        if (!midsema_class_is_literal(&parent->class_))
            return MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_CTOR;
    } else if (!midsema_type_is_literal(&self->ret)) {
        return MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_RET;
    }

    for (int i = 0; i < self->params.len; ++i) {
        const struct midpar_VarDeclInst *param =
            self->params.arr[i]->insts.arr[0];
        if (!midsema_type_is_literal(&param->type))
            return MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_PARAM;
    }

    return MIDSEMA_FUNC_CONSTEXPR_SUITABLE;
}

bool midsema_func_is_method(const struct midpar_FuncDecl *self)
{
    return midpar_func_parent(self)->type == MIDSEMA_SCOPETYPE_CLASS;
}

bool midsema_func_is_ctor(const struct midpar_FuncDecl *self)
{
    return self->is_tor && !self->is_dtor;
}

bool midsema_func_is_dtor(const struct midpar_FuncDecl *self)
{
    return self->is_dtor;
}

static bool can_take_no_args(const struct midpar_FuncDecl *self)
{
    if (self->params.len == 0)
        return true;

    struct midpar_VarDeclInst **defaults =
        midpar_func_ident(self)->func_info.default_args;

    return defaults[0] != nullptr;
}

static bool can_take_one_arg(const struct midpar_FuncDecl *self)
{
    if (self->params.len == 0)
        return false;

    struct midpar_VarDeclInst **defaults =
        midpar_func_ident(self)->func_info.default_args;

    if (defaults[0])
        return true;
    // if there are multiple parameters we gotta check if all the rest of them
    // have default arguments
    return self->params.len == 1 || defaults[1];
}

bool midsema_func_is_default_ctor(const struct midpar_FuncDecl *self)
{
    if (!midsema_func_is_ctor(self))
        return false;

    return can_take_no_args(self);
}

bool midsema_func_is_copy_ctor(const struct midpar_FuncDecl *self)
{
    if (!midsema_func_is_ctor(self))
        return false;
    if (!can_take_one_arg(self))
        return false;

    const struct midpar_Class *class = midsema_get_method_class(self);

    // copy constructors have the signature
    // Class(Class &)
    // with optional cv qualifiers

    const struct midpar_Type *param = &self->params.arr[0]->insts.arr[0]->type;
    if (!midsema_type_is_class(param))
        return false;
    if (!param->lv_ref)
        return false;

    return midsema_are_identptrs_eq(&param->named, &class->ident);
}

bool midsema_func_is_move_ctor(const struct midpar_FuncDecl *self)
{
    if (!midsema_func_is_ctor(self))
        return false;
    if (!can_take_one_arg(self))
        return false;

    const struct midpar_Class *class = midsema_get_method_class(self);

    // move constructors have the signature
    // Class(Class &&)
    // with optional cv qualifiers

    const struct midpar_Type *param = &self->params.arr[0]->insts.arr[0]->type;
    if (!midsema_type_is_class(param))
        return false;
    if (!param->rv_ref)
        return false;

    return midsema_are_identptrs_eq(&param->named, &class->ident);
}

bool midsema_func_is_copy_assign(const struct midpar_FuncDecl *self)
{
    if (!midsema_func_is_method(self))
        return false;
    if (!self->is_op_overload || self->op_overload != MIDPAR_EXPRTYPE_ASSIGN)
        return false;
    if (self->params.len != 1)
        return false;

    const struct midpar_Class *class = midsema_get_method_class(self);

    // copy assignment overloads have the signature
    // <return-type> operator=(Class)
    // with optional cvref qualifiers so long as its not an rvalue ref

    const struct midpar_Type *param = &self->params.arr[0]->insts.arr[0]->type;
    if (!midsema_type_is_class(param))
        return false;
    if (param->rv_ref)
        return false;

    return midsema_are_identptrs_eq(&param->named, &class->ident);
}

bool midsema_func_is_move_assign(const struct midpar_FuncDecl *self)
{
    if (!midsema_func_is_method(self))
        return false;
    if (!self->is_op_overload || self->op_overload != MIDPAR_EXPRTYPE_ASSIGN)
        return false;
    if (self->params.len != 1)
        return false;

    const struct midpar_Class *class = midsema_get_method_class(self);

    // move assignment overloads have the signature
    // <return-type> operator=(Class &&)
    // with optional cv qualifiers

    const struct midpar_Type *param = &self->params.arr[0]->insts.arr[0]->type;
    if (!midsema_type_is_class(param))
        return false;
    if (!param->rv_ref)
        return false;

    return midsema_are_identptrs_eq(&param->named, &class->ident);
}

bool midsema_func_is_special_memb_func(const struct midpar_FuncDecl *self)
{
    return midsema_func_is_dtor(self) || midsema_func_is_default_ctor(self) ||
           midsema_func_is_copy_ctor(self) || midsema_func_is_move_ctor(self) ||
           midsema_func_is_copy_assign(self) ||
           midsema_func_is_move_assign(self);
}

bool midsema_func_takes_implicit_this(const struct midpar_FuncDecl *self)
{
    return midsema_func_is_method(self) && !midsema_func_is_ctor(self) &&
           !self->ret.squals.is_static;
}

struct midpar_Type
midsema_func_implicit_this_type(const struct midpar_FuncDecl *self)
{
    const struct midsema_Scope *parent = midpar_func_parent(self);
    return midsema_node_type(parent->node);
}

bool midsema_func_is_main(const struct midpar_FuncDecl *self)
{
    return self->param_scope->parent->type == MIDSEMA_SCOPETYPE_ROOT &&
           self->name && !strcmp(self->name, "main");
}

bool midsema_func_is_user_provided(const struct midpar_FuncDecl *self)
{
    if (MIDPAR_GET_IS_IMPLICIT(self))
        return false;

    self = midsema_get_func_definition(self);
    if (!self)
        return true;

    return !self->quals.is_default && !self->quals.is_delete;
}

struct midpar_FuncDecl *
midsema_get_func_definition(const struct midpar_FuncDecl *self)
{
    return &midpar_func_ident(self)->def->func_decl;
}

struct midpar_Class *
midsema_get_method_class(const struct midpar_FuncDecl *self)
{
    struct midsema_Scope *parent = midpar_func_parent(self);
    assert(parent->node->type == MIDPAR_ASTNODETYPE_CLASS);

    return &parent->node->class_;
}

enum midpar_ExprValueType
midsema_func_ret_val_cat(const struct midpar_FuncDecl *self)
{
    if (midsema_type_is_func(&self->ret) || midsema_type_is_fptr(&self->ret))
        return MIDPAR_EXPRVALUE_LVALUE;
    else if (self->ret.lv_ref)
        return MIDPAR_EXPRVALUE_LVALUE;
    else if (self->ret.rv_ref)
        return MIDPAR_EXPRVALUE_XVALUE;
    else
        return MIDPAR_EXPRVALUE_PRVALUE;
}
