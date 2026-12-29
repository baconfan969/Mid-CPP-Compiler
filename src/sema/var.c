#include "sema/var.h"
#include "literal.h"
#include "macros.h"
#include "parser/ast.h"
#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/type.h"
#include "sema/ident.h"
#include "sema/init_kind.h"
#include "sema/scope.h"
#include "sema/type.h"

bool midsema_var_inst_is_constexpr_inited(const struct midpar_VarDeclInst *self)
{
    if (self->init_kind == MIDSEMA_INIT_ERROR)
        return false;
    else if (self->init_kind != MIDSEMA_INIT_DEFAULT_INIT)
        return true;

    const struct midsema_Scope *scope = self->ident.parent;
    return midsema_type_is_constexpr_default_constructible(&self->type, scope);
}

bool midsema_var_is_in_nmspace_scope(const struct midpar_VarDeclInst *self)
{
    if (midsema_is_identptr_null(&self->ident))
        return false;

    const struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->parent;
    return scope->type == MIDSEMA_SCOPETYPE_ROOT ||
           scope->type == MIDSEMA_SCOPETYPE_NAMESPACE;
}

bool midsema_var_is_constexpr(const struct midpar_VarDeclInst *self)
{
    return self->type.squals.is_constexpr;
}

bool midsema_var_is_const(const struct midpar_VarDeclInst *self)
{
    return self->type.dquals.arr[0].is_const;
}

bool midsema_var_is_volatile(const struct midpar_VarDeclInst *self)
{
    return self->type.dquals.arr[0].is_volatile;
}

bool midsema_var_is_class_field(const struct midpar_VarDeclInst *self)
{
    if (midsema_is_identptr_null(&self->ident))
        return false;

    const struct midsema_Ident *ident = midsema_deref_identptr(&self->ident);
    return ident->parent->type == MIDSEMA_SCOPETYPE_CLASS;
}

struct midpar_Class *
midsema_get_field_parent(const struct midpar_VarDeclInst *self)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&self->ident);
    assert(ident->parent->type == MIDSEMA_SCOPETYPE_CLASS);
    return &ident->parent->node->class_;
}

bool midsema_var_is_func_param(const struct midpar_VarDeclInst *self)
{
    if (midsema_is_identptr_null(&self->ident))
        return false;

    const struct midsema_Ident *ident = midsema_deref_identptr(&self->ident);
    return ident->parent->type == MIDSEMA_SCOPETYPE_FUNC_PARAMS;
}

bool midsema_var_initialize(const struct midpar_VarDeclInst *self,
                            struct midlit_Value *out_val)
{
    if (midsema_is_identptr_null(&self->ident))
        return false;

    const struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->parent;

    bool success;

    switch (self->init_kind) {
    case MIDSEMA_INIT_ERROR:
        success = false;
        break;

    case MIDSEMA_INIT_DEFAULT_INIT:
        success = midsema_type_constexpr_default_init(&self->type, out_val);
        break;

    case MIDSEMA_INIT_VALUE_INIT:
    case MIDSEMA_INIT_COPY_VALUE_INIT:
        success = midsema_type_constexpr_value_init(&self->type, out_val);
        break;

    case MIDSEMA_INIT_COPY_INIT:
    case MIDSEMA_INIT_REF_COPY_INIT:
        success = midsema_type_constexpr_copy_init(&self->type, self->init.expr,
                                                   self->ctor, scope, out_val);
        break;

    case MIDSEMA_INIT_DIRECT_INIT:
    case MIDSEMA_INIT_DIRECT_LIST_INIT:
    case MIDSEMA_INIT_REF_DIRECT_INIT:
    case MIDSEMA_INIT_REF_DIRECT_LIST_INIT:
        success = midsema_type_constexpr_direct_init(
            &self->type, &MIDPAR_EXPRSPAN(self->init_list.args), self->ctor,
            scope, out_val);
        break;

    case MIDSEMA_INIT_COPY_DIRECT_LIST_INIT:
    case MIDSEMA_INIT_REF_COPY_DIRECT_LIST_INIT: {
        struct midpar_Expr *src = self->init.expr;
        struct midpar_FuncDecl *ctor = nullptr;
        struct midpar_ExprSpan args;
        if (src->type == MIDPAR_EXPRTYPE_IMPLICIT_CTOR_CALL) {
            args = MIDPAR_EXPRSPAN(src->info.args);
            ctor = &src->node->func_decl;
        } else {
            args = (struct midpar_ExprSpan){.arr = &src, .len = 1};
        }

        success = midsema_type_constexpr_direct_init(&self->type, &args, ctor,
                                                     scope, out_val);
    } break;

    case MIDSEMA_INIT_AGGREGATE_INIT:
        success = midsema_type_constexpr_aggregate_init(
            &self->type, &MIDPAR_EXPRSPAN(self->init_list.args), scope,
            out_val);
        break;

    case MIDSEMA_INIT_COPY_AGGREGATE_INIT: {
        const struct midpar_Expr *src = self->init.expr;
        assert(src->type == MIDPAR_EXPRTYPE_INIT_LIST);

        success = midsema_type_constexpr_aggregate_init(
            &self->type, &MIDPAR_EXPRSPAN(src->info.args), scope, out_val);
    } break;

    case MIDSEMA_INIT_ARRAY_INIT:
        MID_CRASH("haven't implemented initializing a var with array init yet");
        break;
    }

    if (success)
        out_val->raw_ident = self->ident;
    return success;
}

bool midsema_var_has_brace_or_equal_init(const struct midpar_VarDeclInst *self)
{
    return self->init.expr || (self->uses_init_list && self->init_list.braced);
}
