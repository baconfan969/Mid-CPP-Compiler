#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/expr_vec.h"
#include "ast/type.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "sema/init_kind.h"
#include "sema/scope.h"
#include "sema/storage_duration.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midast_VarDeclFlags {
    enum midsema_StorageDuration storage;
};

struct midast_VarDeclCopyInit {
    struct midast_Expr *expr;
    midlex_TokenIter start; // points to the first token of the
                            // initialization expr if there is one
};

struct midast_VarDeclInitList {
    struct midast_ExprPVec args;
    bool braced; // does the initializer list use curly braces
                 // instead of parentheses
};

struct midast_VarDecl {
    struct midast_Type type;
    struct midsema_IdentPtr ident;
    const char *name;
    struct midlit_Value *constexpr_val; // used by constexpr and static
                                        // variables. NULL otherwise.

    struct midast_FuncDecl *ctor;

    union {
        // used if uses_init_list is false
        struct midast_VarDeclCopyInit init;

        // used if uses_init_list is true
        struct midast_VarDeclInitList init_list;
    };

    struct midast_VarDeclFlags flags;

    enum midsema_InitKind init_kind;

    bool uses_init_list;
    bool typechecked;
};
midgen_dynarray_struct_named(midast_VarDeclPVec, struct midast_VarDecl *);

void midast_var_decl_inst_deinit(struct midast_VarDecl *self);
void midast_copy_var_decl_inst(struct midast_VarDecl *dest,
                               const struct midast_VarDecl *src,
                               struct midsema_Scope *dest_scope,
                               struct midast_Allocators *allocs,
                               struct mid_DiagVec *diags);
struct midast_VarDeclPVec midast_copy_var_vec(
    const struct midast_VarDeclPVec *src, struct midast_Node *dest_parent,
    struct midsema_Scope *dest_scope, struct midast_Allocators *allocs,
    struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
