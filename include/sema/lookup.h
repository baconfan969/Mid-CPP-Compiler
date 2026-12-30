#pragma once

#include "ast/ast_vec.h"
#include "ast/func_decl.h"
#include "ast/type.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

// only looks at the return type, value category of each arg expr.
// this_quals - the data qualifiers used by the implicit this parameter.
//              set to NULL to if "this" is explicitly passed.
bool midsema_is_func_viable(const struct midast_ExprSpan *args,
                            const struct midsema_Scope *call_scope,
                            const struct midast_FuncDecl *func,
                            const struct midast_TypeDataQual *this_quals,
                            bool allow_user_defined_conv);
// returns 1 if lhs is better, -1 if rhs is better, and 0 if they're equal
int midsema_cmp_viable_funcs(const struct midast_FuncDecl *lhs,
                             const struct midast_FuncDecl *rhs,
                             const struct midast_ExprSpan *args,
                             const struct midsema_Scope *call_scope,
                             bool allow_user_defined_conv);
// only looks at the return type and value category of each arg expr.
// this_quals - the data qualifiers used by the implicit this parameter.
//              set to NULL to if "this" is explicitly passed
struct midast_FuncDeclPVec midsema_viable_funcs(
    const struct midast_ExprSpan *args, const struct midsema_Scope *call_scope,
    const struct midast_FuncDeclPVec *funcs,
    const struct midast_TypeDataQual *this_quals, bool allow_user_defined_conv);
// determines which of the provided funcs are viable and returns the best one.
// only looks at the return type and value category of each arg expr.
// this_quals - the data qualifiers used by the implicit this parameter.
//              set to NULL to if "this" is explicitly passed.
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midast_FuncDecl *
midsema_best_viable_func(const struct midast_ExprSpan *args,
                         const struct midsema_Scope *call_scope,
                         const struct midast_FuncDeclPVec *funcs,
                         const struct midast_TypeDataQual *this_quals,
                         bool allow_user_defined_conv, bool *out_ambiguous);

// uses ADL to find the every function to be considered for overload resolution
// only looks at the return type and value category of each arg expr.
struct midast_FuncDeclPVec midsema_find_candidate_funcs(
    const char *name, const struct midast_ExprSpan *args,
    const struct midsema_Scope *scope, bool is_qualified);
// only looks at the return type and value category of each arg expr.
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midast_FuncDecl *midsema_find_func(const char *name,
                                          const struct midast_ExprSpan *args,
                                          const struct midsema_Scope *scope,
                                          bool is_qualified,
                                          bool *out_ambiguous);
struct midast_FuncDeclPVec
midsema_find_candidate_methods(const char *name,
                               const struct midsema_Scope *scope);
// only looks at the return type and value category of each arg expr.
// this_quals - the data qualifiers used by the implicit this parameter.
//              set to NULL to if "this" is explicitly passed
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midast_FuncDecl *
midsema_find_method(const char *name, const struct midast_ExprSpan *args,
                    const struct midsema_Scope *scope,
                    const struct midast_TypeDataQual *this_quals,
                    bool *out_ambiguous);
// only looks at the return type and value category of each arg expr.
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midast_FuncDecl *midsema_find_op_overload(
    enum midast_ExprKind op, const struct midast_ExprSpan *args,
    const struct midsema_Scope *scope, bool *out_ambiguous);
// only looks at the return type and value category of each arg expr.
// out_ambiguous        - optional, true if the call is ambiguous, false
//                        otherwise.
struct midast_FuncDecl *midsema_find_call_overload(
    const struct midast_Type *callee, const struct midast_ExprSpan *args,
    const struct midsema_Scope *scope, bool *out_ambiguous);

#ifdef __cplusplus
}
#endif
