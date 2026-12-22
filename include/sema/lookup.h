#pragma once

#include "ints.h"
#include "parser/astvec.h"
#include "parser/expr.h"
#include "parser/func_decl.h"
#include "parser/type.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

// this_quals - the data qualifiers used by the implicit this parameter.
//              set to NULL to if "this" is explicitly passed.
bool midsema_is_func_viable(const struct midpar_Expr *args, mid_isize n_args,
                            const struct midsema_Scope *call_scope,
                            const struct midpar_FuncDecl *func,
                            const struct midpar_TypeDataQual *this_quals,
                            bool allow_user_defined_conv);
// this_quals - the data qualifiers used by the implicit this parameter.
//              set to NULL to if "this" is explicitly passed
struct midpar_FuncDeclPVec
midsema_viable_funcs(const struct midpar_Expr *args, mid_isize n_args,
                     const struct midsema_Scope *call_scope,
                     const struct midpar_FuncDeclPVec *funcs,
                     const struct midpar_TypeDataQual *this_quals,
                     bool allow_user_defined_conv);
// determines which of the provided funcs are viable and returns the best one.
// this_quals - the data qualifiers used by the implicit this parameter.
//              set to NULL to if "this" is explicitly passed.
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midpar_FuncDecl *
midsema_best_viable_func(const struct midpar_Expr *args, mid_isize n_args,
                         const struct midsema_Scope *call_scope,
                         const struct midpar_FuncDeclPVec *funcs,
                         const struct midpar_TypeDataQual *this_quals,
                         bool allow_user_defined_conv, bool *out_ambiguous);

// uses ADL to find the every function to be considered for overload resolution
struct midpar_FuncDeclPVec
midsema_find_candidate_funcs(const char *name, const struct midpar_Expr *args,
                             mid_isize n_args, struct midsema_Scope *scope,
                             bool is_qualified);
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midpar_FuncDecl *
midsema_find_func(const char *name, const struct midpar_Expr *args,
                  mid_isize n_args, struct midsema_Scope *scope,
                  bool is_qualified, bool *out_ambiguous);
struct midpar_FuncDeclPVec
midsema_find_candidate_methods(const char *name, struct midsema_Scope *scope);
// this_quals - the data qualifiers used by the implicit this parameter.
//              set to NULL to if "this" is explicitly passed
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midpar_FuncDecl *
midsema_find_method(const char *name, const struct midpar_Expr *args,
                    mid_isize n_args, struct midsema_Scope *scope,
                    const struct midpar_TypeDataQual *this_quals,
                    bool *out_ambiguous);
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midpar_FuncDecl *midsema_find_op_overload(enum midpar_ExprType op,
                                                 const struct midpar_Expr *args,
                                                 mid_isize n_args,
                                                 struct midsema_Scope *scope,
                                                 bool *out_ambiguous);

#ifdef __cplusplus
}
#endif
