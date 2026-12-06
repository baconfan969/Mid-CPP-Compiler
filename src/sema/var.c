#include "sema/var.h"
#include "macros.h"
#include "parser/ast.h"
#include "parser/func_decl.h"
#include "parser/type.h"
#include "sema/scope.h"
#include "sema/type.h"

bool midsema_var_inst_is_inited(const struct midpar_VarDeclInst *self)
{
    if (self->uses_init_list || self->init.expr)
        return true;

    const struct midsema_Scope *scope = self->ident.parent;
    return midsema_type_is_default_constructible(&self->type, scope);
}

bool midsema_var_inst_is_constexpr_inited(const struct midpar_VarDeclInst *self)
{
    if (self->uses_init_list) {
        if (!self->ctor)
            return false;
        return self->ctor->quals.is_constexpr;
    }

    if (self->init.expr)
        return self->init.expr->constant;

    const struct midsema_Scope *scope = self->ident.parent;
    return midsema_type_is_constexpr_default_constructible(&self->type, scope);
}

bool midsema_var_has_static_storage(const struct midpar_VarDeclInst *self)
{
    if (self->type.squals.is_static)
        return true;

    const struct midpar_ASTNode *node = MIDPAR_GET_NODE(self);
    assert(node->parent->type == MIDPAR_ASTNODETYPE_VAR_DECL);

    const struct midpar_ASTNode *nmspace = node->parent->parent;
    return nmspace->type == MIDPAR_ASTNODETYPE_ROOT ||
           nmspace->type == MIDPAR_ASTNODETYPE_NAMESPACE;
}

bool midsema_var_is_constexpr(const struct midpar_VarDeclInst *self)
{
    if (self->type.squals.is_constexpr)
        return true;

    // only const non-volatile integral or enum types are eligible for implicit
    // constexpr.
    if (midsema_n_indir(&self->type) != 0)
        return false;
    else if (!self->type.dquals.arr[0].is_const)
        return false;
    else if (self->type.dquals.arr[0].is_volatile)
        return false;
    else if (!midsema_type_is_integral(&self->type) &&
             self->type.spec != MIDPAR_TYPESPEC_ENUM)
        return false;

    // TODO: add checking whether the constructor is constexpr
    if (self->uses_init_list) {
        MID_CRASH(
            "evaluating whether a constructor is constexpr not supported yet");
    } else if (self->init.expr) {
        return self->init.expr->constant;
    } else {
        const struct midsema_Scope *scope = self->ident.parent;
        return midsema_type_is_constexpr_default_constructible(&self->type,
                                                               scope);
    }
}

bool midsema_var_is_const(const struct midpar_VarDeclInst *self)
{
    return self->type.dquals.arr[0].is_const;
}

bool midsema_var_is_volatile(const struct midpar_VarDeclInst *self)
{
    return self->type.dquals.arr[0].is_volatile;
}
