#include "ast/expr.h"
#include "ast/allocator.h"
#include "ast/ast.h"
#include "macros.h"
#include "sema/expr.h"
#include "sema/typecheck.h"

struct midast_Expr *midast_create_expr_node(struct midast_Node *parent,
                                            const struct midlex_Token *tok,
                                            struct midast_Allocators *allocs)
{
    struct midast_Node *node;
    midgen_bumpmalloc(&allocs->ast, &node);
    *node = (struct midast_Node){
        .parent = parent, .start = tok, .kind = MIDAST_NODE_EXPR};

    return &node->expr;
}

static void deinit_lambda(struct midast_ExprLambda *lambda)
{
    midgen_dyndeinit(&lambda->body);
    midgen_dyndeinit(&lambda->params);
    midgen_dyndeinit(&lambda->ret_stmts);
    midgen_dyndeinit(&lambda->captures);
    midgen_dyndeinit(&lambda->implicit_caps);
    midast_type_deinit(&lambda->this_type);
    midast_type_deinit(&lambda->ret);
}

void midast_expr_deinit(struct midast_Expr *expr)
{
    if (expr->kind == MIDAST_EXPR_FUNC_CALL)
        midgen_dyndeinit(&expr->info.call.args);
    else if (expr->kind == MIDAST_EXPR_LAMBDA)
        deinit_lambda(&expr->info.lambda);
    else if (midsema_expr_uses_args(expr->kind))
        midgen_dyndeinit(&expr->info.args);

    midlit_value_deinit(&expr->info.val);
    midast_type_deinit(&expr->ret);
}

static struct midast_Expr *alloc_expr_node(struct midast_Allocators *allocs)
{
    struct midast_Node *node;
    midgen_bumpmalloc(&allocs->ast, &node);
    return &node->expr;
}

struct midast_ExprPVec midast_copy_expr_vec(struct midast_Node *dest_parent,
                                            const struct midast_ExprPVec *src,
                                            struct midsema_Scope *dest_scope,
                                            struct midast_Allocators *allocs,
                                            struct mid_DiagVec *diags)
{
    struct midast_ExprPVec dest = {};
    midgen_dynreserve(&dest, src->len);

    for (mid_isize i = 0; i < src->len; ++i) {
        struct midast_Expr *expr =
            midast_create_expr_node(dest_parent, nullptr, allocs);
        midast_copy_node(MIDAST_GET_NODE(expr), MIDAST_GET_NODE(src->arr[i]),
                         dest_parent, dest_scope, allocs, diags);

        midgen_dynpush(&dest, expr);
    }

    return dest;
}

static void copy_lambda_captures(struct midast_ExprLambda *dest,
                                 const struct midast_ExprLambda *src,
                                 struct midsema_Scope *dest_scope,
                                 struct midast_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    struct midast_NodePVec src_param_nodes = {
        .arr = (struct midast_Node **)src->captures.arr,
        .len = src->captures.len,
        .cap = src->captures.cap,
    };

    struct midast_NodePVec param_nodes = midast_copy_node_vec(
        &src_param_nodes, MIDAST_GET_NODE(dest), dest_scope, allocs, diags);

    dest->captures = (struct midast_LambdaCapturePVec){
        .arr = (struct midast_LambdaCapture **)param_nodes.arr,
        .len = src->captures.len,
        .cap = src->captures.cap,
    };
}

static void copy_lambda(struct midast_ExprLambda *dest,
                        const struct midast_ExprLambda *src,
                        struct midsema_Scope *dest_scope,
                        struct midast_Allocators *allocs,
                        struct mid_DiagVec *diags)
{
    *dest = *src;

    dest->captures = (struct midast_LambdaCapturePVec){};
    dest->implicit_caps = (struct midsema_IdentPtrVec){};
    dest->ret_stmts = (struct midast_ReturnPVec){};

    dest->param_scope =
        midsema_create_scope(dest_scope, MIDAST_GET_NODE(dest), allocs,
                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);
    dest->body_scope =
        midsema_create_scope(dest_scope, MIDAST_GET_NODE(dest), allocs,
                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);
    midgen_dynpush(&dest_scope->childs, dest->param_scope);
    midgen_dynpush(&dest_scope->childs, dest->body_scope);

    dest->ret = midast_copy_type(&src->ret);
    dest->this_type = midast_copy_type(&src->this_type);

    copy_lambda_captures(dest, src, dest_scope, allocs, diags);

    struct midast_NodePVec param_nodes = midast_copy_node_vec(
        (struct midast_NodePVec *)&src->params, MIDAST_GET_PARENT(dest),
        dest->param_scope, allocs, diags);
    dest->params = (struct midast_VarDeclPVec){
        .arr = (struct midast_VarDecl **)param_nodes.arr,
        .len = param_nodes.len,
        .cap = param_nodes.cap};

    dest->body = midast_copy_node_vec(&src->body, MIDAST_GET_NODE(dest),
                                      dest->body_scope, allocs, diags);
}

void midast_copy_expr(struct midast_Expr *dest, const struct midast_Expr *src,
                      struct midsema_Scope *dest_scope,
                      struct midast_Allocators *allocs,
                      struct mid_DiagVec *diags)
{
    *dest = *src;
    MIDAST_GET_START(dest) = MIDAST_GET_START(src);
    dest->ret = midast_copy_type(&src->ret);

    struct midast_Node *dest_node = MIDAST_GET_NODE(dest);

    if (midsema_is_unaryop(src->kind)) {
        dest->info.child = alloc_expr_node(allocs);
        midast_copy_node(MIDAST_GET_NODE(dest->info.child),
                         MIDAST_GET_NODE(src->info.child), dest_node,
                         dest_scope, allocs, diags);
    } else if (midsema_is_binop(src->kind)) {
        dest->info.bin.lhs = alloc_expr_node(allocs);
        dest->info.bin.rhs = alloc_expr_node(allocs);
        midast_copy_node(MIDAST_GET_NODE(dest->info.bin.lhs),
                         MIDAST_GET_NODE(src->info.bin.lhs), dest_node,
                         dest_scope, allocs, diags);
        midast_copy_node(MIDAST_GET_NODE(dest->info.bin.rhs),
                         MIDAST_GET_NODE(src->info.bin.rhs), dest_node,
                         dest_scope, allocs, diags);
    } else if (midsema_is_ternaryop(src->kind)) {
        for (int i = 0; i < MID_SARRLEN(src->info.tri.args); ++i) {
            dest->info.tri.args[i] = alloc_expr_node(allocs);
            midast_copy_node(MIDAST_GET_NODE(dest->info.tri.args[i]),
                             MIDAST_GET_NODE(src->info.tri.args[i]), dest_node,
                             dest_scope, allocs, diags);
        }
    } else if (midsema_expr_uses_args(src->kind)) {
        dest->info.args = midast_copy_expr_vec(dest_node, &src->info.args,
                                               dest_scope, allocs, diags);
    } else if (src->kind == MIDAST_EXPR_FUNC_CALL) {
        dest->info.call.callee = alloc_expr_node(allocs);
        midast_copy_node(MIDAST_GET_NODE(dest->info.call.callee),
                         MIDAST_GET_NODE(src->info.call.callee), dest_node,
                         dest_scope, allocs, diags);
        dest->info.call.args = midast_copy_expr_vec(
            dest_node, &src->info.call.args, dest_scope, allocs, diags);
    } else if (src->kind == MIDAST_EXPR_LAMBDA) {
        copy_lambda(&dest->info.lambda, &src->info.lambda, dest_scope, allocs,
                    diags);
    } else if (midsema_expr_uses_val(src->kind)) {
        dest->info.val = midlit_copy_value(&src->info.val);
    }

    midsema_typecheck_expr(dest, dest_scope, allocs, diags);
}

void midast_copy_lambda_capture(struct midast_LambdaCapture *dest,
                                const struct midast_LambdaCapture *src)
{
    *dest = *src;
    dest->ident = (struct midsema_IdentPtr){};
}

void midast_copy_expr_stmt(struct midast_ExprStmt *dest,
                           const struct midast_ExprStmt *src,
                           struct midsema_Scope *dest_scope,
                           struct midast_Allocators *allocs,
                           struct mid_DiagVec *diags)
{
    *dest = *src;

    if (src->expr_tree) {
        dest->expr_tree = alloc_expr_node(allocs);
        midast_copy_expr(dest->expr_tree, src->expr_tree, dest_scope, allocs,
                         diags);
    }
}

const char *midast_expr_value_cat_to_str(enum midast_ExprValueCat val_cat)
{
    switch (val_cat) {
    case MIDAST_EXPRVALUE_PRVALUE:
        return "PRVALUE";

    case MIDAST_EXPRVALUE_LVALUE:
        return "LVALUE";

    case MIDAST_EXPRVALUE_XVALUE:
        return "XVALUE";
    }
}

const char *
midast_lambda_capture_default_to_str(enum midast_LambdaCaptureDefault type)
{
    switch (type) {
    case MIDAST_LAMBDA_CAPTURE_DEFAULT_NONE:
        return "NONE";

    case MIDAST_LAMBDA_CAPTURE_DEFAULT_BY_VALUE:
        return "BY_VALUE";

    case MIDAST_LAMBDA_CAPTURE_DEFAULT_BY_REF:
        return "BY_REFERENCE";
    }
}
