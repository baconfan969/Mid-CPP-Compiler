#include "ast/var_decl.h"
#include "ast/ast.h"
#include "sema/typecheck.h"

void midast_var_decl_deinit(struct midast_VarDecl *self)
{
    if (self->constexpr_val) {
        midlit_value_deinit(self->constexpr_val);
        free(self->constexpr_val);
    }

    if (self->uses_init_list)
        midgen_dyndeinit(&self->init_list.args);
    midast_type_deinit(&self->type);
}

void midast_copy_var_decl(struct midast_VarDecl *dest,
                          const struct midast_VarDecl *src,
                          struct midsema_Scope *dest_scope,
                          struct midast_Allocators *allocs,
                          struct mid_DiagVec *diags)
{
    *dest = *src;

    dest->type = midast_copy_type(&src->type);

    if (src->uses_init_list) {
        dest->init_list = src->init_list;
        dest->init_list.args =
            midast_copy_expr_vec(MIDAST_GET_NODE(dest), &src->init_list.args,
                                 dest_scope, allocs, diags);
    } else {
        if (src->init.expr) {
            dest->init.expr =
                midast_create_expr_node(MIDAST_GET_NODE(dest), nullptr, allocs);
            midast_copy_expr(dest->init.expr, src->init.expr, dest_scope,
                             allocs, diags);
        }
    }

    assert(!midsema_add_var_to_scope(dest, dest_scope));
    midsema_typecheck_var_decl(dest, dest_scope, allocs, diags);
}

struct midast_VarDeclPVec midast_copy_var_decl_vec(
    const struct midast_VarDeclPVec *src, struct midast_Node *dest_parent,
    struct midsema_Scope *dest_scope, struct midast_Allocators *allocs,
    struct mid_DiagVec *diags)
{
    struct midast_NodePVec src_nodes = {
        .arr = (struct midast_Node **)src->arr,
        .len = src->len,
        .cap = src->cap,
    };

    struct midast_NodePVec dest_nodes = midast_copy_node_vec(
        &src_nodes, dest_parent, dest_scope, allocs, diags);

    return (struct midast_VarDeclPVec){
        .arr = (struct midast_VarDecl **)dest_nodes.arr,
        .len = dest_nodes.len,
        .cap = dest_nodes.cap,
    };
}
