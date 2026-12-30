#pragma once

// TODO: implement enums

#include "ast/ast_vec.h"
#include "diag.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midast_Enum {
    struct midast_NodePVec nodes;
    const char *name;
    bool scoped;
};

void midast_enum_deinit(struct midast_Enum *self);
void midast_copy_enum(struct midast_Enum *dest, const struct midast_Enum *src,
                      struct midsema_Scope *dest_scope,
                      struct midast_Allocators *allocs,
                      struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
