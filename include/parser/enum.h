#pragma once

#include "diag.h"
#include "parser/astvec.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_Enum {
    struct midpar_ASTNodePVec nodes;
    const char *name;
    bool is_enumclass;
};

void midpar_enum_deinit(struct midpar_Enum *self);
void midpar_copy_enum(struct midpar_Enum *dest, const struct midpar_Enum *src,
                      struct midsema_Scope *dest_scope,
                      struct midpar_Allocators *allocs,
                      struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
