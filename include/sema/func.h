#pragma once

#include "parser/expr.h"
#include "parser/func_decl.h"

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
midsema_func_decl_constexpr_suitability(const struct midpar_FuncDecl *self);
enum midsema_FuncConstexprSuitability
midsema_func_body_constexpr_suitability(const struct midpar_FuncDecl *self);

struct midpar_Class *
midsema_get_method_class(const struct midpar_FuncDecl *self);
bool midsema_func_is_method(const struct midpar_FuncDecl *self);
bool midsema_func_is_ctor(const struct midpar_FuncDecl *self);
bool midsema_func_is_dtor(const struct midpar_FuncDecl *self);
bool midsema_func_is_default_ctor(const struct midpar_FuncDecl *self);
bool midsema_func_is_copy_ctor(const struct midpar_FuncDecl *self);
bool midsema_func_is_move_ctor(const struct midpar_FuncDecl *self);
bool midsema_func_is_copy_assign(const struct midpar_FuncDecl *self);
bool midsema_func_is_move_assign(const struct midpar_FuncDecl *self);
// one of the 6 special member functions
bool midsema_func_is_special_memb_func(const struct midpar_FuncDecl *self);
// ctors dont count
bool midsema_func_takes_implicit_this(const struct midpar_FuncDecl *self);
struct midpar_Type
midsema_func_implicit_this_type(const struct midpar_FuncDecl *self);
bool midsema_func_is_main(const struct midpar_FuncDecl *self);
bool midsema_func_is_user_provided(const struct midpar_FuncDecl *self);
// returns NULL if there isnt one
struct midpar_FuncDecl *
midsema_get_func_definition(const struct midpar_FuncDecl *self);
// the value category of the function's return type
enum midpar_ExprValueType
midsema_func_ret_val_cat(const struct midpar_FuncDecl *self);

#ifdef __cplusplus
}
#endif
