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
// out_val        - can not be NULL
struct midsema_StructLit
midsema_constexpr_zero_init_struct(struct midpar_Class *struct_);
// uses the struct's constexpr default ctor
// returns true on success, false on failure.
// out_val        - can not be NULL
bool midsema_constexpr_default_init_struct(struct midpar_Class *struct_,
                                           struct midsema_StructLit *out_val);
// returns true on success, false on failure.
// out_val        - can not be NULL
bool midsema_constexpr_value_init_struct(struct midpar_Class *struct_,
                                         struct midsema_StructLit *out_val);
// returns NULL if the field couldn't be found
struct midlit_Value *
midsema_struct_lit_get_field(const struct midsema_StructLit *self,
                             const char *field);
const char *midsema_struct_lit_field_name(const struct midsema_StructLit *self,
                                          mid_isize field);
// indent is measured in spaces
void midsema_fprint_struct_lit_w_indent(FILE *out,
                                        const struct midsema_StructLit *self,
                                        int indent);
void midsema_fprint_struct_lit(FILE *out, const struct midsema_StructLit *self);
void midsema_print_struct_lit(const struct midsema_StructLit *self);

// for unions whose value are known at comp time
struct midsema_UnionLitCTInfo {
    struct midlit_Value *val;
    struct midpar_VarDeclInst *active_field;
    mid_isize active_field_idx;
};

// for unions whose value are only known at run time
struct midsema_UnionLitRTInfo {
    // nonstatic data fields. every member is a run time value
    struct midlit_Value *dfields;
    mid_isize n_dfields;
};

// can only represent unions of literal type
struct midsema_UnionLit {
    union {
        struct midsema_UnionLitCTInfo ct;
        struct midsema_UnionLitRTInfo rt;
    } info;

    struct midpar_Class *class_;

    bool is_rtval;
};

void midsema_union_lit_deinit(struct midsema_UnionLit *self);
struct midsema_UnionLit
midsema_copy_union_lit(const struct midsema_UnionLit *src);
struct midsema_UnionLit
midsema_constexpr_zero_init_union(struct midpar_Class *union_);
// uses the union's constexpr default ctor
// returns true on success, false on failure.
// out_val              - can not be NULL
bool midsema_constexpr_default_init_union(struct midpar_Class *union_,
                                          struct midsema_UnionLit *out_val);
// returns true on success, false on failure.
// out_val        - can not be NULL
bool midsema_constexpr_value_init_union(struct midpar_Class *union_,
                                        struct midsema_UnionLit *out_val);
void midsema_fprint_union_lit_w_indent(FILE *out,
                                       const struct midsema_UnionLit *self,
                                       int indent);
void midsema_fprint_union_lit(FILE *out, const struct midsema_UnionLit *self);
void midsema_print_union_lit(const struct midsema_UnionLit *self);

#ifdef __cplusplus
}
#endif
