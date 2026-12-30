#pragma once

#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "sema/ident.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midsema_Scope;

enum midast_TypeSpec {
    MIDAST_TYPESPEC_INVALID,

    // primitive types
    MIDAST_TYPESPEC_VOID,
    MIDAST_TYPESPEC_CHAR,
    MIDAST_TYPESPEC_SCHAR,
    MIDAST_TYPESPEC_UCHAR,
    MIDAST_TYPESPEC_WCHAR,
    MIDAST_TYPESPEC_CHAR16,
    MIDAST_TYPESPEC_CHAR32,
    MIDAST_TYPESPEC_SHORT,
    MIDAST_TYPESPEC_USHORT,
    MIDAST_TYPESPEC_INT,
    MIDAST_TYPESPEC_UINT,
    MIDAST_TYPESPEC_LONG,
    MIDAST_TYPESPEC_ULONG,
    MIDAST_TYPESPEC_LONGLONG,
    MIDAST_TYPESPEC_ULONGLONG,
    MIDAST_TYPESPEC_FLOAT,
    MIDAST_TYPESPEC_DOUBLE,
    MIDAST_TYPESPEC_LONGDOUBLE,
    MIDAST_TYPESPEC_BOOL,

    // the weird kids
    MIDAST_TYPESPEC_FUNC,
    MIDAST_TYPESPEC_FPTR,
    MIDAST_TYPESPEC_ARRAY,
    MIDAST_TYPESPEC_AUTO,
    MIDAST_TYPESPEC_NULLPTR,
    MIDAST_TYPESPEC_TEMPLATED, // considered a named type, can't be
                               // typechecked
    MIDAST_TYPESPEC_UNKNOWN,   // can't be type checked

    // prefixed types
    MIDAST_TYPESPEC_STRUCT,
    MIDAST_TYPESPEC_UNION,
    MIDAST_TYPESPEC_ENUM,
};

#define MIDAST_TYPEALIAS_SIZET MIDAST_TYPESPEC_ULONGLONG

struct midast_TypeStorQual {
    bool is_static;
    bool is_extern;
    bool is_constexpr;
    bool is_typedef;

    // specifically used by functions
    bool is_explicit;
};

// basically just a CV qualifier but called something else in case i wanna
// extend it
struct midast_TypeDataQual {
    bool is_const;
    bool is_volatile;
};
midgen_dynarray_struct_named(midast_TypeDataQualVec,
                             struct midast_TypeDataQual);

// diags - optional
void midast_set_squal_flag(struct midast_TypeStorQual *qual,
                           const struct midlex_Token *tok,
                           struct mid_DiagVec *diags);
// diags - optional
void midast_set_dqual_flag(struct midast_TypeDataQual *qual,
                           const struct midlex_Token *tok,
                           struct mid_DiagVec *diags);
// diags - optional
midlex_TokenIter midast_parse_quals(midlex_TokenIter start,
                                    struct midast_TypeStorQual *squals,
                                    struct midast_TypeDataQual *dquals,
                                    struct mid_DiagVec *diags);

// not to be confused with an fptr. a func type can refer to multiple overloads
// of the same name, while a fptr refers to a specific signature without any
// specific name.
//
// here f is a func type, which gets cast to an fptr of signature
// int (*)(int, float) as that is one of f's overloads:
//
//      int f(int, float);
//      char *f(void *);
//
//      int (*fptr)(int, float) = f;
struct midast_TypeFunc {
    struct midsema_Scope *scope; // valid overloads are searched for from here
    const char *name;
};

struct midast_Type {
    union {
        struct midsema_IdentPtr named; // used by structs, unions and enums.
        struct midast_TypeFunc func;
        struct midast_TypeFPtr *fptr;
        struct midast_TypeArray *array;
    };
    struct midast_TypeDataQualVec dquals; // one element for each level of
                                          // indirection, including 0.
                                          // starts at the top most ptr
    enum midast_TypeSpec spec;
    struct midast_TypeStorQual squals;
    bool lv_ref;
    bool rv_ref;
};
midgen_dynarray_struct_named(midast_TypeVec, struct midast_Type);

struct midast_TypeFPtr {
    struct midast_TypeVec params;
    struct midast_Type ret;
    bool variadic;
};

struct midast_TypeArray {
    struct midast_Type elem;
    uint64_t len;
    struct midast_Expr *len_expr; // manually malloc'd
};

struct midast_Node;
struct midast_Class;

void midast_type_deinit(struct midast_Type *self);
struct midast_Type midast_toktype_to_type(enum midlex_TokenType type);
struct midast_Type midast_copy_type(const struct midast_Type *src);
// copies the type spec and associated info of src while leaving the rest of
// dest untouched.
void midast_copy_type_base(struct midast_Type *dest,
                           const struct midast_Type *src);
struct midast_TypeFPtr
midast_copy_fptr_type(const struct midast_TypeFPtr *type);
struct midast_TypeArray
midast_copy_array_type(const struct midast_TypeArray *type);
// can the token be the start of a type?
bool midast_valid_type_start(midlex_TokenIter tok,
                             const struct midsema_Scope *scope);
// the integral type specifier able to hold exactly the given number of bytes
enum midast_TypeSpec midast_uint_type_of_width(int32_t bytes);
enum midast_TypeSpec midast_sint_type_of_width(int32_t bytes);
struct midast_Type midast_create_func_type(struct midsema_Scope *scope,
                                           const char *name);
struct midast_Type midast_create_class_type(const struct midast_Class *class_);
struct midast_Type midast_create_named_type(struct midsema_IdentPtr ident,
                                            enum midast_TypeSpec spec);
struct midast_Type midast_create_templated_type(struct midsema_IdentPtr ident);
struct midast_Type midast_create_unknown_type();
struct midast_Type midast_create_simple_type(enum midast_TypeSpec spec,
                                             int n_indir);
#ifdef __cplusplus
}
#endif
