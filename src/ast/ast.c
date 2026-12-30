#include "ast/ast.h"
#include "ast/allocator.h"
#include "diag.h"
#include "generics/dynarray.h"

void midast_node_deinit(struct midast_Node *self)
{
    switch (self->kind) {
    case MIDAST_NODE_ROOT:
        midgen_dyndeinit(&self->root);
        break;

    case MIDAST_NODE_EXPR:
        midast_expr_deinit(&self->expr);
        break;

    case MIDAST_NODE_EXPR_STMT:
        break;

    case MIDAST_NODE_LAMBDA_CAPTURE:
        break;

    case MIDAST_NODE_VAR_DECL:
        midast_var_decl_deinit(&self->var_decl);
        break;

    case MIDAST_NODE_FUNC_DECL:
        midast_func_decl_deinit(&self->func_decl);
        break;

    case MIDAST_NODE_CTOR_MEMB_INIT:
        midast_ctor_member_init_deinit(&self->memb_init);
        break;

    case MIDAST_NODE_ENUM:
        midast_enum_deinit(&self->enum_);
        break;

    case MIDAST_NODE_CLASS:
        midast_class_deinit(&self->class_);
        break;

    case MIDAST_NODE_NAMESPACE:
        midast_namespace_deinit(&self->nmspace);
        break;

    case MIDAST_NODE_RETURN:
        break;

    case MIDAST_NODE_TMPLT:
        midast_tmplt_deinit(&self->tmplt);
        break;

    case MIDAST_NODE_TMPLT_PARAM:
        midast_tmplt_param_deinit(&self->tmplt_param);
        break;
    }
}

void midast_copy_node(struct midast_Node *dest, const struct midast_Node *src,
                      struct midast_Node *dest_parent,
                      struct midsema_Scope *dest_scope,
                      struct midast_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    if (src->err) {
        *dest = (struct midast_Node){.err = true};
        return;
    }

    *dest = *src;
    dest->parent = dest_parent;

    switch (src->kind) {
    case MIDAST_NODE_ROOT:
        dest->root =
            midast_copy_node_vec(&src->root, dest, dest_scope, allocs, diags);
        break;

    case MIDAST_NODE_EXPR:
        midast_copy_expr(&dest->expr, &src->expr, dest_scope, allocs, diags);
        break;

    case MIDAST_NODE_EXPR_STMT:
        midast_copy_expr_stmt(&dest->expr_stmt, &src->expr_stmt, dest_scope,
                              allocs, diags);
        break;

    case MIDAST_NODE_LAMBDA_CAPTURE:
        midast_copy_lambda_capture(&dest->lambda_capture, &src->lambda_capture);
        break;

    case MIDAST_NODE_VAR_DECL:
        midast_copy_var_decl(&dest->var_decl, &src->var_decl, dest_scope,
                             allocs, diags);
        break;

    case MIDAST_NODE_FUNC_DECL:
        midast_copy_func_decl(&dest->func_decl, &src->func_decl, dest_scope,
                              allocs, diags);
        break;

    case MIDAST_NODE_CTOR_MEMB_INIT:
        midast_copy_ctor_memb_init(&dest->memb_init, &src->memb_init,
                                   dest_scope, allocs, diags);
        break;

    case MIDAST_NODE_CLASS:
        midast_copy_class(&dest->class_, &src->class_, dest_scope, allocs,
                          diags);
        break;

    case MIDAST_NODE_ENUM:
        midast_copy_enum(&dest->enum_, &src->enum_, dest_scope, allocs, diags);
        break;

    case MIDAST_NODE_NAMESPACE:
        midast_copy_namespace(&dest->nmspace, &src->nmspace, dest_scope, allocs,
                              diags);
        break;

    case MIDAST_NODE_RETURN:
        midast_copy_return(&dest->ret, &src->ret, dest_scope, allocs, diags);
        break;

    case MIDAST_NODE_TMPLT:
        midast_copy_tmplt(&dest->tmplt, &src->tmplt, dest_scope, allocs, diags);
        break;

    case MIDAST_NODE_TMPLT_PARAM:
        midast_copy_tmplt_param(&dest->tmplt_param, &src->tmplt_param,
                                dest_scope, allocs, diags);
        break;
    }
}

void midast_ast_deinit(struct midast_AST *ast)
{
    midgen_dyndeinit(&ast->diags, middiag_deinit);
    midast_allocators_deinit(&ast->allocs);
}

bool midast_node_is_templated(const struct midast_Node *self)
{
    return self->parent && self->parent->kind == MIDAST_NODE_TMPLT;
}

const char *midast_node_kind_to_str(enum midast_NodeKind kind)
{
    switch (kind) {
    case MIDAST_NODE_ROOT:
        return "ROOT";

    case MIDAST_NODE_EXPR:
        return "EXPR";

    case MIDAST_NODE_EXPR_STMT:
        return "EXPR_STMT";

    case MIDAST_NODE_LAMBDA_CAPTURE:
        return "LAMBDA_CAPTURE";

    case MIDAST_NODE_VAR_DECL:
        return "VAR_DECL";

    case MIDAST_NODE_FUNC_DECL:
        return "FUNC_DECL";

    case MIDAST_NODE_CTOR_MEMB_INIT:
        return "CTOR_MEMB_INIT";

    case MIDAST_NODE_CLASS:
        return "CLASS";

    case MIDAST_NODE_ENUM:
        return "ENUM";

    case MIDAST_NODE_NAMESPACE:
        return "NAMESPACE";

    case MIDAST_NODE_RETURN:
        return "RETURN";

    case MIDAST_NODE_TMPLT:
        return "TMPLT";

    case MIDAST_NODE_TMPLT_PARAM:
        return "TMPLT_PARAM";
    }
}
