#pragma once

#include "diag.h"
#include "expr_type.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "literal.h"
#include "parser/type.h"
#include "sema/type_conv.h"

#ifdef __cplusplus
extern "C" {
#endif

enum midpar_ExprValueType {
    MIDPAR_EXPRVALUE_LVALUE,
    MIDPAR_EXPRVALUE_PRVALUE,
    MIDPAR_EXPRVALUE_XVALUE,
};

struct midpar_Expr;
midgen_dynarray_struct_named(midpar_ExprVec, struct midpar_Expr);

struct midpar_Expr {
    union {
        struct midpar_ExprVec args; // arguments to operator expressions.
                                    // NOTE: func decls hold the lhs of the
                                    //       call expr as the first arg,
                                    //       followed by the call arguments
        struct midlit_Value
            val; // NOTE: STR LITS ARE NON-OWNING! LIFETIME IS MANAGED BY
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
    const struct midlex_Token *tok;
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
// doesnt deinit any of the children
void midpar_expr_deinit_shallow(struct midpar_Expr *expr);
struct midpar_Expr midpar_copy_expr(const struct midpar_Expr *expr);
// doesn't parse commas unlike full expressions
struct midpar_Expr midpar_parse_assign_expr(midlex_TokenIter start,
                                            midlex_TokenIter *out_end,
                                            struct midsema_Scope *scope,
                                            struct midpar_Allocators *allocs,
                                            struct mid_DiagVec *diags);
struct midpar_Expr midpar_parse_full_expr(midlex_TokenIter start,
                                          midlex_TokenIter *out_end,
                                          struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags);
// diags - can be NULL if you don't wanna log any errors
midlex_TokenIter midpar_skip_expr(midlex_TokenIter start,
                                  const enum midlex_TokenType *end_types,
                                  mid_isize n_end_types,
                                  struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
