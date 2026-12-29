#pragma once

#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/func_decl.h"
#include "sema/type_conv.h"

#ifdef __cplusplus
extern "C" {
#endif

bool midsema_is_glvalue(enum midpar_ExprValueType type);
bool midsema_is_rvalue(enum midpar_ExprValueType type);

bool midsema_is_strlit(enum midpar_ExprType type);
bool midsema_is_fltlit(enum midpar_ExprType type);
bool midsema_is_intlit(enum midpar_ExprType type); // any integral type
// fltlit or intlit
bool midsema_is_numlit(enum midpar_ExprType type);
// any kind of literal
bool midsema_is_lit(enum midpar_ExprType type);
bool midsema_is_ternaryop(enum midpar_ExprType type);
bool midsema_is_binop(enum midpar_ExprType type);
bool midsema_is_unaryop(enum midpar_ExprType type);
bool midsema_is_miscop(enum midpar_ExprType type);
bool midsema_is_scope_res(enum midpar_ExprType type);
bool midsema_is_op(enum midpar_ExprType type);
bool midsema_is_arith_op(enum midpar_ExprType type);
bool midsema_is_logical_op(enum midpar_ExprType type);
bool midsema_is_comp_op(enum midpar_ExprType type);
// checks for both regular and compound assignment
bool midsema_is_assignment(enum midpar_ExprType type);
bool midsema_is_memb_sel(enum midpar_ExprType type);
bool midsema_is_cast(enum midpar_ExprType type);

// either a prvalue of std::nullptr_t or the integer literal 0
bool midsema_is_null_pointer_constant(const struct midpar_Expr *expr);

bool midsema_op_has_side_effects(enum midpar_ExprType type);

enum midlit_ValueKind midsema_lit_expr_value_kind(enum midpar_ExprType type);

// goes from 0 to 15, where 15 is the highest precedence
int32_t midsema_op_precedence(enum midpar_ExprType op);
bool midsema_op_ltr_assoc(enum midpar_ExprType op);

bool midsema_expr_uses_args(enum midpar_ExprType type);
bool midsema_expr_uses_val(enum midpar_ExprType type);
bool midsema_expr_uses_extra_node(enum midpar_ExprType type);

bool midsema_is_root_of_expr_tree(const struct midpar_Expr *self);

bool midsema_lambda_captures_this(const struct midpar_ExprLambda *self);
struct midsema_Scope *
midsema_lambda_parent(const struct midpar_ExprLambda *self);

// replaces src with an implicit cast from src to (cvref unqualified if rank
// is not MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH) dest.
// conv                 - if the cast uses a user-declared function, conv is the
//                        function.
void midsema_add_implicit_cast(const struct midpar_Type *dest,
                               struct midpar_Expr *src,
                               struct midpar_FuncDecl *conv,
                               enum midsema_TypeConvRank rank,
                               const struct midsema_Scope *scope,
                               struct midpar_Allocators *allocs);
// replaces src with an implicit ctor call taking src as its argument.
void midsema_add_implicit_ctor_call(struct midpar_Expr *src,
                                    struct midpar_FuncDecl *ctor,
                                    const struct midsema_Scope *scope,
                                    struct midpar_Allocators *allocs);
// src                  - an initializer list to be replaced with an implicit
//                        ctor call.
void midsema_init_list_to_implicit_ctor_call(struct midpar_FuncDecl *ctor,
                                             struct midpar_Expr *init_list,
                                             const struct midsema_Scope *scope);
// creates an expr tree constituting "this-><field>"
void midsema_add_this_memb_sel(struct midpar_Expr *field,
                               struct midsema_Scope *scope,
                               struct midpar_Allocators *allocs);

#ifdef __cplusplus
}
#endif
