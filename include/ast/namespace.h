#pragma once

#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "diag.h"
#include "sema/ident.h"
#include "sema/scope.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midast_Namespace {
    struct midsema_IdentPtr ident;
    struct midast_NodePVec childs;
    struct midsema_Scope *scope;
    const char *name; // NULL for anonymous namespaces
};

void midast_namespace_deinit(struct midast_Namespace *self);
void midast_copy_namespace(struct midast_Namespace *dest,
                           const struct midast_Namespace *src,
                           struct midsema_Scope *dest_scope,
                           struct midast_Allocators *allocs,
                           struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
