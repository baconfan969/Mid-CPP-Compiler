#include "ast/namespace.h"
#include "ast/ast.h"

void midast_namespace_deinit(struct midast_Namespace *self)
{
    midgen_dyndeinit(&self->childs);
}

void midast_copy_namespace(struct midast_Namespace *dest,
                           const struct midast_Namespace *src,
                           struct midsema_Scope *dest_scope,
                           struct midast_Allocators *allocs,
                           struct mid_DiagVec *diags)
{
    *dest = *src;

    struct midsema_Ident ident = {
        .name = dest->name,
        .parent = dest_scope,
        .decl = MIDAST_GET_NODE(dest),
        .def = MIDAST_GET_NODE(dest),
        .type = MIDSEMA_IDENTTYPE_NAMESPACE,
    };

    struct midsema_Ident *old_ident = midsema_add_ident(dest_scope, &ident);
    if (old_ident)
        dest->ident = midsema_create_identptr(old_ident);
    else
        dest->ident = midsema_identptr_to_last(dest_scope);

    midgen_bumpmalloc(&allocs->scope, &dest->scope);
    *dest->scope = midsema_create_empty_scope(src->scope->type, dest_scope,
                                              MIDAST_GET_NODE(dest));

    dest->childs = midast_copy_node_vec(&src->childs, MIDAST_GET_NODE(dest),
                                        dest->scope, allocs, diags);
}
