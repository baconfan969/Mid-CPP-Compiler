#include "sema/class_lit.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "literal.h"
#include "mid_alloc.h"
#include "parser/var_decl.h"
#include "sema/class.h"
#include <string.h>

void midsema_struct_lit_deinit(struct midsema_StructLit *self)
{
    for (mid_isize i = 0; i < self->n_dfields; ++i)
        midlit_value_deinit(&self->dfields[i]);
    free(self->dfields);
}

static struct midsema_StructLit alloc_struct_lit(struct midpar_Class *struct_,
                                                 mid_isize n_dfields)
{
    struct midsema_StructLit ret = {};
    ret.class_ = struct_;
    ret.n_dfields = n_dfields;
    ret.dfields = mid_calloc(ret.n_dfields, sizeof(*ret.dfields));

    for (mid_isize i = 0; i < ret.n_dfields; ++i) {
        ret.dfields[i].raw_info_kind = MIDLIT_VALUE_INFO_STRUCT;
        ret.dfields[i].raw_info.struct_ = midlit_get_struct_info(&ret);
    }

    return ret;
}

struct midsema_StructLit midsema_alloc_struct_lit(struct midpar_Class *struct_)
{
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(struct_);

    struct midsema_StructLit ret = alloc_struct_lit(struct_, dfields.len);

    midgen_dyndeinit(&dfields);
    return ret;
}

struct midsema_StructLit
midsema_copy_struct_lit(const struct midsema_StructLit *src)
{
    struct midsema_StructLit dst = *src;
    if (src->n_dfields == 0)
        return dst;

    dst.dfields = mid_calloc(src->n_dfields, sizeof(*dst.dfields));

    for (mid_isize i = 0; i < src->n_dfields; ++i) {
        dst.dfields[i] = midlit_copy_value(&src->dfields[i]);
        dst.dfields[i].raw_info_kind = MIDLIT_VALUE_INFO_STRUCT;
        dst.dfields[i].raw_info.struct_ = midlit_get_struct_info(&dst);
    }

    return dst;
}

bool midsema_constexpr_default_init_struct(struct midpar_Class *struct_,
                                           struct midsema_StructLit *out_val)
{
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(struct_);

    *out_val = alloc_struct_lit(struct_, dfields.len);

    bool failed = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        if (!midsema_class_field_default_value(struct_, dfields.arr[i]->name,
                                               &out_val->dfields[i])) {
            failed = true;
            break;
        }

        out_val->dfields[i].raw_info_kind = MIDLIT_VALUE_INFO_STRUCT;
        out_val->dfields[i].raw_info.struct_ = midlit_get_struct_info(out_val);
    }

    if (failed) {
        midsema_struct_lit_deinit(out_val);
        *out_val = (struct midsema_StructLit){};
    }

    midgen_dyndeinit(&dfields);
    return !failed;
}

struct midlit_Value *
midsema_struct_lit_get_field(const struct midsema_StructLit *self,
                             const char *field)
{
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self->class_);

    mid_isize i;
    for (i = 0; i < dfields.len; ++i) {
        if (!strcmp(dfields.arr[i]->name, field))
            break;
    }

    midgen_dyndeinit(&dfields);
    if (i < self->n_dfields)
        return &self->dfields[i];
    else
        return nullptr;
}

const char *midsema_struct_lit_field_name(const struct midsema_StructLit *self,
                                          mid_isize field)
{
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self->class_);
    assert(field >= 0 && field < dfields.len);

    const char *name = dfields.arr[field]->name;

    midgen_dyndeinit(&dfields);
    return name;
}

static void print_indent(FILE *out, int indent)
{
    for (int i = 0; i < indent; ++i)
        fputc(' ', out);
}

void midsema_fprint_struct_lit_w_indent(FILE *out,
                                        const struct midsema_StructLit *self,
                                        int indent)
{
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self->class_);

    print_indent(out, indent);
    fprintf(out, "struct '%s' {\n",
            self->class_->name ? self->class_->name : "(anonymous)");

    for (mid_isize i = 0; i < dfields.len; ++i) {
        print_indent(out, indent + 4);
        fprintf(out, "'%s' = ", dfields.arr[i]->name);
        if (midlit_kind(&self->dfields[i]) == MIDLIT_VALUE_STRUCT)
            midsema_fprint_struct_lit_w_indent(
                out, &midlit_v(&self->dfields[i])->struct_, indent + 4);
        else if (midlit_kind(&self->dfields[i]) == MIDLIT_VALUE_UNION)
            midsema_fprint_union_lit_w_indent(
                out, &midlit_v(&self->dfields[i])->union_, indent + 4);
        else
            midlit_fprint(out, &self->dfields[i]);
        fprintf(out, "\n");
    }

    print_indent(out, indent);
    fprintf(out, "}");

    midgen_dyndeinit(&dfields);
}

void midsema_fprint_union_lit_w_indent(FILE *out,
                                       const struct midsema_UnionLit *self,
                                       int indent)
{
    print_indent(out, indent);
    fprintf(out, "union '%s' {\n",
            self->class_->name ? self->class_->name : "(anonymous)");

    print_indent(out, indent + 4);
    if (self->is_rtval) {
        fprintf(out, "(runtime field)\n");
    } else {
        fprintf(out, "'%s' = ", self->info.ct.active_field->name);

        if (midlit_kind(self->info.ct.val) == MIDLIT_VALUE_STRUCT)
            midsema_fprint_struct_lit_w_indent(
                out, &midlit_v(self->info.ct.val)->struct_, indent + 4);
        else if (midlit_kind(self->info.ct.val) == MIDLIT_VALUE_UNION)
            midsema_fprint_union_lit_w_indent(
                out, &midlit_v(self->info.ct.val)->union_, indent + 4);
        else
            midlit_fprint(out, self->info.ct.val);

        fprintf(out, "\n");
    }

    print_indent(out, indent);
    fprintf(out, "}");
}

void midsema_fprint_struct_lit(FILE *out, const struct midsema_StructLit *self)
{
    midsema_fprint_struct_lit_w_indent(out, self, 0);
}

void midsema_print_struct_lit(const struct midsema_StructLit *self)
{
    midsema_fprint_struct_lit(stdout, self);
}

void midsema_union_lit_deinit(struct midsema_UnionLit *self)
{
    if (self->is_rtval) {
        for (mid_isize i = 0; i < self->info.rt.n_dfields; ++i)
            midlit_value_deinit(&self->info.rt.dfields[i]);
        free(self->info.rt.dfields);
    } else {
        midlit_value_deinit(self->info.ct.val);
        free(self->info.ct.val);
    }
}

struct midsema_UnionLit
midsema_copy_union_lit(const struct midsema_UnionLit *src)
{
    struct midsema_UnionLit dst = *src;

    if (src->is_rtval) {
        dst.info.rt.dfields =
            mid_malloc(dst.info.rt.n_dfields * sizeof(*dst.info.rt.dfields));

        for (mid_isize i = 0; i < src->info.rt.n_dfields; ++i)
            dst.info.rt.dfields[i] =
                midlit_copy_value(&src->info.rt.dfields[i]);
    } else {
        dst.info.ct.val = mid_malloc(sizeof(*dst.info.ct.val));
        *dst.info.ct.val = midlit_copy_value(src->info.ct.val);
    }

    return dst;
}

bool midsema_constexpr_default_init_union(struct midpar_Class *union_,
                                          struct midsema_UnionLit *out_val)
{
    // *out_val = midsema_alloc_union_lit(union_);
    *out_val = (struct midsema_UnionLit){.class_ = union_, .is_rtval = false};
    out_val->info.ct.val = mid_calloc(1, sizeof(*out_val->info.ct.val));

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(union_);

    bool failed = false;
    bool found_active_field = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midlit_Value tmp;

        if (!midsema_class_field_default_value(union_, dfields.arr[i]->name,
                                               &tmp))
            continue;

        // there cant be multiple active fields
        if (found_active_field) {
            failed = true;
            midlit_value_deinit(&tmp);
            break;
        }

        found_active_field = true;

        out_val->info.ct.active_field_idx = i;
        out_val->info.ct.active_field = dfields.arr[i];

        *out_val->info.ct.val = tmp;
        out_val->info.ct.val->raw_info_kind = MIDLIT_VALUE_INFO_UNION;
        out_val->info.ct.val->raw_info.union_ = midlit_get_union_info(out_val);
    }

    if (!found_active_field)
        failed = true;

    if (failed) {
        midsema_union_lit_deinit(out_val);
        *out_val = (struct midsema_UnionLit){};
    }
    midgen_dyndeinit(&dfields);
    return !failed;
}

void midsema_fprint_union_lit(FILE *out, const struct midsema_UnionLit *self)
{
    midsema_fprint_union_lit_w_indent(out, self, 0);
}

void midsema_print_union_lit(const struct midsema_UnionLit *self)
{
    midsema_fprint_union_lit(stdout, self);
}
