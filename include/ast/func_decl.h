#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/expr_kind.h"
#include "ast/type.h"
#include "ast/var_decl.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "sema/init_kind.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midast_FuncQuals {
    bool is_const;
    bool is_volatile;
    bool lv_ref;
    bool rv_ref;
    bool is_final;
    bool is_virtual;
    bool is_override;
    bool is_explicit;
    bool is_constexpr;
    bool is_noexcept;

    bool is_delete;  // void f() = delete;
    bool is_default; // void f() = default;
};

// represents a member intializer in a ctor
struct midast_CtorMemberInit {
    struct midast_ExprPVec args;

    const char *name;
    struct midast_VarDecl *field;

    struct midast_FuncDecl *ctor;

    enum midsema_InitKind init_kind;

    bool uses_curlies; // is the initializer list enclosed in curly brackets
                       // instead of parentheses
};
midgen_dynarray_struct_named(midast_CtorMemberInitPVec,
                             struct midast_CtorMemberInit *);

void midast_ctor_member_init_deinit(struct midast_CtorMemberInit *self);
void midast_copy_ctor_memb_init(struct midast_CtorMemberInit *dest,
                                const struct midast_CtorMemberInit *src,
                                struct midsema_Scope *dest_scope,
                                struct midast_Allocators *allocs,
                                struct mid_DiagVec *diags);

struct midast_FuncDecl {
    struct midast_Type ret; // for ctors this is the type of the
                            // class its in
    struct midast_VarDeclPVec params;
    struct midast_NodePVec nodes;
    struct midast_CtorMemberInitPVec memb_inits; // only used by ctors
    struct midast_FuncQuals quals;
    const char *name;
    struct midsema_Scope *param_scope;
    midlex_TokenIter def_start; // points to the left curly '{'
    int32_t ident_idx; // index of the identifier holding the function overload
                       // in the parent scope. -1 if there is no identifier
    enum midast_ExprKind op_overload; // the operator that got overloaded.
                                      // in the case of type cast overloads
                                      // this field is set to
                                      // MIDAST_EXPR_TYPE_CAST_OVERLOAD
    bool is_op_overload;
    bool has_def; // does this node hold the definition of the func?
    bool default_body_generated; // used by functions with with "= default;".
                                 // has the default body been generated yet?
    bool variadic;
    bool is_tor; // if true the func is either a ctor or a dtor
    bool is_dtor;
    bool has_qualified_name; // is the name of the function a qualified-id?
};
midgen_dynarray_struct_named(midast_FuncDeclPVec, struct midast_FuncDecl *);

void midast_func_decl_deinit(struct midast_FuncDecl *self);
void midast_copy_func_decl(struct midast_FuncDecl *dest,
                           const struct midast_FuncDecl *src,
                           struct midsema_Scope *dest_scope,
                           struct midast_Allocators *allocs,
                           struct mid_DiagVec *diags);
struct midsema_Scope *midast_func_parent(const struct midast_FuncDecl *func);
struct midsema_Ident *midast_func_ident(const struct midast_FuncDecl *func);

#ifdef __cplusplus
}
#endif
