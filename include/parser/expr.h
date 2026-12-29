#pragma once

#include "diag.h"
#include "expr_type.h"
#include "ints.h"
#include "lexer/token.h"
#include "literal.h"
#include "parser/allocator.h"
#include "parser/astvec.h"
#include "parser/expr_vec.h"
#include "parser/return.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/ident.h"
#include "sema/type_conv.h"

#ifdef __cplusplus
extern "C" {
#endif

enum midpar_ExprValueType {
    MIDPAR_EXPRVALUE_LVALUE,
    MIDPAR_EXPRVALUE_PRVALUE,
    MIDPAR_EXPRVALUE_XVALUE,
};

const char *midpar_expr_value_type_to_str(enum midpar_ExprValueType val_cat);

// children of a binary expression
struct midpar_ExprBinary {
    struct midpar_Expr *lhs, *rhs;
};

// children of a ternary expression
struct midpar_ExprTernary {
    struct midpar_Expr *args[3];
};

// children of a call expression
struct midpar_ExprCall {
    struct midpar_Expr *callee;
    struct midpar_ExprPVec args;
};

struct midpar_LambdaCapture {
    struct midsema_IdentPtr ident; // used if is_this is false
    const char *name;              // NULL if is_this is true
    bool is_this;                  // does the lambda capture refer to "this"
    bool by_ref;
};

midgen_dynarray_struct_named(midpar_LambdaCapturePVec,
                             struct midpar_LambdaCapture *);

void midpar_copy_lambda_capture(struct midpar_LambdaCapture *dest,
                                const struct midpar_LambdaCapture *src);

enum midpar_LambdaCaptureDefault {
    MIDPAR_LAMBDA_CAPTURE_DEFAULT_NONE,
    MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_VALUE,
    MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_REF,
};

const char *
midpar_lambda_capture_default_to_str(enum midpar_LambdaCaptureDefault type);

// expr info for lambda expressions
struct midpar_ExprLambda {
    struct midpar_Type ret;

    struct midpar_Type this_type; // used if "this" was captured, holds the
                                  // captured type of "this"

    struct midpar_LambdaCapturePVec captures;
    struct midsema_IdentPtrVec implicit_caps; // every identifier that's been
                                              // implicitly captured.

    struct midpar_VarDeclInstPVec params;
    struct midpar_ASTNodePVec body;
    struct midpar_ReturnPVec ret_stmts; // every return statement in the lambda
    struct midsema_Scope *param_scope;
    struct midsema_Scope *body_scope;

    struct midpar_Class *closure;

    enum midpar_LambdaCaptureDefault cap_default;

    bool variadic;
    bool explicit_ret_type;   // was the return type explicitly provided
    bool implicitly_cap_this; // was "this" implicitly captured
};

struct midpar_Expr {
    union {
        struct midpar_Expr *child; // used by unary ops
        struct midpar_ExprBinary bin;
        struct midpar_ExprTernary tri;
        struct midpar_ExprCall call;
        struct midpar_ExprLambda lambda;
        struct midpar_ExprPVec args; // arguments to operator expressions.
                                     // NOTE: func decls hold the lhs of the
                                     //       call expr as the first arg,
                                     //       followed by the call arguments
        struct midlit_Value
            val; // NOTE: STR LITS ARE NON-OWNING! LIFETIME IS MANAGED BY THE
                 //       STR_LITS TABLE
        const char *ident;

        struct midpar_ASTNode *extra_node; // used if an expr neeeds to
                                           // reference another node.
                                           // see individual entries in the
                                           // expr type enum for usage.
    } info;

    struct midsema_IdentPtr scope_res_ident; // used by scope resolutions,
                                             // points to the resolved
                                             // identifier. for functions,
                                             // any existing overload is pointed
                                             // to.

    struct midpar_ASTNode *node; // some expressions may have nodes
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
    struct midpar_Type ret;
    enum midpar_ExprType type;
    enum midpar_ExprValueType valtype;
    enum midsema_TypeConvRank conv_rank; // used by type conversions
    bool uses_list_init; // used by functional casts, is this a direct list
                         // initialization or a direct initialization
    bool overloaded;     // did this expression get overloaded by an operator
                         // overload
    bool typechecked;    // has this expr been typechecked yet
    bool constant;       // can be evaluated at compile time
};

void midpar_expr_deinit(struct midpar_Expr *expr);
// also copies the start field of the exprs' AST nodes.
void midpar_copy_expr(struct midpar_Expr *dest, const struct midpar_Expr *src,
                      struct midsema_Scope *dest_scope,
                      struct midpar_Allocators *allocs,
                      struct mid_DiagVec *diags);
struct midpar_ExprPVec midpar_copy_expr_vec(struct midpar_ASTNode *dest_parent,
                                            const struct midpar_ExprPVec *src,
                                            struct midsema_Scope *dest_scope,
                                            struct midpar_Allocators *allocs,
                                            struct mid_DiagVec *diags);
// doesn't parse commas unlike full expressions
struct midpar_Expr *midpar_parse_assign_expr(struct midpar_ASTNode *parent,
                                             midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             struct midsema_Scope *scope,
                                             struct midpar_Allocators *allocs,
                                             struct mid_DiagVec *diags);
struct midpar_Expr *midpar_parse_full_expr(struct midpar_ASTNode *parent,
                                           midlex_TokenIter start,
                                           midlex_TokenIter *out_end,
                                           struct midsema_Scope *scope,
                                           struct midpar_Allocators *allocs,
                                           struct mid_DiagVec *diags);
// diags - can be NULL if you don't wanna log any errors
midlex_TokenIter midpar_skip_expr(midlex_TokenIter start,
                                  const enum midlex_TokenType *end_types,
                                  mid_isize n_end_types,
                                  struct mid_DiagVec *diags);
struct midpar_Expr *midpar_create_expr_node(struct midpar_ASTNode *parent,
                                            const struct midlex_Token *tok,
                                            struct midpar_Allocators *allocs);

struct midpar_ExprStmt {
    struct midpar_Expr *expr_tree; // NULL for null exprs
};

void midpar_copy_expr_stmt(struct midpar_ExprStmt *dest,
                           const struct midpar_ExprStmt *src,
                           struct midsema_Scope *dest_scope,
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags);
void midpar_parse_expr_stmt(struct midpar_ExprStmt *self,
                            midlex_TokenIter start, midlex_TokenIter *out_end,
                            struct midsema_Scope *scope,
                            struct midpar_Allocators *allocs,
                            struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
