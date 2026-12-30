#pragma once

#include "diag.h"
#include "generics/dynarray.h"

#ifdef __cplusplus
extern "C" {
#endif

midgen_dynarray_struct_named(midast_NodePVec, struct midast_Node *);

struct midast_Allocators;
struct midsema_Scope;

struct midast_NodePVec midast_copy_node_vec(const struct midast_NodePVec *src,
                                            struct midast_Node *dest_parent,
                                            struct midsema_Scope *dest_scope,
                                            struct midast_Allocators *allocs,
                                            struct mid_DiagVec *diags);

#ifdef __cplusplus
}
#endif
