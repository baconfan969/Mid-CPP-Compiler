#pragma once

#include "diag.h"
#include "ints.h"
#include "literal.h"
#include "parser/allocator.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/func_decl.h"
#include "parser/type.h"
#include "parser/var_decl.h"

#ifdef __cplusplus
extern "C" {
#endif

// TODO: add checks for nested classes with a built in variable declaration

bool midsema_class_can_access_field(enum midpar_ClassAccess access,
                                    enum midpar_ClassAccess priviledge);

const char *midsema_class_nonstatic_dfield_name(const struct midpar_Class *self,
                                                mid_isize idx);

bool midsema_class_is_field_pub(const struct midpar_Class *self,
                                const struct midpar_ASTNode *child);
bool midsema_class_is_field_priv(const struct midpar_Class *self,
                                 const struct midpar_ASTNode *child);
bool midsema_class_is_field_prot(const struct midpar_Class *self,
                                 const struct midpar_ASTNode *child);
enum midpar_ClassAccess
midsema_class_field_access(const struct midpar_Class *self,
                           const struct midpar_ASTNode *child);
// get the access priviledge scope has in the class
enum midpar_ClassAccess
midsema_class_get_priviledge(const struct midpar_Class *self,
                             const struct midsema_Scope *scope);
// returns a midpar_VarDeclInst if the field is a variable, and a
// midpar_FuncDecl if the field is a method
struct midpar_ASTNode *midsema_class_find_field(const struct midpar_Class *self,
                                                const char *name);
mid_isize midsema_class_nonstatic_dfield_idx(const struct midpar_Class *self,
                                             const char *name);
bool midsema_class_field_is_nonstatic_data_memb(const struct midpar_Class *self,
                                                const char *name);
// returns an array of every non-static data field in self
struct midpar_VarDeclInstPVec
midsema_class_nonstatic_dfields(const struct midpar_Class *self);
struct midpar_VarDeclInstPVec
midsema_class_noninherited_nonstatic_dfields(const struct midpar_Class *self);
mid_isize midsema_class_n_nonstatic_dfields(const struct midpar_Class *self);
// if the class is a union, then every nonstatic data field is returned,
// otherwise every variant field of every anonymous union in the class is
// returned.
struct midpar_VarDeclInstPVec
midsema_class_variant_fields(const struct midpar_Class *self);
struct midpar_VarDeclInstPVec
midsema_class_nonvariant_nonstatic_dfields(const struct midpar_Class *self);
struct midpar_FuncDeclPVec
midsema_class_nonstatic_methods(const struct midpar_Class *self);
// returns NULL if the default ctor is ambiguous
struct midpar_FuncDecl *
midsema_class_default_ctor(const struct midpar_Class *self);
// returns NULL if the default ctor is ambiguous
struct midpar_FuncDecl *
midsema_class_noninherited_default_ctor(const struct midpar_Class *self);
struct midpar_FuncDeclPVec midsema_class_ctors(const struct midpar_Class *self);
struct midpar_FuncDeclPVec
midsema_class_implicit_ctors(const struct midpar_Class *self);
struct midpar_FuncDeclPVec
midsema_class_copy_ctors(const struct midpar_Class *self);
struct midpar_FuncDeclPVec
midsema_class_move_ctors(const struct midpar_Class *self);
struct midpar_FuncDecl *midsema_class_dtor(const struct midpar_Class *self);
bool midsema_class_has_explicit_ctors(const struct midpar_Class *self);
bool midsema_class_has_user_provided_ctors(const struct midpar_Class *self);
bool midsema_class_has_user_provided_default_ctor(
    const struct midpar_Class *self);
bool midsema_class_has_user_provided_dtor(const struct midpar_Class *self);
bool midsema_class_has_trivial_dtor(const struct midpar_Class *self);
// is the class a valid literal type?
bool midsema_class_is_literal(const struct midpar_Class *self);
bool midsema_class_is_aggregate(const struct midpar_Class *self);
bool midsema_class_is_union_like(const struct midpar_Class *self);
bool midsema_class_is_anonymous_union(const struct midpar_Class *self);
bool midsema_class_has_inherited_ctors(const struct midpar_Class *self);
bool midsema_class_has_virt_methods(const struct midpar_Class *self);
// a union has a variant member if it has a non-static member with a trivial
// default ctor
bool midsema_union_has_variant_member(const struct midpar_Class *self);
bool midsema_class_has_default_ctor(const struct midpar_Class *self);
bool midsema_class_is_trivially_constructible(const struct midpar_Class *self);
bool midsema_class_is_ctor_trivial(const struct midpar_FuncDecl *ctor);
bool midsema_class_has_trivial_default_ctor(const struct midpar_Class *self);
bool midsema_class_has_constexpr_default_ctor(const struct midpar_Class *self);
bool midsema_class_is_destructible(const struct midpar_Class *self,
                                   enum midpar_ClassAccess priviledge);
bool midsema_class_is_default_constructible(const struct midpar_Class *self,
                                            enum midpar_ClassAccess priviledge);
bool midsema_class_is_constexpr_default_constructible(
    const struct midpar_Class *self, enum midpar_ClassAccess priviledge);
bool midsema_class_is_constexpr_value_constructible(
    const struct midpar_Class *self, enum midpar_ClassAccess priviledge);
bool midsema_class_is_const_default_constructible(
    const struct midpar_Class *self, enum midpar_ClassAccess priviledge);
bool midsema_class_is_const_value_constructible(
    const struct midpar_Class *self, enum midpar_ClassAccess priviledge);
bool midsema_class_can_value_init(const struct midpar_Class *self,
                                  enum midpar_ClassAccess priviledge);
// out_conversion_func      - optional, set to the function holding the
//                            conversion if there is one, otherwise set to NULL.
// conversion_scope         - the scope the conversion occurs in.
// diags                    - optional.
bool midsema_class_can_implicit_convert_from(
    const struct midpar_Class *self, const struct midpar_Expr *src,
    struct midpar_FuncDecl **out_conversion_func,
    const struct midsema_Scope *conversion_scope, struct mid_DiagVec *diags);
// out_conversion_func      - optional, set to the function holding the
//                            conversion if there is one, otherwise set to NULL.
// conversion_scope         - the scope the conversion occurs in.
// diags                    - optional.
bool midsema_class_can_implicit_convert_from_ex(
    const struct midpar_Class *self, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    struct midpar_FuncDecl **out_conversion_func,
    const struct midsema_Scope *conversion_scope, struct mid_DiagVec *diags);
// out_conversion_func      - optional, set to the function holding the
//                            conversion if there is one, otherwise set to NULL.
// conversion_scope         - the scope the conversion occurs in.
bool midsema_class_can_explicit_convert_from(
    const struct midpar_Class *self, const struct midpar_Expr *src,
    struct midpar_FuncDecl **out_conversion_func,
    const struct midsema_Scope *conversion_scope, struct mid_DiagVec *diags);
// out_conversion_func      - optional, set to the function holding the
//                            conversion if there is one, otherwise set to NULL.
// conversion_scope         - the scope the conversion occurs in.
// diags                    - optional.
bool midsema_class_can_explicit_convert_from_ex(
    const struct midpar_Class *self, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    struct midpar_FuncDecl **out_conversion_func,
    const struct midsema_Scope *conversion_scope, struct mid_DiagVec *diags);
bool midsema_class_is_copyable(const struct midpar_Class *self,
                               enum midpar_ClassAccess priviledge);
bool midsema_class_is_movable(const struct midpar_Class *self,
                              enum midpar_ClassAccess priviledge);
// out_ctor                 - optional, the ctor to be used.
// diags                    - optional.
bool midsema_class_can_copy_init(const struct midpar_Class *self,
                                 const struct midpar_Expr *src,
                                 struct midpar_FuncDecl **out_ctor,
                                 const struct midsema_Scope *scope,
                                 struct mid_DiagVec *diags);
// src_tok                  - token to use for diagnostics
// out_ctor                 - optional, the ctor to be used.
// diags                    - optional.
bool midsema_class_can_copy_init_ex(const struct midpar_Class *self,
                                    const struct midpar_Type *src_type,
                                    enum midpar_ExprValueType src_val_cat,
                                    const struct midlex_Token *src_tok,
                                    struct midpar_FuncDecl **out_ctor,
                                    const struct midsema_Scope *scope,
                                    struct mid_DiagVec *diags);
// src_tok                  - token to use for diagnostics
// out_func                 - optional, the assignment overload to be used.
// diags                    - optional.
bool midsema_class_can_copy_assign(const struct midpar_Class *self,
                                   const struct midpar_Expr *src,
                                   struct midpar_FuncDecl **out_func,
                                   const struct midsema_Scope *scope,
                                   struct mid_DiagVec *diags);
// src_tok                  - token to use for diagnostics
// out_func                 - optional, the assignment overload to be used.
// diags                    - optional.
bool midsema_class_can_copy_assign_ex(const struct midpar_Class *self,
                                      const struct midpar_Type *src_type,
                                      enum midpar_ExprValueType src_val_cat,
                                      const struct midlex_Token *src_tok,
                                      struct midpar_FuncDecl **out_ctor,
                                      const struct midsema_Scope *scope,
                                      struct mid_DiagVec *diags);
// start                    - start of the direct constructor call, used for
//                            diagnostics.
// out_ctor                 - optional, the ctor to be used.
// diags                    - optional.
bool midsema_class_can_direct_init(const struct midpar_Class *self,
                                   const struct midpar_ExprSpan *args,
                                   const struct midlex_Token *start,
                                   struct midpar_FuncDecl **out_ctor,
                                   const struct midsema_Scope *scope,
                                   struct mid_DiagVec *diags);
// only examines non-explicit ctors.
// start                    - start of the direct constructor call, used for
//                            diagnostics.
// out_ctor                 - optional, the ctor to be used.
// diags                    - optional.
bool midsema_class_can_implicit_direct_init(const struct midpar_Class *self,
                                            const struct midpar_ExprSpan *args,
                                            const struct midlex_Token *start,
                                            struct midpar_FuncDecl **out_ctor,
                                            const struct midsema_Scope *scope,
                                            struct mid_DiagVec *diags);
// start                    - start of the direct constructor call, used for
//                            diagnostics.
// out_ctor                 - optional, the ctor to be used.
// diags                    - optional.
bool midsema_class_can_direct_list_init(const struct midpar_Class *self,
                                        const struct midpar_ExprSpan *args,
                                        const struct midlex_Token *start,
                                        struct midpar_FuncDecl **out_ctor,
                                        const struct midsema_Scope *scope,
                                        struct mid_DiagVec *diags);
// returns true on success, returns false on failure. fails if the field doesn't
// have a default value or if the default value isn't constexpr
// out_val        - can't be NULL.
bool midsema_class_field_default_value(const struct midpar_Class *self,
                                       const char *name,
                                       struct midlit_Value *out_val);
// implicitly declares (and defines) the special member functions as needed.
void midsema_class_implicitly_decl_special_memb_funcs(
    struct midpar_Class *self, struct midpar_Allocators *allocs);
bool midsema_class_implicit_dtor_is_deleted(const struct midpar_Class *self);
bool midsema_class_implicit_default_ctor_is_deleted(
    const struct midpar_Class *self);
// arg_dqual                - the data qualifier of the implicitly defined
//                            copy ctor's parameter
bool midsema_class_implicit_copy_ctor_is_deleted(
    const struct midpar_Class *self, struct midpar_TypeDataQual arg_dqual,
    bool implicitly_declared);
// arg_dqual                - the data qualifier of the implicitly defined
//                            move ctor's parameter
bool midsema_class_implicit_move_ctor_is_deleted(
    const struct midpar_Class *self, struct midpar_TypeDataQual arg_dqual);
// arg_dqual                - the data qualifier of the implicitly defined
//                            copy assignment's parameter
bool midsema_class_implicit_copy_assign_is_deleted(
    const struct midpar_Class *self, struct midpar_TypeDataQual arg_dqual,
    bool implicitly_declared);
// arg_dqual                - the data qualifier of the implicitly defined
//                            move assignment's parameter
bool midsema_class_implicit_move_assign_is_deleted(
    const struct midpar_Class *self, struct midpar_TypeDataQual arg_dqual);
// creates the body of a defaulted special member function
void midsema_class_define_implicit_special_memb_func(
    struct midpar_FuncDecl *func, struct midpar_Allocators *allocs);
// creates the body of a defaulted default ctor
void midsema_class_define_implicit_default_ctor(
    struct midpar_FuncDecl *ctor, struct midpar_Allocators *allocs);
// creates the body of a defaulted copy ctor
void midsema_class_define_implicit_copy_ctor(struct midpar_FuncDecl *ctor,
                                             struct midpar_Allocators *allocs);
// creates the body of a defaulted move ctor
void midsema_class_define_implicit_move_ctor(struct midpar_FuncDecl *ctor,
                                             struct midpar_Allocators *allocs);
void midsema_class_generate_closure(struct midpar_ExprLambda *lambda,
                                    struct midsema_Scope *scope,
                                    struct midpar_Allocators *allocs);

bool midsema_class_inherits_from_base(const struct midpar_Class *self,
                                      const struct midpar_Class *base);

#ifdef __cplusplus
}
#endif
