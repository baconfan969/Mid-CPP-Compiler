#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/expr_kind.h"
#include "ast/expr_vec.h"
#include "ast/return.h"
#include "ast/type.h"
#include "sema/ident.h"
#include "sema/type_conv.h"

#ifdef __cplusplus
extern "C" {
#endif

enum midast_ExprValueCat {
    MIDAST_EXPRVALUE_LVALUE,
    MIDAST_EXPRVALUE_XVALUE,
    MIDAST_EXPRVALUE_PRVALUE,
};

const char *midast_expr_value_cat_to_str(enum midast_ExprValueCat cat);

struct midast_ExprBinary {
    struct midast_Expr *lhs, *rhs;
};

struct midast_ExprTernary {
    struct midast_Expr *args[3];
};

struct midast_ExprCall {
    struct midast_Expr *callee;
    struct midast_ExprPVec args;
};

struct midast_LambdaCapture {
    struct midsema_IdentPtr ident; // used if is_this is false
    const char *name;              // NULL if is_this is true
    bool is_this;                  // does the lambda capture refer to "this"
    bool by_ref;
};
midgen_dynarray_struct_named(midast_LambdaCapturePVec,
                             struct midast_LambdaCapture *);

void midast_copy_lambda_capture(struct midast_LambdaCapture *dest,
                                const struct midast_LambdaCapture *src);

enum midast_LambdaCaptureDefault {
    MIDAST_LAMBDA_CAPTURE_DEFAULT_NONE,
    MIDAST_LAMBDA_CAPTURE_DEFAULT_BY_VALUE,
    MIDAST_LAMBDA_CAPTURE_DEFAULT_BY_REF,
};

const char *
midast_lambda_capture_default_to_str(enum midast_LambdaCaptureDefault type);

struct midast_ExprLambda {
    struct midast_Type ret;

    struct midast_Type this_type; // used if "this" was captured, holds the
                                  // captured type of "this"

    struct midast_LambdaCapturePVec captures;
    struct midsema_IdentPtrVec implicit_caps; // every identifier that's been
                                              // implicitly captured.

    struct midast_VarDeclPVec params;
    struct midast_NodePVec body;
    struct midast_ReturnPVec ret_stmts; // every return statement in the lambda
    struct midsema_Scope *param_scope;
    struct midsema_Scope *body_scope;

    struct midast_Class *closure;

    enum midast_LambdaCaptureDefault cap_default;

    bool variadic;
    bool explicit_ret_type;   // was the return type explicitly provided
    bool implicitly_cap_this; // was "this" implicitly captured
};

struct midast_Expr {
    union {
        struct midast_Expr *child; // used by unary ops
        struct midast_ExprBinary bin;
        struct midast_ExprTernary tri;
        struct midast_ExprCall call;
        struct midast_ExprLambda lambda;
        struct midast_ExprPVec args; // arguments to operator expressions.
                                     // NOTE: func decls hold the lhs of the
                                     //       call expr as the first arg,
                                     //       followed by the call arguments
        struct midlit_Value
            val; // NOTE: STR LITS ARE NON-OWNING! LIFETIME IS MANAGED BY THE
                 //       STR_LITS TABLE
        const char *ident;

        struct midast_Node *extra_node; // used if an expr neeeds to
                                        // reference another node.
                                        // see individual entries in the
                                        // expr type enum for usage.
    } info;

    struct midsema_IdentPtr scope_res_ident; // used by scope resolutions,
                                             // points to the resolved
                                             // identifier. for functions,
                                             // any existing overload is pointed
                                             // to.

    struct midast_Node *node; // some expressions may have nodes
                              // associated with them:
                              //
                              // function calls reference the func
                              // being called if it is known at comp time.
                              //
                              // functional casts reference the constructor
                              // being called if it is user defined.
                              //
                              // overloaded operators reference the
                              // function holding the overload.
    struct midast_Type ret;
    enum midast_ExprKind kind;
    enum midast_ExprValueCat val_cat;
    enum midsema_TypeConvRank conv_rank; // used by type conversions
    bool uses_list_init; // used by functional casts, is this a direct list
                         // initialization or a direct initialization
    bool overloaded;     // did this expression get overloaded by an operator
                         // overload
    bool typechecked;    // has this expr been typechecked yet
    bool constant;       // can be evaluated at compile time
};

void midast_expr_deinit(struct midast_Expr *expr);
// also copies the start field of the exprs' AST nodes.
void midast_copy_expr(struct midast_Expr *dest, const struct midast_Expr *src,
                      struct midsema_Scope *dest_scope,
                      struct midast_Allocators *allocs,
                      struct mid_DiagVec *diags);
struct midast_ExprPVec midast_copy_expr_vec(struct midast_Node *dest_parent,
                                            const struct midast_ExprPVec *src,
                                            struct midsema_Scope *dest_scope,
                                            struct midast_Allocators *allocs,
                                            struct mid_DiagVec *diags);
struct midast_Expr *midast_create_expr_node(struct midast_Node *parent,
                                            const struct midlex_Token *tok,
                                            struct midast_Allocators *allocs);

struct midast_ExprStmt {
    struct midast_Expr *expr_tree; // NULL for null expressions
};

void midast_copy_expr_stmt(struct midast_ExprStmt *dest,
                           const struct midast_ExprStmt *src,
                           struct midsema_Scope *dest_scope,
                           struct midast_Allocators *allocs,
                           struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
