#pragma once

#include "ast/allocator.h"
#include "ast/expr.h"
#include "ast/func_decl.h"
#include "ast/type.h"
#include "diag.h"
#include "ints.h"
#include "literal.h"
#include "sema/type_conv.h"

#ifdef __cplusplus
extern "C" {
#endif

// returns whether lhs is more restrictive than rhs
bool midsema_dquals_are_gteq(const struct midast_TypeDataQual *lhs,
                             const struct midast_TypeDataQual *rhs);
struct midast_TypeDataQual
midsema_combine_dquals(const struct midast_TypeDataQual *a,
                       const struct midast_TypeDataQual *b);

bool midsema_typespec_is_typecheckable(enum midast_TypeSpec spec);
bool midsema_typespec_is_named(enum midast_TypeSpec spec);
enum midast_TypeSpec midsema_toktype_to_typespec(enum midlex_TokenType type);
const char *midsema_typespec_to_str(enum midast_TypeSpec spec);
bool midsema_typespec_is_integral(enum midast_TypeSpec spec);
bool midsema_typespec_is_signed_integral(enum midast_TypeSpec spec);
bool midsema_typespec_is_unsigned_integral(enum midast_TypeSpec spec);
bool midsema_typespec_is_floating(enum midast_TypeSpec spec);

mid_isize midsema_n_indir(const struct midast_Type *type);
// out_failed           - optional.
struct midast_Type midsema_ref_type(const struct midast_Type *type,
                                    bool *out_failed);
// out_failed           - optional.
struct midast_Type midsema_deref_type(const struct midast_Type *type,
                                      bool *out_failed);

char *midsema_type_base_to_str(const struct midast_Type *type);
// decl_name        - can be NULL if there is no name, like for type-ids.
char *midsema_type_declarator_to_str(const struct midast_Type *type,
                                     const char *decl_name);
// decl_name        - can be NULL if there is no name, like for type-ids.
char *midsema_type_to_str(const struct midast_Type *type, const char *name);

// NOTE: not commutative
bool midsema_type_is_ref_related(const struct midast_Type *a,
                                 const struct midast_Type *b);
bool midsema_type_is_const(const struct midast_Type *type);
bool midsema_type_is_volatile(const struct midast_Type *type);
bool midsema_type_is_incomplete(const struct midast_Type *type);
bool midsema_type_is_scalar(const struct midast_Type *type);
bool midsema_type_is_arithmetic(const struct midast_Type *type);
bool midsema_type_is_integral(const struct midast_Type *type);
bool midsema_type_is_floating(const struct midast_Type *type);
bool midsema_type_is_bool(const struct midast_Type *type);
bool midsema_type_is_character(const struct midast_Type *type);
bool midsema_type_is_literal(const struct midast_Type *type);
bool midsema_type_is_void(const struct midast_Type *type);
bool midsema_type_is_void_ptr(const struct midast_Type *type);
bool midsema_type_is_nullptr_t(const struct midast_Type *type);
bool midsema_type_is_ref(const struct midast_Type *type);
bool midsema_type_is_class(const struct midast_Type *type);
bool midsema_type_is_union(const struct midast_Type *type);
bool midsema_type_is_struct(const struct midast_Type *type);
bool midsema_type_is_enum(const struct midast_Type *type);
bool midsema_type_is_unscoped_enum(const struct midast_Type *type);
bool midsema_type_is_array(const struct midast_Type *type);
bool midsema_type_is_array_of_class(const struct midast_Type *type);
// is the type a (possibly multi-dimensional) array of a class type?
bool midsema_type_is_n_dim_array_of_class(const struct midast_Type *type);
bool midsema_type_is_func(const struct midast_Type *type);
bool midsema_type_is_fptr(const struct midast_Type *type);
bool midsema_type_is_aggregate(const struct midast_Type *type);
bool midsema_type_is_object(const struct midast_Type *type);
bool midsema_type_is_object_ptr(const struct midast_Type *type);
// returns true if type and base both refer to the same class, or if type refers
// to a class derived from base.
bool midsema_type_is_or_derives_from_base(const struct midast_Type *type,
                                          const struct midast_Type *base);
// lvls of indir doesn't matter here
bool midsema_type_is_typecheckable(const struct midast_Type *type);
bool midsema_type_is_trivially_constructible(const struct midast_Type *type);
bool midsema_type_has_trivial_default_ctor(const struct midast_Type *type);
bool midsema_type_has_user_provided_default_ctor(
    const struct midast_Type *type);
bool midsema_type_is_default_constructible(const struct midast_Type *type,
                                           const struct midsema_Scope *scope);
bool midsema_type_is_const_default_constructible(
    const struct midast_Type *type, const struct midsema_Scope *scope);
bool midsema_type_is_constexpr_default_constructible(
    const struct midast_Type *type, const struct midsema_Scope *scope);
bool midsema_type_is_value_constructible(const struct midast_Type *type,
                                         const struct midsema_Scope *scope);
bool midsema_type_is_const_value_constructible(
    const struct midast_Type *type, const struct midsema_Scope *scope);
bool midsema_type_is_constexpr_value_constructible(
    const struct midast_Type *type, const struct midsema_Scope *scope);
bool midsema_type_dquals_are_same(const struct midast_TypeDataQual *a,
                                  mid_isize n_a,
                                  const struct midast_TypeDataQual *b,
                                  mid_isize n_b);
bool midsema_type_squals_are_same(const struct midast_TypeStorQual *a,
                                  const struct midast_TypeStorQual *b);
bool midsema_types_are_same(const struct midast_Type *a,
                            const struct midast_Type *b);
// ignores top level cvref qualifiers
// ignore_top_level_dqual           - if false, the top most cv qualifier is
//                                    checked (note that references are still
//                                    ignored).
bool midsema_types_have_same_base(const struct midast_Type *a,
                                  const struct midast_Type *b,
                                  bool ignore_top_level_dqual);
bool midsema_types_are_similar(const struct midast_Type *a,
                               const struct midast_Type *b);

bool midsema_type_has_trivial_dtor(const struct midast_Type *type);

// in bytes
int_least32_t midsema_typespec_size(enum midast_TypeSpec spec);
// in bytes
struct mid_APInt midsema_type_size(const struct midast_Type *type);
// in multiples of midtype_char_size
struct mid_APInt midsema_sizeof_type(const struct midast_Type *type);

enum midflt_Kind midsema_typespec_get_flt_kind(enum midast_TypeSpec spec);

enum midlit_ValueKind
midsema_type_lit_value_kind(const struct midast_Type *type);

struct mid_APInt midsema_integral_typespec_max(enum midast_TypeSpec spec);
struct mid_APInt midsema_integral_typespec_min(enum midast_TypeSpec spec);

int32_t midsema_typespec_conv_rank(enum midast_TypeSpec spec);
enum midast_TypeSpec midsema_integral_typespec_prom(enum midast_TypeSpec spec);

struct midast_Type midsema_qual_combine_types(const struct midast_Type *a,
                                              const struct midast_Type *b);

// returns whether or not a composite ptr exists.
// out_dest                 - optional. the type of the composite ptr
bool midsema_composite_ptr(struct midast_Type *out_dest,
                           const struct midast_Expr *a,
                           const struct midast_Expr *b);

struct midast_Type midsema_conv_arr_to_ptr(const struct midast_Type *arr);
// applies either an lvalue to rvalue, an array to ptr or a func to ptr
// conversion to convert src to an rvalue.
// returns whether or not the transformation could be done.
// out_dest                 - required.
// target                   - only used for func to fptr conversion. if NULL,
//                            the func to fptr conversion will fail if the
//                            function is overloaded.
bool midsema_lvalue_transform(struct midast_Type *out_dest,
                              const struct midast_Type *src,
                              const struct midast_Type *target);
// NOTE: ignores references. if dest is a reference use the reference binding
//       rank functions instead.
// expects_prvalue          - does the destination specifically expect a
//                            prvalue?
enum midsema_TypeConvRank midsema_get_implicit_std_type_conv_rank(
    const struct midast_Type *dest, const struct midast_Type *src,
    enum midast_ExprValueCat src_val_cat, bool expects_prvalue);
// NOTE: ignores references. if dest is a reference use the reference binding
//       rank functions instead.
// expects_prvalue          - does the destination specifically expect a
//                            prvalue?
enum midsema_TypeConvRank midsema_get_explicit_std_type_conv_rank(
    const struct midast_Type *dest, const struct midast_Type *src,
    enum midast_ExprValueCat src_val_cat, bool expects_prvalue);

// NOTE: ignores references. if dest is a reference use the reference binding
//       rank functions instead.
// expects_prvalue          - does the destination specifically expect a
//                            prvalue?
// out_conv_func            - optional, gets set to the function holding the
//                            conversion if its user defined or user deleted,
//                            otherwise its set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_implicit_conv_rank(
    const struct midast_Type *dest, const struct midast_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// NOTE: ignores references. if dest is a reference use the reference binding
//       rank functions instead.
// src_tok                  - token to use for diagnostics
// expects_prvalue          - does the destination specifically expect a
//                            prvalue?
// out_conv_func            - optional, gets set to the function holding the
//                            conversion if its user defined or user deleted,
//                            otherwise its set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_implicit_conv_rank_ex(
    const struct midast_Type *dest, const struct midast_Type *src_type,
    enum midast_ExprValueCat src_val_cat, const struct midlex_Token *src_tok,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// NOTE: ignores references. if dest is a reference use the reference binding
//       rank functions instead.
// expects_prvalue          - does the destination specifically expect a
//                            prvalue?
// out_conv_func            - optional, gets set to the function holding the
//                            conversion if its user defined or user deleted,
//                            otherwise its set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_explicit_conv_rank(
    const struct midast_Type *dest, const struct midast_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// NOTE: ignores references. if dest is a reference use the reference binding
//       rank functions instead.
// src_tok                  - token to use for diagnostics
// expects_prvalue          - does the destination specifically expect a
//                            prvalue?
// out_conv_func            - optional, gets set to the function holding the
//                            conversion if its user defined or user deleted,
//                            otherwise its set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_explicit_conv_rank_ex(
    const struct midast_Type *dest, const struct midast_Type *src_type,
    enum midast_ExprValueCat src_val_cat, const struct midlex_Token *src_tok,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
bool midsema_is_conv_narrowing(const struct midast_Type *dest,
                               const struct midast_Expr *src,
                               const struct midsema_Scope *scope);
// NOTE: ignores references. if dest is a reference use the reference binding
//       rank functions instead.
// expects_prvalue          - does the destination specifically expect a
//                            prvalue?
// out_conv_func            - optional, gets set to the function holding the
//                            conversion if its user defined or user deleted,
//                            otherwise its set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_non_narrowing_implicit_conv_rank(
    const struct midast_Type *dest, const struct midast_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// NOTE: ignores references. if dest is a reference use the reference binding
//       rank functions instead.
// expects_prvalue          - does the destination specifically expect a
//                            prvalue?
// out_conv_func            - optional, gets set to the function holding the
//                            conversion if its user defined or user deleted,
//                            otherwise its set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_non_narrowing_explicit_conv_rank(
    const struct midast_Type *dest, const struct midast_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);

// is_lv_ref                - true if we're binding to an lvalue reference,
//                            false if we're binding to an rvalue reference.
// out_conv_func            - optional, if a type conversion needed to be done,
//                            this is set to the function holding the conversion
//                            if its user defined or user deleted, otherwise its
//                            set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_implicit_ref_bind_rank(
    const struct midast_Type *dest, const struct midast_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// src_tok                  - token to use for diagnostics
// is_lv_ref                - true if we're binding to an lvalue reference,
//                            false if we're binding to an rvalue reference.
// out_conv_func            - optional, if a type conversion needed to be done,
//                            this is set to the function holding the conversion
//                            if its user defined or user deleted, otherwise its
//                            set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_implicit_ref_bind_rank_ex(
    const struct midast_Type *dest, const struct midast_Type *src_type,
    enum midast_ExprValueCat src_val_cat, const struct midlex_Token *src_tok,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// is_lv_ref                - true if we're binding to an lvalue reference,
//                            false if we're binding to an rvalue reference.
// out_conv_func            - optional, if a type conversion needed to be done,
//                            this is set to the function holding the conversion
//                            if its user defined or user deleted, otherwise its
//                            set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_explicit_ref_bind_rank(
    const struct midast_Type *dest, const struct midast_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// src_tok                  - token to use for diagnostics
// is_lv_ref                - true if we're binding to an lvalue reference,
//                            false if we're binding to an rvalue reference.
// out_conv_func            - optional, if a type conversion needed to be done,
//                            this is set to the function holding the conversion
//                            if its user defined or user deleted, otherwise its
//                            set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_explicit_ref_bind_rank_ex(
    const struct midast_Type *dest, const struct midast_Type *src_type,
    enum midast_ExprValueCat src_val_cat, const struct midlex_Token *src_tok,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// is_lv_ref                - true if we're binding to an lvalue reference,
//                            false if we're binding to an rvalue reference.
// out_conv_func            - optional, if a type conversion needed to be done,
//                            this is set to the function holding the conversion
//                            if its user defined or user deleted, otherwise its
//                            set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_non_narrowing_implicit_ref_bind_rank(
    const struct midast_Type *dest, const struct midast_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// is_lv_ref                - true if we're binding to an lvalue reference,
//                            false if we're binding to an rvalue reference.
// out_conv_func            - optional, if a type conversion needed to be done,
//                            this is set to the function holding the conversion
//                            if its user defined or user deleted, otherwise its
//                            set to NULL.
// diags                    - optional.
enum midsema_TypeConvRank midsema_get_non_narrowing_explicit_ref_bind_rank(
    const struct midast_Type *dest, const struct midast_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midast_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags);
// returns whether or not it succeeded.
// diags                - optional.
bool midsema_apply_implicit_conv_sequence(const struct midast_Type *dest,
                                          struct midast_Expr *src,
                                          bool expects_prvalue,
                                          bool allow_user_defined_conv,
                                          const struct midsema_Scope *scope,
                                          struct midast_Allocators *allocs,
                                          struct mid_DiagVec *diags);
// returns whether or not it succeeded.
// diags                - optional.
bool midsema_apply_explicit_conv_sequence(const struct midast_Type *dest,
                                          struct midast_Expr *src,
                                          bool expects_prvalue,
                                          bool allow_user_defined_conv,
                                          const struct midsema_Scope *scope,
                                          struct midast_Allocators *allocs,
                                          struct mid_DiagVec *diags);
// returns whether or not it succeeded.
// diags                - optional.
bool midsema_apply_non_narrowing_implicit_conv_sequence(
    const struct midast_Type *dest, struct midast_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    const struct midsema_Scope *scope, struct midast_Allocators *allocs,
    struct mid_DiagVec *diags);
// returns whether or not it succeeded.
// diags                - optional.
bool midsema_apply_non_narrowing_explicit_conv_sequence(
    const struct midast_Type *dest, struct midast_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    const struct midsema_Scope *scope, struct midast_Allocators *allocs,
    struct mid_DiagVec *diags);
// returns whether or not it succeeded.
// diags                - optional.
bool midsema_apply_implicit_ref_bind(const struct midast_Type *dest,
                                     struct midast_Expr *src, bool is_lv_ref,
                                     bool allow_user_defined_conv,
                                     const struct midsema_Scope *scope,
                                     struct midast_Allocators *allocs,
                                     struct mid_DiagVec *diags);
// returns whether or not it succeeded.
// diags                - optional.
bool midsema_apply_explicit_ref_bind(const struct midast_Type *dest,
                                     struct midast_Expr *src, bool is_lv_ref,
                                     bool allow_user_defined_conv,
                                     const struct midsema_Scope *scope,
                                     struct midast_Allocators *allocs,
                                     struct mid_DiagVec *diags);
// returns whether or not it succeeded.
// diags                - optional.
bool midsema_apply_non_narrowing_implicit_ref_bind(
    const struct midast_Type *dest, struct midast_Expr *src, bool is_lv_ref,
    bool allow_user_defined_conv, const struct midsema_Scope *scope,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags);
// returns whether or not it succeeded.
// diags                - optional.
bool midsema_apply_non_narrowing_explicit_ref_bind(
    const struct midast_Type *dest, struct midast_Expr *src, bool is_lv_ref,
    bool allow_user_defined_conv, const struct midsema_Scope *scope,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags);

// returns true on success, returns false if the type isn't constexpr default
// initializable.
// out_val        - must not be NULL.
bool midsema_type_constexpr_default_init(const struct midast_Type *type,
                                         struct midlit_Value *out_val);
struct midlit_Value
midsema_type_constexpr_zero_init(const struct midast_Type *type);
// returns true on success, returns false if the type isn't constexpr value
// initializable.
// out_val        - must not be NULL.
bool midsema_type_constexpr_value_init(const struct midast_Type *type,
                                       struct midlit_Value *out_val);
// returns whether or not the initialization succeeded.
// out_val        - must not be NULL.
bool midsema_type_constexpr_copy_init(const struct midast_Type *type,
                                      const struct midast_Expr *src,
                                      const struct midast_FuncDecl *ctor,
                                      const struct midsema_Scope *scope,
                                      struct midlit_Value *out_val);
// returns whether or not the initialization succeeded.
// out_val        - must not be NULL.
bool midsema_type_constexpr_direct_init(const struct midast_Type *type,
                                        const struct midast_ExprSpan *args,
                                        const struct midast_FuncDecl *ctor,
                                        const struct midsema_Scope *scope,
                                        struct midlit_Value *out_val);
// returns whether or not the initialization succeeded.
// out_val        - must not be NULL.
bool midsema_type_constexpr_aggregate_init(const struct midast_Type *type,
                                           const struct midast_ExprSpan *args,
                                           const struct midsema_Scope *scope,
                                           struct midlit_Value *out_val);

struct midast_Type midsema_cv_unqualify_type(const struct midast_Type *self);
struct midast_Type midsema_cvref_unqualify_type(const struct midast_Type *self);

#ifdef __cplusplus
}
#endif
