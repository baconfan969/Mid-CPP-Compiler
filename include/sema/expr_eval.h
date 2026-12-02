#pragma once

#include "literal.h"
#include "parser/expr.h"

// failed         - must be non-NULL, true on failure, false on success.
// return_ref     - if true the return value is a MIDLIT_VALUE_REF to the
//                  evaluated value, else the return value is never a reference.
// returns an empty value on failure.
struct midlit_Value midsema_eval_expr(const struct midpar_Expr *expr,
                                      const struct midsema_Scope *scope,
                                      bool *failed, bool return_ref);
// failed         - must be non-NULL, true on failure, false on success.
// return_ref     - if true the return value is a MIDLIT_VALUE_REF to the
//                  evaluated value, else the return value is never a reference
//                  unless preserve_ref is true in which case its a reference
//                  if the expression is an lvalue.
// returns an empty value on failure.
struct midlit_Value midsema_eval_expr_ex(const struct midpar_Expr *expr,
                                         const struct midsema_Scope *scope,
                                         bool *failed, bool return_ref,
                                         bool preserve_ref);
// sets expr->constant to true on success, and to false on failure.
// returns an empty value on failure.
struct midlit_Value midsema_eval_expr_mut(struct midpar_Expr *expr,
                                          const struct midsema_Scope *scope,
                                          bool return_ref);
// sets expr->constant to true on success, and to false on failure.
// returns an empty value on failure.
struct midlit_Value midsema_eval_expr_mut_ex(struct midpar_Expr *expr,
                                             const struct midsema_Scope *scope,
                                             bool return_ref,
                                             bool preserve_ref);
// fold expr if it's constant, otherwise folds any constant sub-expressions if
// recursive is set to true.
// NOTE: doesn't require that expr->constant has been set, and will in fact set
//       the flag automatically.
void midsema_const_fold_expr(struct midpar_Expr *expr,
                             const struct midsema_Scope *scope, bool recursive);
