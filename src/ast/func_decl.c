#include "ast/func_decl.h"
#include "ast/ast.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/typecheck.h"

void midast_ctor_member_init_deinit(struct midast_CtorMemberInit *self)
{
    midgen_dyndeinit(&self->args);
}

void midast_func_decl_deinit(struct midast_FuncDecl *self)
{
    midgen_dyndeinit(&self->nodes);
    midgen_dyndeinit(&self->params);
    midgen_dyndeinit(&self->memb_inits);
    midast_type_deinit(&self->ret);
}

void midast_copy_ctor_memb_init(struct midast_CtorMemberInit *dest,
                                const struct midast_CtorMemberInit *src,
                                struct midsema_Scope *dest_scope,
                                struct midast_Allocators *allocs,
                                struct mid_DiagVec *diags)
{
    *dest = *src;

    dest->args = midast_copy_expr_vec(MIDAST_GET_NODE(dest), &src->args,
                                      dest_scope, allocs, diags);
}

void midast_copy_func_decl(struct midast_FuncDecl *dest,
                           const struct midast_FuncDecl *src,
                           struct midsema_Scope *dest_scope,
                           struct midast_Allocators *allocs,
                           struct mid_DiagVec *diags)
{
    // FIXME: copy ctor memb inits and use midsema_add_func_to_scope to add the
    //        dest to dest_scope

    *dest = *src;

    struct midsema_Ident ident = {
        .name = dest->name,
        .parent = dest_scope,
        .decl = MIDAST_GET_NODE(dest),
        .def = dest->has_def ? MIDAST_GET_NODE(dest) : nullptr,
        .type = MIDSEMA_IDENTTYPE_FUNC,
    };

    struct midsema_Ident *old_ident = midsema_add_ident(dest_scope, &ident);
    if (old_ident) {
        dest->ident = midsema_create_identptr(old_ident);
    } else {
        dest->ident = (struct midsema_IdentPtr){
            .parent = dest_scope,
            .idx = dest_scope->idents.len - 1,
        };
    }

    dest->ret = midast_copy_type(&src->ret);

    midgen_bumpmalloc(&allocs->scope, &dest->param_scope);
    *dest->param_scope = midsema_create_empty_scope(
        src->param_scope->type, dest_scope, MIDAST_GET_NODE(dest));

    struct midast_NodePVec params_nodes = midast_copy_node_vec(
        (struct midast_NodePVec *)&src->params, MIDAST_GET_NODE(dest),
        dest->param_scope, allocs, diags);
    dest->params = (struct midast_VarDeclPVec){.arr = (void *)params_nodes.arr,
                                               .len = params_nodes.len,
                                               .cap = params_nodes.cap};
    midsema_register_default_args(dest, diags);

    midsema_typecheck_func_decl(dest, diags);

    if (dest->has_def) {
        struct midsema_Scope *def_scope;
        midgen_bumpmalloc(&allocs->scope, &def_scope);
        *def_scope = (struct midsema_Scope){.parent = dest_scope,
                                            .node = MIDAST_GET_NODE(dest),
                                            .type = MIDSEMA_SCOPETYPE_FUNC};
        midsema_deref_identptr(&dest->ident)->func_info.def_scope = def_scope;
    }

    dest->nodes = midast_copy_node_vec(&src->nodes, MIDAST_GET_NODE(dest),
                                       dest_scope, allocs, diags);

    if (dest->has_def)
        midsema_typecheck_func_body(dest, allocs, diags);
}

struct midsema_Scope *midast_func_parent(const struct midast_FuncDecl *func)
{
    struct midsema_Scope *ret = func->param_scope->parent;
    assert(ret);
    return ret;
}

struct midsema_Ident *midast_func_ident(const struct midast_FuncDecl *func)
{
    return midsema_deref_identptr(&func->ident);
}
