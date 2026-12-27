#pragma once

// TODO: maybe move this into the sema module

#include "apfloat.h"
#include "apint.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "parser/expr_type.h"
#include "sema/class_lit.h"
#include "sema/ident.h"
#include "types.h"
#include <stdint.h>
#ifdef __APPLE__
#include "custom_uchar.h"
#else
#include <uchar.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_Type;

enum midlit_StringType {
    MIDLIT_STRINGTYPE_CHAR,
    MIDLIT_STRINGTYPE_WCHAR,
    MIDLIT_STRINGTYPE_CHAR16,
    MIDLIT_STRINGTYPE_CHAR32,
};

// in bytes
int midlit_strtype_char_size(enum midlit_StringType type);

struct midlit_String {
    TypesCharType *c;
    TypesWCharType *wc;
    char16_t *c16;
    char32_t *c32;

    // the string stored as arbitrary precision integers.
    // includes the null terminator
    struct midlit_Value *nums;

    // doesn't include the null terminator
    uint_least64_t len;

    enum midlit_StringType type;
};
midgen_dynarray_struct_named(midlit_StringVec, struct midlit_String);

void midlit_string_deinit(struct midlit_String *self);
void midlit_setup_string_nums(struct midlit_String *self);
void midlit_fprint_strlit(FILE *out, const struct midlit_String *self);
void midlit_print_strlit(const struct midlit_String *self);

struct midlit_Array {
    struct midlit_Value *elems;
    uint_least64_t len;
};

void midlit_array_deinit(struct midlit_Array *self);
struct midlit_Array midlit_copy_array(const struct midlit_Array *src);
void midlit_fprint_array(FILE *out, const struct midlit_Array *self);
void midlit_print_array(const struct midlit_Array *self);

enum midlit_ValueKind {
    MIDLIT_VALUE_NONE,
    MIDLIT_VALUE_SIGNED_INT,
    MIDLIT_VALUE_UNSIGNED_INT,
    MIDLIT_VALUE_FLOAT,
    MIDLIT_VALUE_BOOL,
    MIDLIT_VALUE_STR,
    MIDLIT_VALUE_ARRAY,
    MIDLIT_VALUE_STRUCT,
    MIDLIT_VALUE_UNION,
    MIDLIT_VALUE_PTR,
    MIDLIT_VALUE_REF,
};

// used by values in an array or string
struct midlit_ValueArrInfo {
    uint_least64_t len;
    struct midlit_Value *elems; // non-owning.
    enum midlit_ValueKind kind; // can be either MIDLIT_VALUE_ARRAY or
                                // MIDLIT_VALUE_STR
};

struct midlit_ValueArrInfo midlit_get_arr_info(struct midlit_Array *arr);
struct midlit_ValueArrInfo midlit_get_str_arr_info(struct midlit_String *str);

struct midlit_Ptr {
    union {
        struct midlit_Value *raw_val; // used if idx_used is false.
                                      // non-owning ptr to the value we're
                                      // pointing to.
                                      // NULL for null pointers
        struct midlit_ValueArrInfo arr_info; // used if idx_used is true.
                                             // info abt the array or string
                                             // we're pointing to
    };
    uint_least64_t val_idx; // idx of the value we're pointing to if idx_used
                            // is true.
    bool idx_used;
    bool past_end; // are we pointing past the end of val or the array val is
                   // in?
    bool is_null;
    bool to_rtval; // are we pointing to a statically allocated runtime value
};

struct midlit_Ptr midlit_copy_ptr(const struct midlit_Ptr *src);
struct midlit_Ptr midlit_null_ptr();
void midlit_fprint_ptr(FILE *out, const struct midlit_Ptr *self);
void midlit_print_ptr(const struct midlit_Ptr *self);
bool midlit_ptr_is_null(const struct midlit_Ptr *self);
bool midlit_ptr_is_to_rtval(const struct midlit_Ptr *self);
// returns nullptr on failure
struct midlit_Value *midlit_deref_ptr(const struct midlit_Ptr *self);
// value kind of the value pointed to
enum midlit_ValueKind midlit_deref_ptr_kind(const struct midlit_Ptr *self);
struct midlit_Value midlit_ref_val(struct midlit_Value *self);
// returns true on success, false on failure
bool midlit_inc_ptr(struct midlit_Ptr *self, int_least64_t inc);
// returns true on success, false on failure
bool midlit_dec_ptr(struct midlit_Ptr *self, int_least64_t dec);
// returns true on success, false on failure.
// out_res                  - required. set to 1 if lhs > rhs, set to 0 if
//                            lhs == rhs, and set to -1 if lhs < rhs.
bool midlit_cmp_ptrs(const struct midlit_Ptr *lhs, const struct midlit_Ptr *rhs,
                     int *out_res);

struct midlit_Ref {
    const struct midlit_Value *child; // must be non-NULL.
                                      // NOTE: references cant be nested.
    bool owns_child; // true if this reference owns the referenced value,
                     // if so, remember to deinitialize and free the value when
                     // deiniting
};

void midlit_ref_deinit(struct midlit_Ref *self);

union midlit_ValueUnion {
    struct mid_APInt i;     // empty for runtime values
    struct mid_APFloat flt; // empty for runtime values

    bool bool_;

    struct midlit_String str;

    struct midlit_Array arr;

    struct midlit_Ptr ptr; // empty for runtime values

    struct midlit_Ref ref;

    struct midsema_StructLit struct_;
    struct midsema_UnionLit union_;
};

struct midlit_ValueStructInfo {
    const struct midpar_Class *class_;
    struct midlit_Value *dfields;
    mid_isize n_dfields;
};

struct midlit_ValueStructInfo
midlit_get_struct_info(struct midsema_StructLit *self);

struct midlit_ValueUnionCTInfo {
    struct midlit_Value *val;
    const struct midpar_VarDeclInst *active_field;
    mid_isize active_field_idx;
};

struct midlit_ValueUnionRTInfo {
    struct midlit_Value *dfields;
    mid_isize n_dfields;
};

struct midlit_ValueUnionInfo {
    union {
        struct midlit_ValueUnionCTInfo ct;
        struct midlit_ValueUnionRTInfo rt;
    } info;

    const struct midpar_Class *class_;

    bool is_rtval; // is the parent union a runtime value
};

struct midlit_ValueUnionInfo
midlit_get_union_info(struct midsema_UnionLit *self);

enum midlit_ValueInfoKind {
    MIDLIT_VALUE_INFO_NONE,
    MIDLIT_VALUE_INFO_ARRAY,
    MIDLIT_VALUE_INFO_STRUCT,
    MIDLIT_VALUE_INFO_UNION,
};

union midlit_ValueInfo {
    struct midlit_ValueArrInfo arr;        // MIDLIT_VALUE_INFO_ARRAY
    struct midlit_ValueStructInfo struct_; // MIDLIT_VALUE_INFO_STRUCT
    struct midlit_ValueUnionInfo union_;   // MIDLIT_VALUE_INFO_UNION
};

struct midlit_Value {
    union midlit_ValueInfo raw_info;
    union midlit_ValueUnion raw_v;
    struct midsema_IdentPtr raw_ident; // used if the value is a named lvalue,
                                       // like a variable for example.
    enum midlit_ValueKind raw_kind;
    enum midlit_ValueInfoKind raw_info_kind;
    bool is_rtval; // is this a statically allocated runtime value rather than
                   // a constexpr value.
                   // if raw_kind is MIDLIT_VALUE_REF this is the is_rtval value
                   // of the referenced value.
};
midgen_dynarray_struct_named(midlit_ValueVec, struct midlit_Value);

void midlit_value_deinit(struct midlit_Value *self);
struct midlit_Value midlit_copy_value(const struct midlit_Value *src);

struct midlit_Value midlit_create_rtval(const struct midpar_Type *type);

// unwraps references to get the true type
enum midlit_ValueKind midlit_kind(const struct midlit_Value *self);
// unwraps references to get the true value
union midlit_ValueUnion *midlit_v(const struct midlit_Value *self);
// unwraps references to get the true value
const struct midsema_IdentPtr *midlit_ident(const struct midlit_Value *self);
// unwraps references to get the true value
enum midlit_ValueInfoKind midlit_info_kind(const struct midlit_Value *self);
// unwraps references to get the true value
union midlit_ValueInfo *midlit_info(const struct midlit_Value *self);
// doesnt unwrap references
bool midlit_raw_is_rtval(const struct midlit_Value *self);

struct midlit_Value midlit_create_bool(bool value);

void midlit_fprint(FILE *out, const struct midlit_Value *val);
void midlit_print(const struct midlit_Value *val);
// switches the union based on an expr type
void midlit_fprint_expr_type(FILE *out, const union midlit_ValueUnion *val,
                             enum midpar_ExprType type);
// switches the union based on an expr type
void midlit_print_expr_type(const union midlit_ValueUnion *val,
                            enum midpar_ExprType type);
void midlit_convert_value(struct midlit_Value *val,
                          const struct midpar_Type *target);
// any values to be deinit-ed will be pushed to the deinit queue instead of
// being deinited right away, in case u wanna extend the values' life times
void midlit_convert_value_deinit_queue(struct midlit_Value *val,
                                       const struct midpar_Type *target,
                                       struct midlit_ValueVec *deinit_queue);

// creates a weak reference to another value. not to be confused with a
// midlit_Ptr.
// a weak reference doesn't own the value it references and just acts as a
// pointer to it.
struct midlit_Value midlit_create_weak_ref(const struct midlit_Value *self);
// creates a strong reference to another value. not to be confused with a
// midlit_Ptr.
// a strong reference owns the value it references and its lifetime is tied to
// the reference itself.
// NOTE: shallow copies self.
struct midlit_Value midlit_create_strong_ref(struct midlit_Value *self);

struct midlit_ReadIntLitInfo {
    struct mid_APInt value;
    int base;
};
// TODO: add support for APInt
struct midlit_ReadIntLitInfo
midlit_read_intlit(const char *str, mid_isize start, mid_isize *out_end);

#ifdef __cplusplus
}
#endif
