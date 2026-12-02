#include "sema/var.h"
#include "parser/ast.h"
#include "parser/func_decl.h"
#include "sema/type.h"

bool midsema_var_inst_is_inited(const struct midpar_VarDeclInst *self)
{
    if (self->has_ctor || self->init.expr)
        return true;

    return midsema_type_is_default_constructible(&self->type);
}

bool midsema_var_inst_is_constexpr_inited(const struct midpar_VarDeclInst *self)
{
    if (self->has_ctor)
        return self->ctor.ctor->quals.is_constexpr;

    if (self->init.expr)
        return self->init.expr->constant;

    return midsema_type_is_constexpr_default_constructible(&self->type);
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
