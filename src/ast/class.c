#include "ast/class.h"
#include "ast/ast.h"
#include "macros.h"

void midast_class_deinit(struct midast_Class *self)
{
    midgen_dyndeinit(&self->childs);
    midgen_dyndeinit(&self->pub_childs);
    midgen_dyndeinit(&self->priv_childs);
    midgen_dyndeinit(&self->prot_childs);
    midgen_dyndeinit(&self->bases);
    midgen_dyndeinit(&self->virt_bases);
}

// takes an array of ptrs to nodes in old_nodes and transforms each ptr to the
// one at the same idx in new_nodes
static struct midast_NodePVec
transform_node_ptrs(const struct midast_NodePVec *ptrs,
                    struct midast_Node *const *old_nodes,
                    struct midast_Node *const *new_nodes, mid_isize n_nodes)
{
    struct midast_NodePVec ret = {};
    midgen_dynreserve(&ret, ptrs->len);

    for (mid_isize p_i = 0; p_i < ptrs->len; ++p_i) {
        mid_isize n_i;
        for (n_i = 0; n_i < n_nodes; ++n_i) {
            if (old_nodes[n_i] == ptrs->arr[p_i])
                break;
        }

        if (n_i == n_nodes)
            MID_CRASH("ptr not in old_nodes");

        midgen_dynpush(&ret, new_nodes[n_i]);
    }

    return ret;
}

void midast_copy_class(struct midast_Class *dest,
                       const struct midast_Class *src,
                       struct midsema_Scope *dest_scope,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
    // TODO: figure out how to implement copying base classes too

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

    if (dest->childs.len > 0) {
        struct midsema_Scope *child_scope;
        midgen_bumpmalloc(&allocs->scope, &child_scope);
        *child_scope =
            (struct midsema_Scope){.parent = midast_class_parent(dest),
                                   .node = MIDAST_GET_NODE(dest),
                                   .type = MIDSEMA_SCOPETYPE_CLASS};
        midsema_deref_identptr(&dest->ident)->class_info.def_scope =
            child_scope;

        dest->childs = midast_copy_node_vec(&src->childs, MIDAST_GET_NODE(dest),
                                            child_scope, allocs, diags);
        dest->pub_childs =
            transform_node_ptrs(&src->pub_childs, src->childs.arr,
                                dest->childs.arr, src->childs.len);
        dest->priv_childs =
            transform_node_ptrs(&src->priv_childs, src->childs.arr,
                                dest->childs.arr, src->childs.len);
        dest->prot_childs =
            transform_node_ptrs(&src->prot_childs, src->childs.arr,
                                dest->childs.arr, src->childs.len);
    }

    dest->decl_list = midast_copy_var_decl_vec(
        &src->decl_list, MIDAST_GET_NODE(dest), dest_scope, allocs, diags);
}

struct midsema_Scope *midast_class_parent(const struct midast_Class *self)
{
    return self->ident.parent;
}

struct midsema_Scope *midast_class_scope(const struct midast_Class *self)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&self->ident);
    return ident->class_info.def_scope;
}

const char *midast_class_kind_to_str(enum midast_ClassKind type)
{
    switch (type) {
    case MIDAST_CLASS_CLASS:
        return "CLASS";

    case MIDAST_CLASS_STRUCT:
        return "STRUCT";

    case MIDAST_CLASS_UNION:
        return "UNION";
    }
}

const char *midast_class_access_to_str(enum midast_ClassAccess access)
{
    switch (access) {
    case MIDAST_CLASSACCESS_PUBLIC:
        return "PUBLIC";

    case MIDAST_CLASSACCESS_PROTECTED:
        return "PROTECTED";

    case MIDAST_CLASSACCESS_PRIVATE:
        return "PRIVATE";
    }
}
