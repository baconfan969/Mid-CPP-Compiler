#include "literal.h"
#include "apfloat.h"
#include "apint.h"
#include "cmd.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/ast.h"
#include "parser/class.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/class.h"
#include "sema/class_lit.h"
#include "sema/ident.h"
#include "sema/type.h"
#include "types.h"
#include "utf8.h"
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>

void midlit_array_deinit(struct midlit_Array *self)
{
    for (uint_least64_t i = 0; i < self->len; ++i) {
        midlit_value_deinit(&self->elems[i]);
    }
    free(self->elems);
}

void midlit_value_deinit(struct midlit_Value *self)
{
    switch (self->raw_kind) {
    case MIDLIT_VALUE_NONE:
        break;

    case MIDLIT_VALUE_SIGNED_INT:
    case MIDLIT_VALUE_UNSIGNED_INT:
        if (!self->is_rtval)
            midint_deinit(&self->raw_v.i);
        break;

    case MIDLIT_VALUE_FLOAT:
        if (!self->is_rtval)
            midflt_deinit(&self->raw_v.flt);
        break;

    case MIDLIT_VALUE_STR:
        break;

    case MIDLIT_VALUE_ARRAY:
        midlit_array_deinit(&self->raw_v.arr);
        break;

    case MIDLIT_VALUE_PTR:
        break;

    case MIDLIT_VALUE_STRUCT:
        midsema_struct_lit_deinit(&self->raw_v.struct_);
        break;

    case MIDLIT_VALUE_UNION:
        midsema_union_lit_deinit(&self->raw_v.union_);
        break;

    case MIDLIT_VALUE_REF:
        midlit_ref_deinit(&self->raw_v.ref);
        break;
    }
}

static bool str_type_signed(enum midlit_StringType type)
{
    if (type == MIDLIT_STRINGTYPE_CHAR)
        return midtype_char_signed;
    else if (type == MIDLIT_STRINGTYPE_WCHAR)
        return midtype_wchar_signed;
    else
        return false;
}

struct midlit_ValueArrInfo midlit_get_str_arr_info(struct midlit_String *self)
{
    // len is self->len + 1 cuz we gotta account for the null terminator
    return (struct midlit_ValueArrInfo){
        .len = self->len + 1, .elems = self->nums, .kind = MIDLIT_VALUE_STR};
}

struct midlit_ValueArrInfo midlit_get_arr_info(struct midlit_Array *self)
{
    return (struct midlit_ValueArrInfo){
        .len = self->len, .elems = self->elems, .kind = MIDLIT_VALUE_ARRAY};
}

struct midlit_ValueStructInfo
midlit_get_struct_info(struct midsema_StructLit *self)
{
    return (struct midlit_ValueStructInfo){.class_ = self->class_,
                                           .dfields = self->dfields,
                                           .n_dfields = self->n_dfields};
}

struct midlit_ValueUnionInfo
midlit_get_union_info(struct midsema_UnionLit *self)
{
    struct midlit_ValueUnionInfo ret = {.class_ = self->class_,
                                        .is_rtval = self->is_rtval};

    if (ret.is_rtval) {
        ret.info.rt.dfields = self->info.rt.dfields;
        ret.info.rt.n_dfields = self->info.rt.n_dfields;
    } else {
        ret.info.ct.active_field = self->info.ct.active_field;
        ret.info.ct.active_field_idx = self->info.ct.active_field_idx;
    }

    return ret;
}

void midlit_setup_string_nums(struct midlit_String *self)
{
    self->nums = mid_calloc((self->len + 1), sizeof(*self->nums));

    bool is_signed = str_type_signed(self->type);
    enum midlit_ValueKind kind =
        is_signed ? MIDLIT_VALUE_SIGNED_INT : MIDLIT_VALUE_UNSIGNED_INT;
    int32_t bits = midlit_strtype_char_size(self->type) * 8;

    for (uint_least64_t i = 0; i < self->len; ++i) {
        self->nums[i].raw_kind = kind;
        self->nums[i].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
        self->nums[i].raw_info.arr = midlit_get_str_arr_info(self);

        switch (self->type) {
        case MIDLIT_STRINGTYPE_CHAR:
            self->nums[i].raw_v.i = midint_init(bits, self->c[i], is_signed);
            break;

        case MIDLIT_STRINGTYPE_WCHAR:
            self->nums[i].raw_v.i = midint_init(bits, self->wc[i], is_signed);
            break;

        case MIDLIT_STRINGTYPE_CHAR16:
            self->nums[i].raw_v.i = midint_init(bits, self->c16[i], is_signed);
            break;

        case MIDLIT_STRINGTYPE_CHAR32:
            self->nums[i].raw_v.i = midint_init(bits, self->c32[i], is_signed);
            break;
        }
    }

    self->nums[self->len].raw_kind = kind;
    self->nums[self->len].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
    self->nums[self->len].raw_info.arr = midlit_get_str_arr_info(self);
    self->nums[self->len].raw_v.i = midint_zero(bits);
}

struct midlit_Array midlit_copy_array(const struct midlit_Array *src)
{
    struct midlit_Array dest = *src;
    dest.elems = mid_malloc(src->len * sizeof(*dest.elems));

    for (uint_least64_t i = 0; i < src->len; ++i) {
        dest.elems[i] = midlit_copy_value(&src->elems[i]);
        dest.elems[i].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
        dest.elems[i].raw_info.arr = midlit_get_arr_info(&dest);
    }

    return dest;
}

struct midlit_Ptr midlit_copy_ptr(const struct midlit_Ptr *src)
{
    struct midlit_Ptr dest = *src;

    return dest;
}

struct midlit_Ptr midlit_null_ptr()
{
    return (struct midlit_Ptr){.raw_val = nullptr,
                               .idx_used = false,
                               .past_end = false,
                               .is_null = true};
}

struct midlit_Value midlit_copy_value(const struct midlit_Value *src)
{
    struct midlit_Value ret = {.raw_kind = midlit_kind(src),
                               .is_rtval = src->is_rtval};

    switch (midlit_kind(src)) {
    case MIDLIT_VALUE_NONE:
        break;

    case MIDLIT_VALUE_SIGNED_INT:
    case MIDLIT_VALUE_UNSIGNED_INT:
        if (!ret.is_rtval)
            ret.raw_v.i = midint_copy(&midlit_v(src)->i);
        break;

    case MIDLIT_VALUE_FLOAT:
        if (!ret.is_rtval)
            ret.raw_v.flt = midflt_copy(&midlit_v(src)->flt);
        break;

    case MIDLIT_VALUE_STR:
        ret.raw_v.str = midlit_v(src)->str;
        break;

    case MIDLIT_VALUE_ARRAY:
        ret.raw_v.arr = midlit_copy_array(&midlit_v(src)->arr);
        break;

    case MIDLIT_VALUE_PTR:
        if (!ret.is_rtval)
            ret.raw_v.ptr = midlit_copy_ptr(&midlit_v(src)->ptr);
        break;

    case MIDLIT_VALUE_STRUCT:
        ret.raw_v.struct_ = midsema_copy_struct_lit(&midlit_v(src)->struct_);
        break;

    case MIDLIT_VALUE_UNION:
        ret.raw_v.union_ = midsema_copy_union_lit(&midlit_v(src)->union_);
        break;

    case MIDLIT_VALUE_REF:
        MID_CRASH("cant directly copy a reference");
    }

    return ret;
}

int midlit_strtype_char_size(enum midlit_StringType type)
{
    switch (type) {
    case MIDLIT_STRINGTYPE_CHAR:
        return midtype_char_size;

    case MIDLIT_STRINGTYPE_WCHAR:
        return midtype_wchar_size;

    case MIDLIT_STRINGTYPE_CHAR16:
        return 2;

    case MIDLIT_STRINGTYPE_CHAR32:
        return 4;
    }
}

void midlit_string_deinit(struct midlit_String *self)
{
    switch (self->type) {
    case MIDLIT_STRINGTYPE_CHAR:
        free(self->c);
        break;

    case MIDLIT_STRINGTYPE_WCHAR:
        free(self->wc);
        break;

    case MIDLIT_STRINGTYPE_CHAR16:
        free(self->c16);
        break;

    case MIDLIT_STRINGTYPE_CHAR32:
        free(self->c32);
        break;
    }

    for (uint_least64_t i = 0; i <= self->len; ++i) {
        midlit_value_deinit(&self->nums[i]);
    }
    free(self->nums);
}

struct midlit_Value *midlit_deref_ptr(const struct midlit_Ptr *self)
{
    if (midlit_ptr_is_null(self))
        return nullptr;

    if (self->past_end)
        return nullptr;

    if (!self->idx_used)
        return self->raw_val;
    else
        return &self->arr_info.elems[self->val_idx];
}

enum midlit_ValueKind midlit_deref_ptr_kind(const struct midlit_Ptr *self)
{
    assert(!midlit_ptr_is_null(self));
    assert(!midlit_ptr_is_to_rtval(self));

    if (self->idx_used) {
        return midlit_kind(&self->arr_info.elems[0]);
    } else {
        return midlit_kind(self->raw_val);
    }
}

bool midlit_ptr_is_null(const struct midlit_Ptr *self)
{
    if (self->to_rtval)
        assert(!self->is_null);

    return self->is_null;
}

bool midlit_ptr_is_to_rtval(const struct midlit_Ptr *self)
{
    if (self->is_null)
        assert(!self->to_rtval);

    return self->to_rtval;
}

struct midlit_Value midlit_ref_val(struct midlit_Value *self)
{
    if (!self)
        return (struct midlit_Value){.raw_kind = MIDLIT_VALUE_PTR,
                                     .raw_v.ptr = midlit_null_ptr()};

    struct midlit_Value ret = {.raw_kind = MIDLIT_VALUE_PTR};
    struct midlit_Ptr *ptr = &ret.raw_v.ptr;
    ptr->idx_used = midlit_info_kind(self) == MIDLIT_VALUE_INFO_ARRAY;
    ptr->past_end = false;
    ptr->to_rtval = self->is_rtval;

    if (ptr->idx_used) {
        ptr->arr_info = midlit_info(self)->arr;
        ptr->val_idx = self - midlit_info(self)->arr.elems;
        assert(ptr->val_idx < ptr->arr_info.len);
    } else {
        ptr->raw_val = self;
    }

    return ret;
}

void midlit_fprint_strlit(FILE *out, const struct midlit_String *self)
{
    switch (self->type) {
    case MIDLIT_STRINGTYPE_CHAR:
        fprintf(out, "\"%s\"", self->c);
        break;

    case MIDLIT_STRINGTYPE_WCHAR:
        fputc('"', out);
        static_assert(midtype_wchar_size == 2 || midtype_wchar_size == 4);
        if (midtype_wchar_size == 2)
            midutf8_fprint_str16(out, (void *)self->wc);
        else
            midutf8_fprint_str32(out, (void *)self->wc);
        fputc('"', out);
        break;

    case MIDLIT_STRINGTYPE_CHAR16:
        fputc('"', out);
        midutf8_fprint_str16(out, self->c16);
        fputc('"', out);
        break;

    case MIDLIT_STRINGTYPE_CHAR32:
        fputc('"', out);
        midutf8_fprint_str32(out, self->c32);
        fputc('"', out);
        break;
    }
}

void midlit_print_strlit(const struct midlit_String *self)
{
    midlit_fprint_strlit(stdout, self);
}

void midlit_fprint_array(FILE *out, const struct midlit_Array *self)
{
    fprintf(out, "{");

    for (uint_least64_t i = 0; i < self->len; ++i) {
        if (i > 0)
            fprintf(out, ", ");
        midlit_fprint(out, &self->elems[i]);
    }

    fprintf(out, "}");
}

void midlit_print_array(const struct midlit_Array *self)
{
    midlit_fprint_array(stdout, self);
}

void midlit_fprint_ptr(FILE *out, const struct midlit_Ptr *self)
{
    if (midlit_ptr_is_null(self)) {
        fprintf(out, "(null ptr)");
        return;
    } else if (self->past_end) {
        fprintf(out, "(invalid ptr)");
        return;
    }

    fprintf(out, "ptr to ");
    midlit_fprint(out, midlit_deref_ptr(self));
}

void midlit_print_ptr(const struct midlit_Ptr *self)
{
    midlit_fprint_ptr(stdout, self);
}

static void print_value_prefix(FILE *out, const struct midlit_Value *val)
{
    if (!midsema_is_identptr_null(&val->raw_ident)) {
        const char *name = midsema_deref_identptr(&val->raw_ident)->name;
        if (!name)
            name = "(anonymous)";
        fprintf(out, "%s which has value: ", name);
        return;
    }

    switch (val->raw_info_kind) {
    case MIDLIT_VALUE_NONE:
        break;

    case MIDLIT_VALUE_INFO_ARRAY:
        fprintf(out,
                "<%p>[%td] which has value: ", (void *)val->raw_info.arr.elems,
                val - val->raw_info.arr.elems);
        break;

    case MIDLIT_VALUE_INFO_STRUCT: {
        const char *field = midsema_class_nonstatic_dfield_name(
            val->raw_info.struct_.class_, val - val->raw_info.struct_.dfields);
        fprintf(out, "<struct %p>.%s which has value: ",
                (void *)val->raw_info.struct_.dfields, field);
    } break;

    case MIDLIT_VALUE_INFO_UNION: {
        if (!val->raw_info.union_.is_rtval) {
            fprintf(out, "<union %p>.%s which has value: ", (void *)val,
                    val->raw_info.union_.info.ct.active_field->name);
        } else {
            const char *field = midsema_class_nonstatic_dfield_name(
                val->raw_info.union_.class_,
                val - val->raw_info.union_.info.rt.dfields);
            fprintf(out, "<union %p>.%s which has value: ",
                    (void *)val->raw_info.union_.info.rt.dfields, field);
        }
    } break;
    }
}

static void print_rtval(FILE *out, const struct midlit_Value *val)
{
    switch (val->raw_info_kind) {
    case MIDLIT_VALUE_INFO_ARRAY:
        if (val->raw_info.arr.kind == MIDLIT_VALUE_STR)
            fprintf(out, "(runtime value in str)");
        else
            fprintf(out, "(runtime value in arr)");
        break;

    case MIDLIT_VALUE_INFO_STRUCT:
        fprintf(out, "(runtime value in struct)");
        break;

    case MIDLIT_VALUE_INFO_UNION:
        fprintf(out, "(runtime value in union)");
        break;

    case MIDLIT_VALUE_INFO_NONE:
        fprintf(out, "(runtime value)");
        break;
    }
}

void midlit_fprint(FILE *out, const struct midlit_Value *val)
{
    print_value_prefix(out, val);

    if (midlit_raw_is_rtval(val)) {
        print_rtval(out, val);
        return;
    }

    switch (val->raw_kind) {
    case MIDLIT_VALUE_NONE:
        fprintf(out, "(none)");
        break;

    case MIDLIT_VALUE_REF:
        fprintf(out, "ref to ");
        midlit_fprint(out, val->raw_v.ref.child);
        break;

    case MIDLIT_VALUE_SIGNED_INT:
        midint_print(&val->raw_v.i, out, true);
        break;

    case MIDLIT_VALUE_UNSIGNED_INT:
        midint_print(&val->raw_v.i, out, false);
        break;

    case MIDLIT_VALUE_FLOAT:
        midflt_print(&val->raw_v.flt, out);
        break;

    case MIDLIT_VALUE_STR:
        midlit_fprint_strlit(out, &val->raw_v.str);
        break;

    case MIDLIT_VALUE_ARRAY:
        midlit_fprint_array(out, &val->raw_v.arr);
        break;

    case MIDLIT_VALUE_PTR:
        midlit_fprint_ptr(out, &val->raw_v.ptr);
        break;

    case MIDLIT_VALUE_STRUCT:
        midsema_fprint_struct_lit(out, &val->raw_v.struct_);
        break;

    case MIDLIT_VALUE_UNION:
        midsema_fprint_union_lit(out, &val->raw_v.union_);
        break;
    }
}

void midlit_print(const struct midlit_Value *val)
{
    midlit_fprint(stdout, val);
}

void midlit_fprint_expr_type(FILE *out, const union midlit_ValueUnion *val,
                             enum midpar_ExprType type)
{
    switch (type) {
    case MIDPAR_EXPRTYPE_CHAR_LIT:
        fprintf(out, "'%c'", (char)midint_to_uint(&val->i));
        break;

    case MIDPAR_EXPRTYPE_WCHAR_LIT:
        fprintf(out, "'%C'", (wchar_t)midint_to_uint(&val->i));
        break;

    case MIDPAR_EXPRTYPE_CHAR16_LIT:
    case MIDPAR_EXPRTYPE_CHAR32_LIT:
        fputc('\'', out);
        midutf8_fprint_char(out, midint_to_uint(&val->i));
        fputc('\'', out);
        break;

    case MIDPAR_EXPRTYPE_STRING_LIT:
    case MIDPAR_EXPRTYPE_WSTRING_LIT:
    case MIDPAR_EXPRTYPE_STRING16_LIT:
    case MIDPAR_EXPRTYPE_STRING32_LIT:
        midlit_fprint_strlit(out, &val->str);

    case MIDPAR_EXPRTYPE_INT_LIT:
    case MIDPAR_EXPRTYPE_LONG_LIT:
    case MIDPAR_EXPRTYPE_LONGLONG_LIT:
        fprintf(out, "%" PRIi64, midint_to_sint(&val->i));
        break;

    case MIDPAR_EXPRTYPE_UINT_LIT:
    case MIDPAR_EXPRTYPE_ULONG_LIT:
    case MIDPAR_EXPRTYPE_ULONGLONG_LIT:
        fprintf(out, "%" PRIu64, midint_to_uint(&val->i));
        break;

    case MIDPAR_EXPRTYPE_FLOAT_LIT:
    case MIDPAR_EXPRTYPE_DOUBLE_LIT:
    case MIDPAR_EXPRTYPE_LONGDOUBLE_LIT:
        fprintf(out, "%lf", midflt_to_dbl(&val->flt));
        break;

    case MIDPAR_EXPRTYPE_BOOL_LIT:
        fprintf(out, "%s", midint_is_zero(&val->i) ? "false" : "true");
        break;

    case MIDPAR_EXPRTYPE_NULLPTR_LIT:
        fprintf(out, "nullptr");
        break;

    default:
        MID_CRASH("expr is not a literal");
    }
}

void midlit_print_expr_type(const union midlit_ValueUnion *val,
                            enum midpar_ExprType type)
{
    midlit_fprint_expr_type(stdout, val, type);
}

/*
void midlit_fprint_toktype(FILE *out, const union midlit_Value *val,
                           enum midlex_TokenType type)
{
    switch (type) {
    case MIDLEX_TOKENTYPE_CHAR_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_CHAR_LIT);
        break;

    case MIDLEX_TOKENTYPE_WCHAR_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_WCHAR_LIT);
        break;

    case MIDLEX_TOKENTYPE_CHAR16_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_CHAR16_LIT);
        break;

    case MIDLEX_TOKENTYPE_CHAR32_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_CHAR32_LIT);
        break;

    case MIDLEX_TOKENTYPE_STRING_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_STRING_LIT);
        break;

    case MIDLEX_TOKENTYPE_WSTRING_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_WSTRING_LIT);
        break;

    case MIDLEX_TOKENTYPE_STRING16_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_STRING16_LIT);
        break;

    case MIDLEX_TOKENTYPE_STRING32_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_STRING32_LIT);
        break;

    case MIDLEX_TOKENTYPE_INT_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_INT_LIT);
        break;

    case MIDLEX_TOKENTYPE_UINT_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_UINT_LIT);
        break;

    case MIDLEX_TOKENTYPE_LONG_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_LONG_LIT);
        break;

    case MIDLEX_TOKENTYPE_ULONG_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_ULONG_LIT);
        break;

    case MIDLEX_TOKENTYPE_LONGLONG_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_LONGLONG_LIT);
        break;

    case MIDLEX_TOKENTYPE_ULONGLONG_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_ULONGLONG_LIT);
        break;

    case MIDLEX_TOKENTYPE_FLOAT_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_FLOAT_LIT);
        break;

    case MIDLEX_TOKENTYPE_DOUBLE_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_DOUBLE_LIT);
        break;

    case MIDLEX_TOKENTYPE_LONGDOUBLE_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_LONGDOUBLE_LIT);
        break;

    case MIDLEX_TOKENTYPE_BOOL_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_BOOL_LIT);
        break;

    case MIDLEX_TOKENTYPE_NULLPTR_LIT:
        midlit_fprint(out, val, MIDPAR_EXPRTYPE_NULLPTR_LIT);
        break;

    default:
        MID_CRASH("token is not literal");
    }
}

void midlit_print_toktype(const union midlit_Value *val,
                          enum midlex_TokenType type)
{
    midlit_fprint_toktype(stdout, val, type);
}
*/

static bool is_hex_digit(char c)
{
    return isdigit(c) || c == 'a' || c == 'b' || c == 'c' || c == 'd' ||
           c == 'e' || c == 'f' || c == 'A' || c == 'B' || c == 'C' ||
           c == 'D' || c == 'E' || c == 'F';
}

static int hex_digit_to_num(char c)
{
    if (isdigit(c))
        return c - '0';

    // ASCII isn't guaranteed
    switch (c) {
    case 'a':
    case 'A':
        return 0xa;

    case 'b':
    case 'B':
        return 0xb;

    case 'c':
    case 'C':
        return 0xc;

    case 'd':
    case 'D':
        return 0xd;

    case 'e':
    case 'E':
        return 0xe;

    case 'f':
    case 'F':
        return 0xf;

    default:
        MID_CRASH("not a hex digit");
    }
}

static bool is_bin_digit(char c)
{
    return c == '0' || c == '1';
}

static bool is_octal_digit(char c)
{
    return c >= '0' && c <= '7';
}

static bool is_dec_digit(char c)
{
    return isdigit(c);
}

static bool is_valid_digit(char c, int base)
{
    if (base == 2)
        return is_bin_digit(c);
    else if (base == 8)
        return is_octal_digit(c);
    else if (base == 10)
        return is_dec_digit(c);
    else if (base == 16)
        return is_hex_digit(c);
    else
        MID_CRASH("unsupported base");
}

static void read_intlit_overflow(struct mid_APInt *accum,
                                 struct mid_APInt *prev,
                                 struct mid_APInt *div_res, int base)
{
    midint_assign(accum, prev);

    // we need to increment the width by at least enough to hold the result of
    // the next multiplication, tho preferably more
    int32_t bits_inc = MID_MAX(midtype_longlong_size * 8, ceil(log2(base)));
    int32_t new_bits = accum->n_bits + bits_inc;

    midint_ext(accum, new_bits, false);
    midint_ext(prev, new_bits, false);
    midint_ext(div_res, new_bits, false);
}

static struct mid_APInt read_intlit_common(const char *str, mid_isize start,
                                           mid_isize *out_end, int base)
{
    auto accum = midint_zero(midtype_longlong_size * 8);
    auto prev = midint_copy(&accum);

    // cached to prevent unnecessary allocations
    auto div_res = midint_alloc(accum.n_bits);

    mid_isize i;
    for (i = start; is_valid_digit(str[i], base); ++i) {
        midint_mul_uimm(&accum, base);

        // detecting mul overflow
        // let x = a * b,
        // if a != 0 and x / a != b then the multiplication overflowed
        if (!midint_is_zero(&prev)) {
            midint_assign(&div_res, &accum);
            midint_udiv(&div_res, &prev);
            if (!midint_is_eq_uimm(&div_res, base)) {
                read_intlit_overflow(&accum, &prev, &div_res, base);
                --i;
                continue;
            }
        }

        midint_assign(&prev, &accum);

        midint_add_uimm(&accum,
                        base == 16 ? hex_digit_to_num(str[i]) : str[i] - '0');

        if (midint_is_ult(&accum, &prev)) {
            read_intlit_overflow(&accum, &prev, &div_res, base);
            --i;
            continue;
        }

        midint_assign(&prev, &accum);
    }

    midint_deinit(&div_res);
    midint_deinit(&prev);

    if (out_end)
        *out_end = i;
    return accum;
}

static struct mid_APInt read_intlit_hex(const char *str, mid_isize start,
                                        mid_isize *out_end)
{
    return read_intlit_common(str, start, out_end, 16);
}

static struct mid_APInt read_intlit_bin(const char *str, mid_isize start,
                                        mid_isize *out_end)
{
    return read_intlit_common(str, start, out_end, 2);
}

static struct mid_APInt read_intlit_octal(const char *str, mid_isize start,
                                          mid_isize *out_end)
{
    return read_intlit_common(str, start, out_end, 8);
}

static struct mid_APInt read_intlit_decimal(const char *str, mid_isize start,
                                            mid_isize *out_end)
{
    return read_intlit_common(str, start, out_end, 10);
}

struct midlit_ReadIntLitInfo
midlit_read_intlit(const char *str, mid_isize start, mid_isize *out_end)
{
    assert(isdigit(str[start]));

    struct midlit_ReadIntLitInfo ret = {};

    if (str[start] == '0') {
        if (str[start + 1] == 'x') {
            ret.base = 16;
            ret.value = read_intlit_hex(str, start + 2, out_end);
        } else if (str[start + 1] == 'b') {
            ret.base = 2;
            ret.value = read_intlit_bin(str, start + 2, out_end);
        } else {
            ret.base = 8;
            ret.value = read_intlit_octal(str, start + 1, out_end);
        }
    } else {
        ret.base = 10;
        ret.value = read_intlit_decimal(str, start, out_end);
    }

    return ret;
}

// returns true on success, false on failure
static bool inc_ptr_with_idx(struct midlit_Ptr *self, int_least64_t inc)
{
    uint_least64_t new_idx = self->val_idx + inc;
    bool overflow = inc > 0 ? new_idx < self->val_idx : new_idx > self->val_idx;
    if (overflow)
        return false;

    if (new_idx > self->arr_info.len)
        return false;
    else if (new_idx == self->arr_info.len)
        self->past_end = true;
    else
        self->val_idx = new_idx;

    return true;
}

bool midlit_inc_ptr(struct midlit_Ptr *self, int_least64_t inc)
{
    if (self->idx_used)
        return inc_ptr_with_idx(self, inc);

    if (inc == 0) {
        return true;
    } else if (inc == 1) {
        if (self->past_end)
            return false;
        self->past_end = true;
        return true;
    } else {
        return false;
    }
}

bool midlit_dec_ptr(struct midlit_Ptr *self, int_least64_t dec)
{
    return midlit_inc_ptr(self, -dec);
}

static void convert_str_value(struct midlit_Value *str,
                              enum midlit_ValueKind target_kind,
                              struct midlit_ValueVec *deinit_queue)
{
    if (target_kind == MIDLIT_VALUE_STR)
        return;
    else if (target_kind != MIDLIT_VALUE_PTR)
        MID_CRASH("can't convert a string to a non-ptr type");

    midgen_dynpush(deinit_queue, *str);

    *str = midlit_ref_val(&str->raw_v.str.nums[0]);
}

static bool can_convert_str_value(enum midlit_ValueKind target_kind)
{
    return target_kind == MIDLIT_VALUE_STR || target_kind == MIDLIT_VALUE_PTR;
}

static void convert_arr_value(struct midlit_Value *arr,
                              enum midlit_ValueKind target_kind,
                              struct midlit_ValueVec *deinit_queue)
{
    if (target_kind == MIDLIT_VALUE_ARRAY)
        return;
    else if (target_kind != MIDLIT_VALUE_PTR)
        MID_CRASH("can't convert an array to a non-ptr type");

    midgen_dynpush(deinit_queue, *arr);

    *arr = midlit_ref_val(&arr->raw_v.arr.elems[0]);
}

static bool can_convert_arr_value(enum midlit_ValueKind target_kind)
{
    return target_kind == MIDLIT_VALUE_ARRAY || target_kind == MIDLIT_VALUE_PTR;
}

static bool can_convert_class_value(const struct midlit_Value *val,
                                    const struct midpar_Type *target)
{
    const struct midpar_Class *class = val->raw_kind == MIDLIT_VALUE_STRUCT
                                           ? midlit_v(val)->struct_.class_
                                           : midlit_v(val)->union_.class_;

    return midsema_deref_identptr(&class->ident) ==
           midsema_deref_identptr(&target->named);
}

void midlit_convert_value(struct midlit_Value *val,
                          const struct midpar_Type *target)
{
    struct midlit_ValueVec deinit_queue = {};

    midlit_convert_value_deinit_queue(val, target, &deinit_queue);

    midgen_dyndeinit(&deinit_queue, midlit_value_deinit);
}

void midlit_convert_value_deinit_queue(struct midlit_Value *val,
                                       const struct midpar_Type *target,
                                       struct midlit_ValueVec *deinit_queue)
{
    enum midlit_ValueKind target_kind = midsema_type_lit_value_kind(target);
    enum midflt_Kind target_flt_kind =
        midsema_typespec_is_floating(target->spec)
            ? midsema_typespec_get_flt_kind(target->spec)
            : -1;

    switch (val->raw_kind) {
    case MIDLIT_VALUE_NONE:
        if (target_kind != MIDLIT_VALUE_NONE) {
            MID_CRASH("can't convert none");
        }
        break;

    case MIDLIT_VALUE_REF: {
        midgen_dynpush(deinit_queue, *val);
        struct midlit_Value cpy = midlit_copy_value(val);
        midlit_convert_value(&cpy, target);
        *val = cpy;
    } break;

    case MIDLIT_VALUE_SIGNED_INT:
    case MIDLIT_VALUE_UNSIGNED_INT: {
        int_least64_t target_width = midsema_typespec_size(target->spec) * 8;
        switch (target_kind) {
        case MIDLIT_VALUE_NONE:
            MID_CRASH("can't convert integer to none");

        case MIDLIT_VALUE_REF:
            MID_CRASH("can't convert integer to ref");

        case MIDLIT_VALUE_SIGNED_INT:
            midint_ext(&val->raw_v.i, target_width, true);
            break;

        case MIDLIT_VALUE_UNSIGNED_INT:
            midint_ext(&val->raw_v.i, target_width, false);
            break;

        case MIDLIT_VALUE_FLOAT: {
            auto tmp = val->raw_kind == MIDLIT_VALUE_SIGNED_INT
                           ? midflt_init_sint(&val->raw_v.i, target_flt_kind,
                                              midcmd_get_fpu()->rmode)
                           : midflt_init_uint(&val->raw_v.i, target_flt_kind,
                                              midcmd_get_fpu()->rmode);
            midint_deinit(&val->raw_v.i);
            val->raw_v.flt = tmp;
        } break;

        case MIDLIT_VALUE_STR:
            MID_CRASH("can't convert integer to string");

        case MIDLIT_VALUE_ARRAY:
            MID_CRASH("can't convert integer to array");

        case MIDLIT_VALUE_STRUCT:
            MID_CRASH("can't convert integer to struct");

        case MIDLIT_VALUE_UNION:
            MID_CRASH("can't convert integer to union");

        case MIDLIT_VALUE_PTR:
            MID_CRASH("can't convert integer to ptr");
        }
        break;
    }

    case MIDLIT_VALUE_FLOAT: {
        int_least64_t target_width = midsema_typespec_size(target->spec) * 8;
        switch (target_kind) {
        case MIDLIT_VALUE_NONE:
            MID_CRASH("can't convert float to none");

        case MIDLIT_VALUE_REF:
            MID_CRASH("can't convert integer to ref");

        case MIDLIT_VALUE_SIGNED_INT:
        case MIDLIT_VALUE_UNSIGNED_INT: {
            auto tmp = midflt_to_sint(&val->raw_v.flt);
            midflt_deinit(&val->raw_v.flt);
            val->raw_v.i = tmp;
            midint_ext(&val->raw_v.i, target_width,
                       target_kind == MIDLIT_VALUE_SIGNED_INT);
        } break;

        case MIDLIT_VALUE_FLOAT:
            midflt_change_kind(&val->raw_v.flt, target_flt_kind);
            break;

        case MIDLIT_VALUE_STR:
            MID_CRASH("can't convert float to string");

        case MIDLIT_VALUE_ARRAY:
            MID_CRASH("can't convert float to array");

        case MIDLIT_VALUE_STRUCT:
            MID_CRASH("can't convert float to struct");

        case MIDLIT_VALUE_UNION:
            MID_CRASH("can't convert float to union");

        case MIDLIT_VALUE_PTR:
            MID_CRASH("can't convert float to ptr");
        }
        break;
    }

    case MIDLIT_VALUE_STR:
        convert_str_value(val, target_kind, deinit_queue);
        break;

    case MIDLIT_VALUE_ARRAY:
        convert_arr_value(val, target_kind, deinit_queue);
        break;

    case MIDLIT_VALUE_STRUCT:
        if (target_kind != MIDLIT_VALUE_STRUCT)
            MID_CRASH("can't convert structs");
        break;

    case MIDLIT_VALUE_UNION:
        if (target_kind != MIDLIT_VALUE_UNION)
            MID_CRASH("can't convert unions");
        break;

    case MIDLIT_VALUE_PTR:
        if (target_kind != MIDLIT_VALUE_PTR)
            MID_CRASH("can't convert ptrs");
        break;
    }

    val->raw_kind = target_kind;
    val->raw_ident = (struct midsema_IdentPtr){};
}

bool midlit_can_convert_value(const struct midlit_Value *val,
                              const struct midpar_Type *target)
{
    enum midlit_ValueKind target_kind = midsema_type_lit_value_kind(target);

    switch (val->raw_kind) {
    case MIDLIT_VALUE_NONE:
        return false;

    case MIDLIT_VALUE_REF:
        return midlit_can_convert_value(val->raw_v.ref.child, target);

    case MIDLIT_VALUE_SIGNED_INT:
    case MIDLIT_VALUE_UNSIGNED_INT:
        return target_kind == MIDLIT_VALUE_SIGNED_INT ||
               target_kind == MIDLIT_VALUE_UNSIGNED_INT ||
               target_kind == MIDLIT_VALUE_FLOAT;

    case MIDLIT_VALUE_FLOAT:
        return target_kind == MIDLIT_VALUE_SIGNED_INT ||
               target_kind == MIDLIT_VALUE_UNSIGNED_INT ||
               target_kind == MIDLIT_VALUE_FLOAT;

    case MIDLIT_VALUE_STR:
        return can_convert_str_value(target_kind);

    case MIDLIT_VALUE_ARRAY:
        return can_convert_arr_value(target_kind);

    case MIDLIT_VALUE_UNION:
    case MIDLIT_VALUE_STRUCT:
        return can_convert_class_value(val, target);

    case MIDLIT_VALUE_PTR:
        return target_kind == MIDLIT_VALUE_PTR;
    }
}

static struct midlit_Value create_rtval_array(const struct midpar_Type *type)
{
    assert(midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_ARRAY);

    struct midlit_Value ret = {.raw_kind = MIDLIT_VALUE_ARRAY,
                               .is_rtval = true};

    ret.raw_v.arr.len = type->array->len;
    // FIXME: allocating a bunch of copies of the same value seems extremely
    // wasteful memory wise
    ret.raw_v.arr.elems =
        mid_malloc(ret.raw_v.arr.len * sizeof(*ret.raw_v.arr.elems));

    for (uint_least64_t i = 0; i < ret.raw_v.arr.len; ++i) {
        ret.raw_v.arr.elems[i] = midlit_create_rtval(&type->array->elem);
        ret.raw_v.arr.elems[i].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
        ret.raw_v.arr.elems[i].raw_info.arr =
            midlit_get_arr_info(&ret.raw_v.arr);
    }

    return ret;
}

static struct midlit_Value create_rtval_struct(const struct midpar_Type *type)
{
    assert(midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_STRUCT);

    struct midlit_Value ret = {.raw_kind = MIDLIT_VALUE_STRUCT,
                               .is_rtval = true};

    struct midpar_ASTNode *node = midsema_deref_identptr(&type->named)->def;
    assert(node && "cant create an instance of an undefined struct");
    struct midpar_Class *struct_ = &node->class_;

    ret.raw_v.struct_ = midsema_alloc_struct_lit(struct_);

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(struct_);
    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midlit_Value *field = &ret.raw_v.struct_.dfields[i];

        *field = midlit_create_rtval(&dfields.arr[i]->type);
        field->raw_info_kind = MIDLIT_VALUE_INFO_STRUCT;
        field->raw_info.struct_ = midlit_get_struct_info(&ret.raw_v.struct_);
    }

    midgen_dyndeinit(&dfields);
    return ret;
}

static struct midlit_Value create_rtval_union(const struct midpar_Type *type)
{
    assert(midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_UNION);

    struct midlit_Value ret = {.raw_kind = MIDLIT_VALUE_UNION,
                               .is_rtval = true};

    struct midpar_ASTNode *node = midsema_deref_identptr(&type->named)->def;
    assert(node && "cant create an instance of an undefined union");
    struct midpar_Class *union_ = &node->class_;

    ret.raw_v.union_ =
        (struct midsema_UnionLit){.class_ = union_, .is_rtval = true};

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(union_);

    struct midsema_UnionLitRTInfo *info = &ret.raw_v.union_.info.rt;
    info->n_dfields = dfields.len;
    info->dfields = mid_calloc(info->n_dfields, sizeof(*info->dfields));

    for (mid_isize i = 0; i < dfields.len; ++i) {
        info->dfields[i] = midlit_create_rtval(&dfields.arr[i]->type);
        info->dfields[i].raw_info_kind = MIDLIT_VALUE_INFO_UNION;
        info->dfields[i].raw_info.union_ =
            midlit_get_union_info(&ret.raw_v.union_);
    }

    midgen_dyndeinit(&dfields);
    return ret;
}

struct midlit_Value midlit_create_rtval(const struct midpar_Type *type)
{
    struct midlit_Value ret = {.is_rtval = true};

    if (midsema_n_indir(type) > 0) {
        ret.raw_kind = MIDLIT_VALUE_PTR;
        return ret;
    }

    switch (type->spec) {
    case MIDPAR_TYPESPEC_CHAR:
        ret.raw_kind = midtype_char_signed ? MIDLIT_VALUE_SIGNED_INT
                                           : MIDLIT_VALUE_UNSIGNED_INT;
        break;

    case MIDPAR_TYPESPEC_WCHAR:
        ret.raw_kind = midtype_wchar_signed ? MIDLIT_VALUE_SIGNED_INT
                                            : MIDLIT_VALUE_UNSIGNED_INT;
        break;

    case MIDPAR_TYPESPEC_SCHAR:
    case MIDPAR_TYPESPEC_SHORT:
    case MIDPAR_TYPESPEC_INT:
    case MIDPAR_TYPESPEC_LONG:
    case MIDPAR_TYPESPEC_LONGLONG:
        ret.raw_kind = MIDLIT_VALUE_SIGNED_INT;
        break;

    case MIDPAR_TYPESPEC_UCHAR:
    case MIDPAR_TYPESPEC_USHORT:
    case MIDPAR_TYPESPEC_UINT:
    case MIDPAR_TYPESPEC_ULONG:
    case MIDPAR_TYPESPEC_ULONGLONG:
        ret.raw_kind = MIDLIT_VALUE_UNSIGNED_INT;
        break;

    case MIDPAR_TYPESPEC_FLOAT:
    case MIDPAR_TYPESPEC_DOUBLE:
    case MIDPAR_TYPESPEC_LONGDOUBLE:
        ret.raw_kind = MIDLIT_VALUE_FLOAT;
        break;

    case MIDPAR_TYPESPEC_STRUCT:
        ret = create_rtval_struct(type);
        break;

    case MIDPAR_TYPESPEC_UNION:
        ret = create_rtval_union(type);
        break;

    case MIDPAR_TYPESPEC_ARRAY:
        ret = create_rtval_array(type);
        break;

    default:
        MID_CRASH("cant create a runtime value from type");
    }

    return ret;
}

struct midlit_Value midlit_create_weak_ref(const struct midlit_Value *self)
{
    while (self->raw_kind == MIDLIT_VALUE_REF)
        self = self->raw_v.ref.child;

    return (struct midlit_Value){.raw_kind = MIDLIT_VALUE_REF,
                                 .is_rtval = self->is_rtval,
                                 .raw_v.ref.child = self};
}

struct midlit_Value midlit_create_strong_ref(struct midlit_Value *self)
{
    // can't create a strong reference to another reference (what if the
    // referenced value is already owned by someone else?)
    assert(self->raw_kind != MIDLIT_VALUE_REF);

    struct midlit_Value *tmp = mid_malloc(sizeof(*tmp));
    *tmp = *self;

    struct midlit_Value val = midlit_create_weak_ref(tmp);
    val.raw_v.ref.owns_child = true;
    return val;
}

enum midlit_ValueKind midlit_kind(const struct midlit_Value *self)
{
    if (self->raw_kind == MIDLIT_VALUE_REF)
        return midlit_kind(self->raw_v.ref.child);

    return self->raw_kind;
}

union midlit_ValueUnion *midlit_v(const struct midlit_Value *self)
{
    if (self->raw_kind == MIDLIT_VALUE_REF)
        return midlit_v(self->raw_v.ref.child);

    return (union midlit_ValueUnion *)&self->raw_v;
}

const struct midsema_IdentPtr *midlit_ident(const struct midlit_Value *self)
{
    if (self->raw_kind == MIDLIT_VALUE_REF)
        return midlit_ident(self->raw_v.ref.child);

    return &self->raw_ident;
}

enum midlit_ValueInfoKind midlit_info_kind(const struct midlit_Value *self)
{
    if (self->raw_kind == MIDLIT_VALUE_REF)
        return midlit_info_kind(self->raw_v.ref.child);

    return self->raw_info_kind;
}

union midlit_ValueInfo *midlit_info(const struct midlit_Value *self)
{
    if (self->raw_kind == MIDLIT_VALUE_REF)
        return midlit_info(self->raw_v.ref.child);

    return (union midlit_ValueInfo *)&self->raw_info;
}

bool midlit_raw_is_rtval(const struct midlit_Value *self)
{
    if (self->raw_kind == MIDLIT_VALUE_REF)
        return false;

    return self->is_rtval;
}

void midlit_ref_deinit(struct midlit_Ref *self)
{
    if (self->owns_child) {
        struct midlit_Value *child = (struct midlit_Value *)self->child;
        midlit_value_deinit(child);
        free(child);
    }
}
