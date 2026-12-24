#pragma once

#include "literal.h"
#include "parser/expr.h"
#include "parser/func_decl.h"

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
// return_ref     - if true the return value is a MIDLIT_VALUE_REF to the
//                  evaluated value, else the return value is never a reference.
// returns an empty value on failure.
struct midlit_Value midsema_eval_expr_mut(struct midpar_Expr *expr,
                                          const struct midsema_Scope *scope,
                                          bool return_ref);
// sets expr->constant to true on success, and to false on failure.
// return_ref     - if true the return value is a MIDLIT_VALUE_REF to the
//                  evaluated value, else the return value is never a reference
//                  unless preserve_ref is true in which case its a reference
//                  if the expression is an lvalue.
// returns an empty value on failure.
struct midlit_Value midsema_eval_expr_mut_ex(struct midpar_Expr *expr,
                                             const struct midsema_Scope *scope,
                                             bool return_ref,
                                             bool preserve_ref);
// failed         - must be non-NULL, true on failure, false on success.
struct midlit_Value
midsema_eval_call_to_func(const struct midpar_FuncDecl *func,
                          const struct midpar_Expr *args, mid_isize n_args,
                          const struct midsema_Scope *scope, bool *failed);
// failed         - must be non-NULL, true on failure, false on success.
struct midlit_Value midsema_eval_aggr_init(const struct midpar_Type *type,
                                           const struct midpar_Expr *args,
                                           mid_isize n_args,
                                           const struct midsema_Scope *scope,
                                           bool *failed);
struct midlit_Value
midsema_eval_ctor_memb_init(const struct midpar_CtorMemberInit *init,
                            const struct midsema_Scope *scope, bool *failed);

// fold expr if it's constant, otherwise folds any constant sub-expressions if
// recursive is set to true.
// NOTE: doesn't require that expr->constant has been set, and will in fact set
//       the flag automatically.
void midsema_const_fold_expr(struct midpar_Expr *expr,
                             const struct midsema_Scope *scope, bool recursive);
