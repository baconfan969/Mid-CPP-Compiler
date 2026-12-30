#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/expr.h"
#include "ast/expr_vec.h"
#include "ast/type.h"
#include "diag.h"
#include "ints.h"
#include "lexer/token.h"

#ifdef __cplusplus
extern "C" {
#endif

// doesn't parse commas unlike full expressions
struct midast_Expr *midpar_parse_assign_expr(struct midast_Node *parent,
                                             midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             struct midsema_Scope *scope,
                                             struct midast_Allocators *allocs,
                                             struct mid_DiagVec *diags);
struct midast_Expr *midpar_parse_full_expr(struct midast_Node *parent,
                                           midlex_TokenIter start,
                                           midlex_TokenIter *out_end,
                                           struct midsema_Scope *scope,
                                           struct midast_Allocators *allocs,
                                           struct mid_DiagVec *diags);
// diags - can be NULL if you don't wanna log any errors
midlex_TokenIter midpar_skip_expr(midlex_TokenIter start,
                                  const enum midlex_TokenType *end_types,
                                  mid_isize n_end_types,
                                  struct mid_DiagVec *diags);

void midpar_parse_expr_stmt(struct midast_ExprStmt *self,
                            midlex_TokenIter start, midlex_TokenIter *out_end,
                            struct midsema_Scope *scope,
                            struct midast_Allocators *allocs,
                            struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
