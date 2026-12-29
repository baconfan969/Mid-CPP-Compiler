#pragma once

#include "allocator.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "parser/expr_vec.h"
#include "sema/init_kind.h"
#include "sema/scope.h"
#include "sema/storage_duration.h"
#include "type.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_VarDecl;

struct midpar_VarDeclInstFlags {
    enum midsema_StorageDuration storage;
};

struct VarDeclInstInit {
    struct midpar_Expr *expr;
    midlex_TokenIter start; // points to the first token of the
                            // initialization expr if there is one
};

struct VarDeclInstInitList {
    struct midpar_ExprPVec args;
    bool braced; // does the initializer list use curly braces
                 // instead of parentheses
};

struct midpar_VarDeclInst {
    struct midpar_Type type;
    struct midsema_IdentPtr ident;
    const char *name;
    struct midlit_Value *constexpr_val; // used by constexpr and static
                                        // variables. NULL otherwise.

    struct midpar_FuncDecl *ctor;

    union {
        // used if uses_init_list is false
        struct VarDeclInstInit init;

        // used if uses_init_list is true
        struct VarDeclInstInitList init_list;
    };

    struct midpar_VarDeclInstFlags flags;

    enum midsema_InitKind init_kind;

    bool uses_init_list;
    bool typechecked;
};
midgen_dynarray_struct_named(midpar_VarDeclInstPVec,
                             struct midpar_VarDeclInst *);

void midpar_var_decl_inst_deinit(struct midpar_VarDeclInst *self);
void midpar_copy_var_decl_inst(struct midpar_VarDeclInst *dest,
                               const struct midpar_VarDeclInst *src,
                               struct midsema_Scope *dest_scope,
                               struct midpar_Allocators *allocs,
                               struct mid_DiagVec *diags);

struct midpar_VarDecl {
    struct midpar_VarDeclInstPVec insts;
};
midgen_dynarray_struct_named(midpar_VarDeclVec, struct midpar_VarDecl);
midgen_dynarray_struct_named(midpar_VarDeclPVec, struct midpar_VarDecl *);

void midpar_var_decl_deinit(struct midpar_VarDecl *self);
void midpar_copy_var_decl(struct midpar_VarDecl *dest,
                          const struct midpar_VarDecl *src,
                          struct midsema_Scope *dest_scope,
                          struct midpar_Allocators *allocs,
                          struct mid_DiagVec *diags);

struct midpar_ParseVarDeclFlags {
    bool add_to_scope; // if true, the variable is added as an identifier in
                       // the passed scope.
    bool single_inst;  // if true, the declaration is parsed under the
                       // assumption that it only declares a single instance.
                       // this is the case for stuff like function parameters.
    bool skip_init;    // if true, the var initializer won't be parsed, but
                       // init_start will still be set to the first token of
                       // the initializer if there is one.
};

midlex_TokenIter midpar_parse_var_decl(
    struct midpar_VarDecl *self, midlex_TokenIter start,
    const enum midlex_TokenType *end_types, mid_isize n_end_types,
    struct midpar_ParseVarDeclFlags flags, struct midsema_Scope *scope,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags);
// node     - ignored if add_to_scope is false.
midlex_TokenIter midpar_parse_var_decl_inst(
    struct midpar_VarDeclInst *self, midlex_TokenIter start,
    const enum midlex_TokenType *end_types, mid_isize n_end_types,
    const struct midpar_Type *base, struct midsema_Scope *scope,
    struct midpar_ParseVarDeclFlags flags, struct midpar_Allocators *allocs,
    struct mid_DiagVec *diags);
midlex_TokenIter midpar_parse_var_decl_inst_list(
    midlex_TokenIter start, const enum midlex_TokenType *end_types,
    mid_isize n_end_types, const struct midpar_Type *base,
    struct midpar_VarDeclInstPVec *insts, struct midpar_VarDecl *decl,
    struct midsema_Scope *scope, struct midpar_ParseVarDeclFlags flags,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags);

// expr_prealloced        - if true, inst->init.expr is assumed to be
//                          preallocated to a valid ptr.
midlex_TokenIter midpar_parse_var_decl_inst_def(
    struct midpar_VarDeclInst *inst, struct midsema_Scope *scope,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags);
void midpar_parse_var_decl_def(struct midpar_VarDecl *decl,
                               struct midsema_Scope *scope,
                               struct midpar_Allocators *allocs,
                               struct mid_DiagVec *diags);

struct midpar_VarDeclInst *
midpar_decl_inst_of_name(const struct midpar_VarDecl *decl, const char *name);

#ifdef __cplusplus
}
#endif
