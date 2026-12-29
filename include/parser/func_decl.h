#pragma once

#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "parser/allocator.h"
#include "parser/astvec.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/init_kind.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_FuncQuals {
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
struct midpar_CtorMemberInit {
    struct midpar_ExprPVec args;

    const char *name;
    struct midpar_VarDeclInst *field;

    struct midpar_FuncDecl *ctor;

    enum midsema_InitKind init_kind;

    bool uses_curlies; // is the initializer list enclosed in curly brackets
                       // instead of parentheses
};
midgen_dynarray_struct_named(midpar_CtorMemberInitPVec,
                             struct midpar_CtorMemberInit *);

void midpar_ctor_member_init_deinit(struct midpar_CtorMemberInit *self);
void midpar_copy_ctor_memb_init(struct midpar_CtorMemberInit *dest,
                                const struct midpar_CtorMemberInit *src,
                                struct midsema_Scope *dest_scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags);

struct midpar_FuncDecl {
    struct midpar_Type ret; // for ctors this is the type of the
                            // class its in
    struct midpar_VarDeclInstPVec params;
    struct midpar_ASTNodePVec nodes;
    struct midpar_CtorMemberInitPVec memb_inits; // only used by ctors
    struct midpar_FuncQuals quals;
    const char *name;
    struct midsema_Scope *param_scope;
    midlex_TokenIter def_start; // points to the left curly '{'
    int32_t ident_idx; // index of the identifier holding the function overload
                       // in the parent scope. -1 if there is no identifier
    enum midpar_ExprType op_overload; // the operator that got overloaded
    bool is_op_overload;
    bool has_def; // does this node hold the definition of the func?
    bool default_body_generated; // used by functions with with "= default;".
                                 // has the default body been generated yet?
    bool variadic;
    bool is_tor; // if true the func is either a ctor or a dtor
    bool is_dtor;
    bool has_qualified_name; // is the name of the function a qualified-id?
};
midgen_dynarray_struct_named(midpar_FuncDeclPVec, struct midpar_FuncDecl *);

void midpar_func_decl_deinit(struct midpar_FuncDecl *self);
void midpar_copy_func_decl(struct midpar_FuncDecl *dest,
                           const struct midpar_FuncDecl *src,
                           struct midsema_Scope *dest_scope,
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags);
struct midsema_Scope *midpar_func_parent(const struct midpar_FuncDecl *func);
struct midsema_Ident *midpar_func_ident(const struct midpar_FuncDecl *func);
// skip_init                    - if true, the initializer expression for each
//                                param that has one is skipped.
struct midpar_VarDeclInstPVec
midpar_parse_func_params(midlex_TokenIter lparen, midlex_TokenIter *out_rparen,
                         struct midpar_ASTNode *parent, bool skip_init,
                         struct midsema_Scope *scope, bool *out_variadic,
                         struct midpar_Allocators *allocs,
                         struct mid_DiagVec *diags);
// skip_def -  if true, the func definition won't be parsed, but def_start will
//             still be set to the first token of the definition and has_def
//             will still be set to true if there is a definition. used by
//             classes, which parse declarations first then definitions.
//             NOTE: if skip_def is true, midsema_typecheck_func_decl is not
//                   called
midlex_TokenIter midpar_parse_func_decl(struct midpar_FuncDecl *self,
                                        midlex_TokenIter start,
                                        struct midsema_Scope *scope,
                                        bool skip_def,
                                        struct midpar_Allocators *allocs,
                                        struct mid_DiagVec *diags);
midlex_TokenIter midpar_parse_tor(struct midpar_FuncDecl *self,
                                  midlex_TokenIter start,
                                  struct midsema_Scope *scope, bool skip_def,
                                  struct midpar_Allocators *allocs,
                                  struct mid_DiagVec *diags);

// returns the idx of the closing curly bracket or semicolon marking the end
// of the function
const struct midlex_Token *
midpar_parse_func_body(struct midpar_FuncDecl *self, midlex_TokenIter start,
                       struct midpar_Allocators *allocs,
                       struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
