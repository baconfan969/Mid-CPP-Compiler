#pragma once

#include "ast/expr.h"
#include "ast/func_decl.h"
#include "diag.h"

#ifdef __cplusplus
extern "C" {
#endif

enum midsema_FuncConstexprSuitability {
    MIDSEMA_FUNC_CONSTEXPR_SUITABLE,
    MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_RET,
    MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_PARAM,
    MIDSEMA_FUNC_CONSTEXPR_NONLITERAL_CTOR, // is the ctor's parent class
                                            // non-literal?
    MIDSEMA_FUNC_CONSTEXPR_VIRTUAL,
    MIDSEMA_FUNC_CONSTEXPR_RET_IN_CTOR,
    MIDSEMA_FUNC_CONSTEXPR_MULTIPLE_RET,
    MIDSEMA_FUNC_CONSTEXPR_BAD_BODY,
};

enum midsema_FuncConstexprSuitability
midsema_func_decl_constexpr_suitability(const struct midast_FuncDecl *self);
enum midsema_FuncConstexprSuitability
midsema_func_body_constexpr_suitability(const struct midast_FuncDecl *self);

struct midast_Class *
midsema_get_method_class(const struct midast_FuncDecl *self);
bool midsema_func_is_method(const struct midast_FuncDecl *self);
bool midsema_func_is_ctor(const struct midast_FuncDecl *self);
bool midsema_func_is_dtor(const struct midast_FuncDecl *self);
bool midsema_func_is_default_ctor(const struct midast_FuncDecl *self);
bool midsema_func_is_copy_ctor(const struct midast_FuncDecl *self);
bool midsema_func_is_move_ctor(const struct midast_FuncDecl *self);
bool midsema_func_is_copy_assign(const struct midast_FuncDecl *self);
bool midsema_func_is_move_assign(const struct midast_FuncDecl *self);
// one of the 6 special member functions
bool midsema_func_is_special_memb_func(const struct midast_FuncDecl *self);
bool midsema_func_is_type_cast_overload(const struct midast_FuncDecl *self);
// ctors dont count
bool midsema_func_takes_implicit_this(const struct midast_FuncDecl *self);
struct midast_Type
midsema_func_implicit_this_type(const struct midast_FuncDecl *self);
bool midsema_func_is_main(const struct midast_FuncDecl *self);
bool midsema_func_is_user_provided(const struct midast_FuncDecl *self);
bool midsema_func_is_static(const struct midast_FuncDecl *self);
// returns NULL if there isnt one
struct midast_FuncDecl *
midsema_get_func_definition(const struct midast_FuncDecl *self);
// the value category of the function's return type
enum midast_ExprValueCat
midsema_func_ret_val_cat(const struct midast_FuncDecl *self);
void midsema_register_default_args(struct midast_FuncDecl *self,
                                   struct mid_DiagVec *diags);
bool midsema_funcs_have_same_type(const struct midast_FuncDecl *a,
                                  const struct midast_FuncDecl *b);
bool midsema_func_is_out_of_line(const struct midast_FuncDecl *self);

#ifdef __cplusplus
}
#endif
