#pragma once

#include "ast/allocator.h"
#include "ast/ast.h"
#include "ast/expr.h"
#include "ast/type.h"
#include "ast/var_decl.h"
#include "diag.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

// returns whether or not the node creates a new named type
bool midsema_node_creates_new_type(const struct midast_Node *node);
// returns the type associated with the node.
// for example, a var decl inst like "int *x" has the type "int *" associated
// with it. and a class node like "class Name {...}" has the type "class Name"
// associated with it.
struct midast_Type midsema_node_type(const struct midast_Node *node);

void midsema_typecheck_expr(struct midast_Expr *expr,
                            struct midsema_Scope *scope,
                            struct midast_Allocators *allocs,
                            struct mid_DiagVec *diags);
void midsema_typecheck_lambda_captures(struct midast_ExprLambda *lambda,
                                       struct midsema_Scope *scope,
                                       struct mid_DiagVec *diags);
void midsema_typecheck_return(struct midast_Return *self,
                              const struct midsema_Scope *scope,
                              struct midast_Allocators *allocs,
                              struct mid_DiagVec *diags);
void midsema_typecheck_var_decl(struct midast_VarDecl *inst,
                                struct midsema_Scope *scope,
                                struct midast_Allocators *allocs,
                                struct mid_DiagVec *diags);
void midsema_typecheck_func_decl(struct midast_FuncDecl *func,
                                 struct mid_DiagVec *diags);
void midsema_typecheck_func_body(struct midast_FuncDecl *func,
                                 struct midast_Allocators *allocs,
                                 struct mid_DiagVec *diags);
void midsema_typecheck_ctor_memb_init_list(struct midast_FuncDecl *func,
                                           struct midast_Allocators *allocs,
                                           struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
