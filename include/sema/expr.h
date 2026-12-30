#pragma once

#include "ast/expr.h"
#include "ast/expr_kind.h"
#include "ast/func_decl.h"
#include "sema/type_conv.h"

#ifdef __cplusplus
extern "C" {
#endif

bool midsema_is_glvalue(enum midast_ExprValueCat type);
bool midsema_is_rvalue(enum midast_ExprValueCat type);

bool midsema_is_strlit(enum midast_ExprKind type);
bool midsema_is_fltlit(enum midast_ExprKind type);
bool midsema_is_intlit(enum midast_ExprKind type); // any integral type
// fltlit or intlit
bool midsema_is_numlit(enum midast_ExprKind type);
// any kind of literal
bool midsema_is_lit(enum midast_ExprKind type);
bool midsema_is_ternaryop(enum midast_ExprKind type);
bool midsema_is_binop(enum midast_ExprKind type);
bool midsema_is_unaryop(enum midast_ExprKind type);
bool midsema_is_miscop(enum midast_ExprKind type);
bool midsema_is_scope_res(enum midast_ExprKind type);
bool midsema_is_op(enum midast_ExprKind type);
bool midsema_is_arith_op(enum midast_ExprKind type);
bool midsema_is_logical_op(enum midast_ExprKind type);
bool midsema_is_comp_op(enum midast_ExprKind type);
// checks for both regular and compound assignment
bool midsema_is_assignment(enum midast_ExprKind type);
bool midsema_is_memb_sel(enum midast_ExprKind type);
bool midsema_is_cast(enum midast_ExprKind type);

// either a prvalue of std::nullptr_t or the integer literal 0
bool midsema_is_null_pointer_constant(const struct midast_Expr *expr);

bool midsema_op_has_side_effects(enum midast_ExprKind type);

enum midlit_ValueKind midsema_lit_expr_value_kind(enum midast_ExprKind type);

// goes from 0 to 15, where 15 is the highest precedence
int32_t midsema_op_precedence(enum midast_ExprKind op);
bool midsema_op_ltr_assoc(enum midast_ExprKind op);

bool midsema_expr_uses_args(enum midast_ExprKind type);
bool midsema_expr_uses_val(enum midast_ExprKind type);
bool midsema_expr_uses_extra_node(enum midast_ExprKind type);

bool midsema_is_root_of_expr_tree(const struct midast_Expr *self);

bool midsema_lambda_captures_this(const struct midast_ExprLambda *self);
struct midsema_Scope *
midsema_lambda_parent(const struct midast_ExprLambda *self);

// replaces src with an implicit cast from src to (cvref unqualified if rank
// is not MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH) dest.
// conv                 - if the cast uses a user-declared function, conv is the
//                        function.
void midsema_add_implicit_cast(const struct midast_Type *dest,
                               struct midast_Expr *src,
                               struct midast_FuncDecl *conv,
                               enum midsema_TypeConvRank rank,
                               const struct midsema_Scope *scope,
                               struct midast_Allocators *allocs);
// replaces src with an implicit ctor call taking src as its argument.
void midsema_add_implicit_ctor_call(struct midast_Expr *src,
                                    struct midast_FuncDecl *ctor,
                                    const struct midsema_Scope *scope,
                                    struct midast_Allocators *allocs);
// src                  - an initializer list to be replaced with an implicit
//                        ctor call.
void midsema_init_list_to_implicit_ctor_call(struct midast_FuncDecl *ctor,
                                             struct midast_Expr *init_list,
                                             const struct midsema_Scope *scope);
// creates an expr tree constituting "this-><field>"
void midsema_add_this_memb_sel(struct midast_Expr *field,
                               struct midsema_Scope *scope,
                               struct midast_Allocators *allocs);

#ifdef __cplusplus
}
#endif
