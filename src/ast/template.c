#include "ast/template.h"
#include "ast/ast.h"

struct midast_TmpltArg midast_copy_tmplt_arg(struct midast_TmpltArg *src)
{
    struct midast_TmpltArg ret = {.kind = src->kind};

    switch (src->kind) {
    case MIDAST_TMPLTARG_NONTYPE:
        // FIXME: implement this
        // ret.non_type = midpar_copy_expr(&src->non_type);
        break;

    case MIDAST_TMPLTARG_TYPE:
        ret.type = midast_copy_type(&src->type);
        break;

    case MIDAST_TMPLTARG_TMPLT:
        ret.tmplt = src->tmplt;
        break;
    }

    return ret;
}

struct midast_TmpltArgVec
midast_copy_tmplt_argvec(const struct midast_TmpltArgVec *src)
{
    struct midast_TmpltArgVec ret = {};
    midgen_dynreserve(&ret, src->len);

    for (mid_isize i = 0; i < src->len; ++i) {
        midgen_dynpush(&ret, midast_copy_tmplt_arg(&src->arr[i]));
    }

    return ret;
}

void midast_tmplt_inst_deinit(struct midast_TmpltInst *self)
{
    midgen_dyndeinit(&self->args, midast_tmplt_arg_deinit);
}

void midast_tmplt_deinit(struct midast_Tmplt *self)
{
    midgen_dyndeinit(&self->insts, midast_tmplt_inst_deinit);
    midgen_dyndeinit(&self->params);
}

static struct midsema_Scope *
get_tmplt_scope(const struct midast_TmpltParam *param)
{
    return MIDAST_GET_PARENT(param)->tmplt.scope;
}

static void set_ident_idx(struct midast_TmpltParam *param, mid_isize ident_idx)
{
    switch (param->kind) {
    case MIDAST_TMPLTPARAM_NONTYPE:
        param->non_type.ident_idx = ident_idx;
        break;

    case MIDAST_TMPLTPARAM_TYPE:
        param->type.ident_idx = ident_idx;
        break;

    case MIDAST_TMPLTPARAM_TMPLT:
        param->tmplt.ident_idx = ident_idx;
        break;
    }
}
static const struct midsema_Ident *
tmplt_param_ident(const struct midast_TmpltParam *param)
{
    auto scope = get_tmplt_scope(param);

    mid_isize idx;
    switch (param->kind) {
    case MIDAST_TMPLTPARAM_NONTYPE:
        idx = param->non_type.ident_idx;
        break;

    case MIDAST_TMPLTPARAM_TYPE:
        idx = param->type.ident_idx;
        break;

    case MIDAST_TMPLTPARAM_TMPLT:
        idx = param->tmplt.ident_idx;
        break;
    }

    return &scope->idents.arr[idx];
}

void midast_copy_tmplt(struct midast_Tmplt *dest,
                       const struct midast_Tmplt *src,
                       struct midsema_Scope *dest_scope,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
    *dest = *src;

    midgen_bumpmalloc(&allocs->scope, &dest->scope);
    *dest->scope = midsema_create_empty_scope(
        MIDSEMA_SCOPETYPE_TEMPLATE, dest_scope, MIDAST_GET_NODE(dest));

    struct midast_NodePVec params_nodes =
        midast_copy_node_vec((const struct midast_NodePVec *)&src->params,
                             MIDAST_GET_NODE(dest), dest->scope, allocs, diags);
    dest->params =
        (struct midast_TmpltParamPVec){.arr = (void *)params_nodes.arr,
                                       .len = params_nodes.len,
                                       .cap = params_nodes.cap};

    midgen_bumpmalloc(&allocs->ast, &dest->child);
    midast_copy_node(dest->child, src->child, MIDAST_GET_NODE(dest),
                     dest->scope, allocs, diags);
}

static void copy_tmplt_nontype_param(struct midast_TmpltNonTypeParam *dest,
                                     const struct midast_TmpltNonTypeParam *src,
                                     struct midsema_Scope *dest_scope,
                                     struct midast_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    auto ident_idx = dest->ident_idx;
    *dest = *src;
    dest->ident_idx = ident_idx;

    dest->type = midast_copy_type(&src->type);

    if (src->def_arg) {
        dest->def_arg = midast_create_expr_node(
            MIDAST_GET_NODE(dest), MIDAST_GET_START(src->def_arg), allocs);
        midast_copy_expr(dest->def_arg, src->def_arg, dest_scope, allocs,
                         diags);
    }
}

static void copy_tmplt_type_param(struct midast_TmpltTypeParam *dest,
                                  const struct midast_TmpltTypeParam *src)
{
    if (src->def_arg) {
        dest->def_arg = mid_malloc(sizeof(*dest->def_arg));
        *dest->def_arg = midast_copy_type(src->def_arg);
    }
}

static void copy_tmplt_tmplt_param(struct midast_TmpltTmpltParam *dest,
                                   const struct midast_TmpltTmpltParam *src,
                                   struct midast_Allocators *allocs,
                                   struct mid_DiagVec *diags)
{
    midgen_bumpmalloc(&allocs->ast, (void **)&dest->tmplt);
    midast_copy_node(MIDAST_GET_NODE(dest->tmplt), MIDAST_GET_NODE(src->tmplt),
                     (struct midast_Node *)dest,
                     get_tmplt_scope((const struct midast_TmpltParam *)src),
                     allocs, diags);
}

void midast_copy_tmplt_param(struct midast_TmpltParam *dest,
                             const struct midast_TmpltParam *src,
                             struct midsema_Scope *dest_scope,
                             struct midast_Allocators *allocs,
                             struct mid_DiagVec *diags)
{
    *dest = *src;

    auto scope = get_tmplt_scope(dest);
    auto old_ident =
        midsema_add_ident_copy(scope, tmplt_param_ident(src), false, allocs);
    if (old_ident)
        set_ident_idx(dest, old_ident - scope->idents.arr);
    else
        set_ident_idx(dest, scope->idents.len - 1);

    switch (dest->kind) {
    case MIDAST_TMPLTPARAM_NONTYPE:
        copy_tmplt_nontype_param(&dest->non_type, &src->non_type, dest_scope,
                                 allocs, diags);
        break;

    case MIDAST_TMPLTPARAM_TYPE:
        copy_tmplt_type_param(&dest->type, &src->type);
        break;

    case MIDAST_TMPLTPARAM_TMPLT:
        copy_tmplt_tmplt_param(&dest->tmplt, &src->tmplt, allocs, diags);
        break;
    }
}

void midast_tmplt_non_type_param_deinit(struct midast_TmpltNonTypeParam *self)
{
    midast_type_deinit(&self->type);
}

void midast_tmplt_type_param_deinit(struct midast_TmpltTypeParam *self)
{
    if (self->def_arg) {
        midast_type_deinit(self->def_arg);
        free(self->def_arg);
    }
}

void midast_tmplt_tmplt_param_deinit(struct midast_TmpltTmpltParam *self)
{
    (void)self;
}

void midast_tmplt_param_deinit(struct midast_TmpltParam *self)
{
    switch (self->kind) {
    case MIDAST_TMPLTPARAM_NONTYPE:
        midast_tmplt_non_type_param_deinit(&self->non_type);
        break;

    case MIDAST_TMPLTPARAM_TYPE:
        midast_tmplt_type_param_deinit(&self->type);
        break;

    case MIDAST_TMPLTPARAM_TMPLT:
        midast_tmplt_tmplt_param_deinit(&self->tmplt);
        break;
    }
}

void midast_tmplt_arg_deinit(struct midast_TmpltArg *self)
{
    switch (self->kind) {
    case MIDAST_TMPLTARG_NONTYPE:
        midast_expr_deinit(&self->non_type);
        break;

    case MIDAST_TMPLTARG_TYPE:
        midast_type_deinit(&self->type);
        break;

    case MIDAST_TMPLTARG_TMPLT:
        break;
    }
}
