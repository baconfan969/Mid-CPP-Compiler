#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/var_decl.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "sema/ident.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

enum midast_ClassKind {
    MIDAST_CLASS_CLASS,
    MIDAST_CLASS_STRUCT,
    MIDAST_CLASS_UNION,
};

const char *midast_class_kind_to_str(enum midast_ClassKind type);

enum midast_ClassAccess {
    MIDAST_CLASSACCESS_PUBLIC,
    MIDAST_CLASSACCESS_PRIVATE,
    MIDAST_CLASSACCESS_PROTECTED,
};

const char *midast_class_access_to_str(enum midast_ClassAccess access);

midgen_dynarray_struct_named(midast_ClassPVec, struct midast_Class *);

// classes, structs and unions
struct midast_Class {
    struct midast_NodePVec childs;
    struct midast_NodePVec pub_childs;  // public
    struct midast_NodePVec priv_childs; // private
    struct midast_NodePVec prot_childs; // protected

    struct midast_ClassPVec bases; // classes this class directly inherits from
                                   // specifically points to their definitions
    struct midast_ClassPVec virt_bases; // every virtual base class. also points
                                        // to their definitions
    struct midast_VarDeclPVec decl_list; // a class declaration can also act
                                         // as a variable declaration:
                                         // class A {...} x, *y, *const z;
                                         // TODO: add support for func decls too
    const char *name;

    // the field holding the captured this type if the class is a closure,
    // otherwise NULL.
    struct midast_VarDecl *closure_this_field;

    midlex_TokenIter def_start; // the left curly '{'
    struct midsema_IdentPtr ident;
    enum midast_ClassKind kind;
    bool has_def;
    bool is_closure;
};

void midast_class_deinit(struct midpar_Class *self);
void midast_copy_class(struct midpar_Class *dest,
                       const struct midpar_Class *src,
                       struct midsema_Scope *dest_scope,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags);
struct midsema_Scope *midast_class_parent(const struct midpar_Class *self);
struct midsema_Scope *midast_class_scope(const struct midpar_Class *self);

#ifdef __cplusplus
}
#endif
