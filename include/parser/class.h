#pragma once

#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "parser/allocator.h"
#include "parser/astvec.h"
#include "sema/ident.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

enum midpar_ClassType {
    MIDPAR_CLASSTYPE_CLASS,
    MIDPAR_CLASSTYPE_STRUCT,
    MIDPAR_CLASSTYPE_UNION,
};

const char *midpar_class_type_to_str(enum midpar_ClassType type);

enum midpar_ClassAccess {
    MIDPAR_CLASSACCESS_PUBLIC,
    MIDPAR_CLASSACCESS_PRIVATE,
    MIDPAR_CLASSACCESS_PROTECTED,
};

const char *midpar_class_access_to_str(enum midpar_ClassAccess access);

struct midpar_Class;
midgen_dynarray_struct_named(midpar_ClassPVec, struct midpar_Class *);

// classes, structs and unions
struct midpar_Class {
    struct midpar_ASTNodePVec childs;
    struct midpar_ASTNodePVec pub_childs;  // public
    struct midpar_ASTNodePVec priv_childs; // private
    struct midpar_ASTNodePVec prot_childs; // protected

    struct midpar_ClassPVec bases; // classes this class directly inherits from
                                   // specifically points to their definitions
    struct midpar_ClassPVec virt_bases; // every virtual base class. also points
                                        // to their definitions
    struct midpar_VarDecl *var;         // a class declaration can also act
                                        // as a variable declaration:
                                        // class A {...} x, *y, *const z;
                                        // TODO: add support for func decls too
    const char *name;

    // the field holding the captured this type if the class is a closure,
    // otherwise NULL.
    struct midpar_VarDeclInst *closure_this_field;

    midlex_TokenIter def_start; // the left curly '{'
    struct midsema_IdentPtr ident;
    enum midpar_ClassType type;
    bool has_def;
    bool is_closure;
};

void midpar_class_deinit(struct midpar_Class *self);
void midpar_copy_class(struct midpar_Class *dest,
                       const struct midpar_Class *src,
                       struct midsema_Scope *dest_scope,
                       struct midpar_Allocators *allocs,
                       struct mid_DiagVec *diags);
struct midsema_Scope *midpar_class_parent(const struct midpar_Class *self);
struct midsema_Scope *midpar_class_scope(const struct midpar_Class *self);
// returns the end of the class
midlex_TokenIter midpar_parse_class(struct midpar_Class *self,
                                    struct midsema_Scope *scope,
                                    midlex_TokenIter start, bool skip_def,
                                    struct midpar_Allocators *allocs,
                                    struct mid_DiagVec *diags);
void midpar_parse_class_def(struct midpar_Class *self,
                            struct midsema_Scope *scope,
                            struct midpar_Allocators *allocs,
                            struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
