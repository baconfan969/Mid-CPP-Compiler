#pragma once

#include "ident.h"
#include "lexer/token.h"
#include "parser/allocator.h"
#include "parser/type.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_ASTNode;
struct midpar_ExprLambda;

enum midsema_ScopeType {
    MIDSEMA_SCOPETYPE_ROOT,
    MIDSEMA_SCOPETYPE_FUNC,
    MIDSEMA_SCOPETYPE_FUNC_PARAMS,
    MIDSEMA_SCOPETYPE_CLASS,
    MIDSEMA_SCOPETYPE_ENUM,
    MIDSEMA_SCOPETYPE_NAMESPACE,
    MIDSEMA_SCOPETYPE_BLOCK,
    MIDSEMA_SCOPETYPE_TEMPLATE,
    MIDSEMA_SCOPETYPE_TEMPLATE_INST,
};

midgen_dynarray_struct_named(midsema_ScopePVec, struct midsema_Scope *);
struct midsema_Scope {
    struct midsema_IdentVec idents; // NOTE: be careful about ptr invalidation
    struct midsema_ScopePVec childs;
    struct midsema_Scope *parent;
    struct midpar_ASTNode *node;
    enum midsema_ScopeType type;
};

void midsema_scope_deinit(struct midsema_Scope *self);
void midsema_copy_scope(struct midsema_Scope *dest,
                        const struct midsema_Scope *src,
                        struct midsema_Scope *dest_parent,
                        struct midpar_Allocators *allocs);
struct midsema_Scope midsema_create_empty_scope(enum midsema_ScopeType type,
                                                struct midsema_Scope *parent,
                                                struct midpar_ASTNode *node);
// allocates and creates an empty scope
struct midsema_Scope *midsema_create_scope(struct midsema_Scope *parent,
                                           struct midpar_ASTNode *node,
                                           struct midpar_Allocators *allocs,
                                           enum midsema_ScopeType type);

// RNCE - Root, Namespace, Class or Enum
bool midsema_is_rnce_scope(enum midsema_ScopeType type);
// RNCE - Root, Namespace, Class or Enum
// returns self if it itself is an RNCE scope
const struct midsema_Scope *
midsema_closest_rnce_scope_const(const struct midsema_Scope *self);
// RNCE - Root, Namespace, Class or Enum
// returns self if it itself is an RNCE scope
struct midsema_Scope *midsema_closest_rnce_scope(struct midsema_Scope *self);

const struct midsema_Scope *
midsema_closest_scope_of_type_const(const struct midsema_Scope *self,
                                    const enum midsema_ScopeType *types,
                                    mid_isize n);
struct midsema_Scope *
midsema_closest_scope_of_type(struct midsema_Scope *self,
                              const enum midsema_ScopeType *types, mid_isize n);

struct midsema_Ident *midsema_find_ident(const struct midsema_Scope *scope,
                                         const char *name);
struct midsema_Ident *
midsema_find_local_ident(const struct midsema_Scope *scope, const char *name);

struct midsema_IdentPtrVec
midsema_find_overloads(const struct midsema_Scope *scope, const char *name);

bool midsema_is_type_name(const struct midsema_Scope *scope, const char *name);
bool midsema_is_namespace_name(const struct midsema_Scope *scope,
                               const char *name);
bool midsema_get_ident_type(const struct midsema_Ident *ident,
                            struct midpar_Type *out_type);
bool midsema_get_name_type(struct midsema_Scope *scope, const char *name,
                           struct midpar_Type *out_type);
struct midpar_Type midsema_get_tok_type(struct midsema_Scope *scope,
                                        const struct midlex_Token *tok);

// if the scope already has an identifier of the same name, nothing is added and
// the old identifier is returned
// ident->parent is changed to scope
struct midsema_Ident *midsema_add_ident(struct midsema_Scope *scope,
                                        struct midsema_Ident *ident);
// same as midsema_add_ident but adds a copy of the ident instead
// ident's copy's parent is changed to scope
struct midsema_Ident *midsema_add_ident_copy(struct midsema_Scope *scope,
                                             const struct midsema_Ident *ident,
                                             bool copy_ident_scopes,
                                             struct midpar_Allocators *allocs);
// returns 0 on success, returns 1 if the identifier already has a declaration
int32_t midsema_add_ident_def(struct midsema_Scope *scope, const char *name,
                              struct midpar_ASTNode *def);

// returns NULL if it doesn't have one
const char *midsema_scope_name(const struct midsema_Scope *scope);

// diags                    - optional
// is_definition            - if true, func is marked as holding the definition
//                            of the identifier.
void midsema_add_func_to_scope(struct midsema_Scope *scope,
                               struct midpar_FuncDecl *func, bool is_definition,
                               struct mid_DiagVec *diags);
// if an identifier of the same name already exists, a pointer to it is
// returned, otherwise returns NULL.
struct midsema_Ident *midsema_add_var_to_scope(struct midpar_VarDeclInst *var,
                                               struct midsema_Scope *scope);
void midsema_add_tmplt_params_to_scope(struct midsema_Scope *scope,
                                       const struct midsema_Scope *tmplt);
// sets the func's def scope and returns it as well
struct midsema_Scope *
midsema_setup_func_def_scope(struct midpar_FuncDecl *self,
                             struct midpar_Allocators *allocs);
// sets the lambda's def scope and returns it as well
void midsema_setup_lambda_def_scope(struct midpar_ExprLambda *lambda,
                                    struct midsema_Scope *parent,
                                    struct midpar_Allocators *allocs);

// returns the class "this" refers to. if "this" can't be accessed in the scope,
// an appropriate error is logged and the function returns NULL
// tok                      - the token to refer to for diagnostics.
// out_dquals               - optional, the data qualifiers of "*this" in
//                            the scope.
// diags                    - optional.
// add_implicit_capture     - should "this" be added to the implicit capture
//                            lists of lambdas along the way as needed?
struct midpar_Class *
midsema_get_this_class(const struct midsema_Scope *scope,
                       const struct midlex_Token *tok,
                       struct midpar_TypeDataQual *out_dquals,
                       struct mid_DiagVec *diags, bool add_implicit_capture);

#ifdef __cplusplus
}
#endif
