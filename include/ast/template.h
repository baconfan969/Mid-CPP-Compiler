#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "ast/expr.h"
#include "ast/type.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "sema/ident.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midast_TmpltParam;
midgen_dynarray_struct_named(midast_TmpltParamPVec, struct midast_TmpltParam *);

enum midast_TmpltArgKind {
    MIDAST_TMPLTARG_NONTYPE,
    MIDAST_TMPLTARG_TYPE,
    MIDAST_TMPLTARG_TMPLT,
};

struct midast_TmpltArg {
    union {
        struct midast_Expr non_type;
        struct midast_Type type;
        struct midsema_IdentPtr tmplt;
    };
    enum midast_TmpltArgKind kind;
};
midgen_dynarray_struct_named(midast_TmpltArgVec, struct midast_TmpltArg);

void midast_tmplt_arg_deinit(struct midast_TmpltArg *self);
struct midast_TmpltArg midast_copy_tmplt_arg(struct midast_TmpltArg *src);
struct midast_TmpltArgVec
midast_copy_tmplt_argvec(const struct midast_TmpltArgVec *src);

struct midast_TmpltInst {
    struct midast_TmpltArgVec args;
    struct midast_Node *inst;
    struct midsema_Scope *scope; // the inst node's parent scope, which is a
                                 // child of the template scope
};
midgen_dynarray_struct_named(midast_TmpltInstVec, struct midast_TmpltInst);

void midast_tmplt_inst_deinit(struct midast_TmpltInst *self);

struct midast_Tmplt {
    struct midast_TmpltInstVec insts;
    struct midast_TmpltParamPVec params;
    struct midast_Node *child;
    struct midsema_Scope *scope;
};

void midast_tmplt_deinit(struct midast_Tmplt *self);
void midast_copy_tmplt(struct midast_Tmplt *dest,
                       const struct midast_Tmplt *src,
                       struct midsema_Scope *dest_scope,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags);

enum midast_TmpltParamKind {
    MIDAST_TMPLTPARAM_NONTYPE,
    MIDAST_TMPLTPARAM_TYPE,
    MIDAST_TMPLTPARAM_TMPLT,
};

struct midast_TmpltNonTypeParam {
    struct midast_Type type;
    const char *name;
    struct midast_Expr *def_arg;
    int32_t ident_idx; // idx of the identifier in the tmplt scope
    bool variadic;
};

void midast_tmplt_non_type_param_deinit(struct midast_TmpltNonTypeParam *self);

struct midast_TmpltTypeParam {
    const char *name;
    struct midast_Type *def_arg;
    int32_t ident_idx; // idx of the identifier in the tmplt scope
    bool variadic;
};

void midast_tmplt_type_param_deinit(struct midast_TmpltTypeParam *self);

struct midast_TmpltTmpltParam {
    struct midast_Tmplt *tmplt;
    const char *name;
    struct midsema_IdentPtr def_arg;
    int32_t ident_idx; // idx of the identifier in the tmplt scope
    bool variadic;
};

void midast_tmplt_tmplt_param_deinit(struct midast_TmpltTmpltParam *self);

struct midast_TmpltParam {
    // NOTE: THIS UNION NEEDS TO GO FIRST TO ALLOW POINTER CONVERSIONS
    union {
        struct midast_TmpltNonTypeParam non_type;
        struct midast_TmpltTypeParam type;
        struct midast_TmpltTmpltParam tmplt;
    };
    enum midast_TmpltParamKind kind;
};

void midast_tmplt_param_deinit(struct midast_TmpltParam *self);
void midast_copy_tmplt_param(struct midast_TmpltParam *dest,
                             const struct midast_TmpltParam *src,
                             struct midsema_Scope *dest_scope,
                             struct midast_Allocators *allocs,
                             struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
