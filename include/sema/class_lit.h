#pragma once

#include "ints.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// can only represent structs of literal type
struct midsema_StructLit {
    struct midpar_Class *class_;
    // non-static data fields
    struct midlit_Value *dfields;
    mid_isize n_dfields;
};

void midsema_struct_lit_deinit(struct midsema_StructLit *self);
struct midsema_StructLit
midsema_copy_struct_lit(const struct midsema_StructLit *src);
struct midsema_StructLit midsema_alloc_struct_lit(struct midpar_Class *struct_);
// constructs according to the struct's constexpr default ctor
// returns true on success, false on failure.
// out_val        - can not be NULL
bool midsema_constexpr_default_init_struct(struct midpar_Class *struct_,
                                           struct midsema_StructLit *out_val);
struct midlit_Value *
midsema_get_struct_lit_field(const struct midsema_StructLit *self,
                             const char *field);
const char *midsema_struct_lit_field_name(const struct midsema_StructLit *self,
                                          mid_isize field);
// indent is measured in spaces
void midsema_fprint_struct_lit_w_indent(FILE *out,
                                        const struct midsema_StructLit *self,
                                        int indent);
void midsema_fprint_struct_lit(FILE *out, const struct midsema_StructLit *self);
void midsema_print_struct_lit(const struct midsema_StructLit *self);

// returns NULL if the field couldn't be found
struct midlit_Value *
midsema_struct_lit_find_field(const struct midsema_StructLit *self,
                              const char *name);

// can only represent unions of literal type
struct midsema_UnionLit {
    struct midpar_Class *class_;
    struct midlit_Value *sel_val;
    struct midpar_Type *sel_type;
};

void midsema_union_lit_deinit(struct midsema_UnionLit *self);

#ifdef __cplusplus
}
#endif
