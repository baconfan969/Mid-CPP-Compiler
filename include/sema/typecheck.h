#pragma once

#include "diag.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/expr.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

// returns whether or not the node creates a new named type
bool midsema_node_creates_new_type(const struct midpar_ASTNode *node);
// returns the type associated with the node.
// for example, a var decl inst like "int *x" has the type "int *" associated
// with it. and a class node like "class Name {...}" has the type "class Name"
// associated with it.
struct midpar_Type midsema_node_type(const struct midpar_ASTNode *node);

void midsema_typecheck_expr(struct midpar_Expr *expr,
                            struct midsema_Scope *scope,
                            struct midpar_Allocators *allocs,
                            struct mid_DiagVec *diags);
void midsema_typecheck_lambda_captures(struct midpar_ExprLambda *lambda,
                                       struct midsema_Scope *scope,
                                       struct mid_DiagVec *diags);
void midsema_typecheck_return(struct midpar_Return *self,
                              const struct midsema_Scope *scope,
                              struct midpar_Allocators *allocs,
                              struct mid_DiagVec *diags);
void midsema_typecheck_var_decl_inst(struct midpar_VarDeclInst *inst,
                                     struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags);
void midsema_typecheck_func_decl(struct midpar_FuncDecl *func,
                                 struct mid_DiagVec *diags);
void midsema_typecheck_func_body(struct midpar_FuncDecl *func,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags);
void midsema_typecheck_ctor_memb_init_list(struct midpar_FuncDecl *func,
                                           struct midpar_Allocators *allocs,
                                           struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
