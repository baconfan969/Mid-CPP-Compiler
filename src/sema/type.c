#include "sema/type.h"
#include "apint.h"
#include "cmd.h"
#include "diag.h"
#include "dynstr.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "literal.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/func_decl.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/class.h"
#include "sema/class_lit.h"
#include "sema/expr.h"
#include "sema/expr_eval.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/type_conv.h"
#include "types.h"
#include <stdint.h>
#include <string.h>

typedef enum midsema_TypeConvRank (*GetConvRankEx)(
    const struct midpar_Type *dest, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *,
    struct mid_DiagVec *);

typedef enum midsema_TypeConvRank (*GetConvRank)(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *,
    struct mid_DiagVec *);

bool midsema_dquals_are_gteq(const struct midpar_TypeDataQual *lhs,
                             const struct midpar_TypeDataQual *rhs)
{
    bool const_gteq = !rhs->is_const || lhs->is_const;
    bool volatile_gteq = !rhs->is_volatile || lhs->is_volatile;

    return const_gteq && volatile_gteq;
}

bool midsema_typespec_is_typecheckable(enum midpar_TypeSpec spec)
{
    return spec != MIDPAR_TYPESPEC_TEMPLATED && spec != MIDPAR_TYPESPEC_UNKNOWN;
}

bool midsema_typespec_is_named(enum midpar_TypeSpec spec)
{
    return spec == MIDPAR_TYPESPEC_STRUCT || spec == MIDPAR_TYPESPEC_ENUM ||
           spec == MIDPAR_TYPESPEC_UNION || spec == MIDPAR_TYPESPEC_TEMPLATED;
}

enum midpar_TypeSpec midsema_toktype_to_typespec(enum midlex_TokenType type)
{
    switch (type) {
    case MIDLEX_TOKENTYPE_VOID:
        return MIDPAR_TYPESPEC_VOID;

    case MIDLEX_TOKENTYPE_CHAR:
        return MIDPAR_TYPESPEC_CHAR;

    case MIDLEX_TOKENTYPE_WCHAR:
        return MIDPAR_TYPESPEC_WCHAR;

    case MIDLEX_TOKENTYPE_CHAR16:
        return MIDPAR_TYPESPEC_CHAR16;

    case MIDLEX_TOKENTYPE_CHAR32:
        return MIDPAR_TYPESPEC_CHAR32;

    case MIDLEX_TOKENTYPE_INT:
        return MIDPAR_TYPESPEC_INT;

    case MIDLEX_TOKENTYPE_FLOAT:
        return MIDPAR_TYPESPEC_FLOAT;

    case MIDLEX_TOKENTYPE_DOUBLE:
        return MIDPAR_TYPESPEC_DOUBLE;

    case MIDLEX_TOKENTYPE_BOOL:
        return MIDPAR_TYPESPEC_BOOL;

    default:
        MID_CRASH("token is not a type spec");
    }
}

const char *midsema_typespec_to_str(enum midpar_TypeSpec spec)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_VOID:
        return "void";
    case MIDPAR_TYPESPEC_NULLPTR:
        return "__nullptr_t";

    case MIDPAR_TYPESPEC_CHAR:
        return "char";
    case MIDPAR_TYPESPEC_SCHAR:
        return "signed char";
    case MIDPAR_TYPESPEC_UCHAR:
        return "unsigned char";

    case MIDPAR_TYPESPEC_SHORT:
        return "short";
    case MIDPAR_TYPESPEC_USHORT:
        return "unsigned short";

    case MIDPAR_TYPESPEC_INT:
        return "int";
    case MIDPAR_TYPESPEC_UINT:
        return "unsigned int";

    case MIDPAR_TYPESPEC_LONG:
        return "long";
    case MIDPAR_TYPESPEC_ULONG:
        return "unsigned long";

    case MIDPAR_TYPESPEC_LONGLONG:
        return "long long";
    case MIDPAR_TYPESPEC_ULONGLONG:
        return "unsigned long long";

    case MIDPAR_TYPESPEC_FLOAT:
        return "float";
    case MIDPAR_TYPESPEC_DOUBLE:
        return "double";
    case MIDPAR_TYPESPEC_LONGDOUBLE:
        return "long double";

    case MIDPAR_TYPESPEC_BOOL:
        return "bool";
    case MIDPAR_TYPESPEC_WCHAR:
        return "wchar_t";
    case MIDPAR_TYPESPEC_CHAR16:
        return "char16_t";
    case MIDPAR_TYPESPEC_CHAR32:
        return "char32_t";

    case MIDPAR_TYPESPEC_AUTO:
        return "auto";

    case MIDPAR_TYPESPEC_STRUCT:
        return "class";
    case MIDPAR_TYPESPEC_UNION:
        return "union";
    case MIDPAR_TYPESPEC_ENUM:
        return "enum";

    case MIDPAR_TYPESPEC_TEMPLATED:
        return "<templated-type>";

    case MIDPAR_TYPESPEC_UNKNOWN:
        return "<unknown-type>";

    case MIDPAR_TYPESPEC_INVALID:
        return "<invalid-type>";

    case MIDPAR_TYPESPEC_FUNC:
    case MIDPAR_TYPESPEC_FPTR:
    case MIDPAR_TYPESPEC_ARRAY:
        printf("spec = %d\n", spec);
        MID_CRASH("can't convert type spec to str");
    }
}

bool midsema_typespec_is_integral(enum midpar_TypeSpec spec)
{
    return spec == MIDPAR_TYPESPEC_CHAR || spec == MIDPAR_TYPESPEC_SCHAR ||
           spec == MIDPAR_TYPESPEC_UCHAR || spec == MIDPAR_TYPESPEC_WCHAR ||
           spec == MIDPAR_TYPESPEC_CHAR16 || spec == MIDPAR_TYPESPEC_CHAR32 ||
           spec == MIDPAR_TYPESPEC_SHORT || spec == MIDPAR_TYPESPEC_USHORT ||
           spec == MIDPAR_TYPESPEC_INT || spec == MIDPAR_TYPESPEC_UINT ||
           spec == MIDPAR_TYPESPEC_LONG || spec == MIDPAR_TYPESPEC_ULONG ||
           spec == MIDPAR_TYPESPEC_LONGLONG ||
           spec == MIDPAR_TYPESPEC_ULONGLONG || spec == MIDPAR_TYPESPEC_BOOL;
}

bool midsema_typespec_is_signed_integral(enum midpar_TypeSpec spec)
{
    return (spec == MIDPAR_TYPESPEC_CHAR && midtype_char_signed) ||
           spec == MIDPAR_TYPESPEC_SCHAR ||
           (spec == MIDPAR_TYPESPEC_WCHAR && midtype_wchar_signed) ||
           spec == MIDPAR_TYPESPEC_SHORT || spec == MIDPAR_TYPESPEC_INT ||
           spec == MIDPAR_TYPESPEC_LONG || spec == MIDPAR_TYPESPEC_LONGLONG ||
           spec == MIDPAR_TYPESPEC_BOOL;
}

bool midsema_typespec_is_unsigned_integral(enum midpar_TypeSpec spec)
{
    return midsema_typespec_is_integral(spec) &&
           !midsema_typespec_is_signed_integral(spec);
}

bool midsema_typespec_is_floating(enum midpar_TypeSpec spec)
{
    return spec == MIDPAR_TYPESPEC_FLOAT || spec == MIDPAR_TYPESPEC_DOUBLE ||
           spec == MIDPAR_TYPESPEC_LONGDOUBLE;
}

mid_isize midsema_n_indir(const struct midpar_Type *type)
{
    return type->dquals.len - 1;
}

struct midpar_Type midsema_ref_type(const struct midpar_Type *type,
                                    bool *out_failed)
{
    auto ret = midpar_copy_type(type);

    if (!ret.lv_ref && !ret.rv_ref) {
        midgen_dynpush(&ret.dquals, (struct midpar_TypeDataQual){});
        if (out_failed)
            *out_failed = false;
    } else if (out_failed) {
        *out_failed = true;
    }

    return ret;
}

struct midpar_Type midsema_deref_type(const struct midpar_Type *type,
                                      bool *out_failed)
{
    auto ret = midpar_copy_type(type);

    if (ret.dquals.len > 1) {
        // the first element holds the top most ptr
        midgen_dynremove(&ret.dquals, 0);
        if (out_failed)
            *out_failed = false;
    } else if (out_failed) {
        *out_failed = true;
    }

    return ret;
}

static void type_to_str_impl(const struct midpar_Type *type,
                             struct mid_Dynstr *str, const char *decl_name);

static void qual_to_str(const char *qual, struct mid_Dynstr *str,
                        bool leading_space, bool trailing_space)
{
    if (leading_space)
        midstr_append_char(str, ' ');
    midstr_append(str, qual);
    if (trailing_space)
        midstr_append_char(str, ' ');
}

static void squals_to_str(const struct midpar_TypeStorQual *squals,
                          struct mid_Dynstr *str, bool leading_space,
                          bool trailing_space)
{
    bool printed = false;

    if (squals->is_typedef) {
        qual_to_str("typedef", str, leading_space, false);
        printed = true;
    }

    if (squals->is_constexpr) {
        qual_to_str("constexpr", str, printed, false);
        printed = true;
    }

    if (squals->is_static) {
        qual_to_str("static", str, printed, false);
        printed = true;
    }

    if (printed && trailing_space)
        midstr_append_char(str, ' ');
}

static void dquals_to_str(const struct midpar_TypeDataQual *dquals,
                          struct mid_Dynstr *str, bool leading_space,
                          bool trailing_space)
{
    if (dquals->is_const)
        qual_to_str("const", str, leading_space,
                    !dquals->is_volatile && trailing_space);

    if (dquals->is_volatile)
        qual_to_str("volatile", str, dquals->is_const, trailing_space);
}

static void func_spec_to_str(const struct midpar_Type *type,
                             struct mid_Dynstr *str)
{
    assert(type->func.name);

    if (!type->func.scope) {
        midstr_append_printf(str, "<'%s' in an unknown scope>",
                             type->func.name);
    } else if (type->func.scope->type == MIDSEMA_SCOPETYPE_ROOT) {
        midstr_append_printf(str, "<'%s' in the root scope>", type->func.name);
    } else {
        const struct midpar_ASTNode *node = type->func.scope->node;
        midstr_append_printf(str, "<'%s' in scope at %s:%d:%d>",
                             type->func.name, node->start->pos.file,
                             node->start->pos.line, node->start->pos.column);
    }
}

static void class_spec_to_str(const struct midpar_Type *type,
                              struct mid_Dynstr *str)
{
    const struct midpar_Class *class =
        &midsema_deref_identptr(&type->named)->decl->class_;
    if (class->name)
        midstr_append(str, class->name);
    else if (class->type == MIDPAR_CLASSTYPE_CLASS)
        midstr_append(str, "(anonymous class)");
    else if (class->type == MIDPAR_CLASSTYPE_STRUCT)
        midstr_append(str, "(anonymous struct)");
    else
        midstr_append(str, "(anonymous union)");
}

static void type_base_to_str_impl(const struct midpar_Type *type,
                                  struct mid_Dynstr *str, bool recursed)
{
    if (!recursed)
        squals_to_str(&type->squals, str, false, true);

    if (type->spec == MIDPAR_TYPESPEC_FPTR) {
        type_base_to_str_impl(&type->fptr->ret, str, true);
        return;
    } else if (type->spec == MIDPAR_TYPESPEC_ARRAY) {
        type_base_to_str_impl(&type->array->elem, str, true);
        return;
    }

    dquals_to_str(&type->dquals.arr[type->dquals.len - 1], str, false, true);

    if (midsema_typespec_is_named(type->spec)) {
        class_spec_to_str(type, str);
    } else if (type->spec == MIDPAR_TYPESPEC_FUNC) {
        func_spec_to_str(type, str);
    } else {
        midstr_append(str, midsema_typespec_to_str(type->spec));
    }
}

static bool array_uses_parens(const struct midpar_Type *type)
{
    return midsema_n_indir(type) > 0 || midsema_type_is_ref(type);
}

// prints the part of the declarator part of a type up until the decl name
static void declarator_lhs_to_str(const struct midpar_Type *type,
                                  struct mid_Dynstr *str)
{
    bool enclose = false;

    if (type->spec == MIDPAR_TYPESPEC_FPTR) {
        declarator_lhs_to_str(&type->fptr->ret, str);
        enclose = true;
    } else if (type->spec == MIDPAR_TYPESPEC_ARRAY) {
        declarator_lhs_to_str(&type->array->elem, str);
        enclose = array_uses_parens(type);
    }

    if (enclose)
        midstr_append_char(str, '(');

    mid_isize start = type->dquals.len - 2;
    // for fptrs we also wanna print the lower most level of indir cuz there's
    // an extra implicit level
    if (type->spec == MIDPAR_TYPESPEC_FPTR)
        ++start;

    for (mid_isize i = start; i >= 0; --i) {
        midstr_append_char(str, '*');
        dquals_to_str(&type->dquals.arr[i], str, false, true);
    }

    if (type->lv_ref)
        midstr_append_char(str, '&');
    else if (type->rv_ref)
        midstr_append(str, "&&");
}

static void fptr_params_to_str(const struct midpar_TypeFPtr *fptr,
                               struct mid_Dynstr *str)
{
    midstr_append_char(str, '(');

    for (mid_isize i = 0; i < fptr->params.len; ++i) {
        if (i > 0)
            midstr_append(str, ", ");
        type_to_str_impl(&fptr->params.arr[i], str, nullptr);
    }

    if (fptr->variadic)
        midstr_append(str, ", ...");

    midstr_append_char(str, ')');
}

static void declarator_rhs_to_str(const struct midpar_Type *type,
                                  struct mid_Dynstr *str)
{
    if (type->spec == MIDPAR_TYPESPEC_FPTR) {
        midstr_append_char(str, ')');
        fptr_params_to_str(type->fptr, str);

        declarator_rhs_to_str(&type->fptr->ret, str);
    } else if (type->spec == MIDPAR_TYPESPEC_ARRAY) {
        if (array_uses_parens(type))
            midstr_append_char(str, ')');

        if (type->array->len_expr)
            midstr_append_printf(str, "[%" PRIu64 "]", type->array->len);
        else
            midstr_append(str, "[]");

        declarator_rhs_to_str(&type->array->elem, str);
    }
}

static void type_declarator_to_str_impl(const struct midpar_Type *type,
                                        struct mid_Dynstr *str,
                                        const char *decl_name)
{
    declarator_lhs_to_str(type, str);

    if (decl_name)
        midstr_append(str, decl_name);
    else if (str->str[str->len - 1] == ' ')
        // remove trailing whitespaces from the lhs
        midstr_pop(str);

    declarator_rhs_to_str(type, str);
}

static void type_to_str_impl(const struct midpar_Type *type,
                             struct mid_Dynstr *str, const char *decl_name)
{
    if (type->spec == MIDPAR_TYPESPEC_INVALID) {
        midstr_append(str, midsema_typespec_to_str(MIDPAR_TYPESPEC_INVALID));
        return;
    }

    type_base_to_str_impl(type, str, false);

    midstr_append_char(str, ' ');
    mid_isize old_len = str->len;

    type_declarator_to_str_impl(type, str, decl_name);

    // if the declarator was empty we pop the trailing space
    if (str->len == old_len)
        midstr_pop(str);
}

char *midsema_type_base_to_str(const struct midpar_Type *type)
{
    struct mid_Dynstr str = midstr_init();
    type_base_to_str_impl(type, &str, false);
    return str.str;
}

char *midsema_type_declarator_to_str(const struct midpar_Type *type,
                                     const char *decl_name)
{
    struct mid_Dynstr str = midstr_init();
    type_declarator_to_str_impl(type, &str, decl_name);
    return str.str;
}

char *midsema_type_to_str(const struct midpar_Type *type, const char *decl_name)
{
    struct mid_Dynstr str = midstr_init();
    type_to_str_impl(type, &str, decl_name);
    return str.str;
}

/*
 Every integer type has an integer conversion rank defined as follows:

— No two signed integer types other than char and signed char (if char is
signed) shall have the same rank, even if they have the same representation.

— The rank of a signed integer type shall be greater than the rank of any signed
integer type with a smaller size.

— The rank of long long int shall be greater than the rank of long int, which
shall be greater than the rank of int, which shall be greater than the rank of
short int, which shall be greater than the rank of signed char.

— The rank of any unsigned integer type shall equal the rank of the
corresponding signed integer type

— The rank of any standard integer type shall be greater than the rank of any
extended integer type with the same size.

— The rank of char shall equal the rank of signed char and unsigned char.

— The rank of bool shall be less than the rank of all other standard integer
types.

— The ranks of char16_t, char32_t, and wchar_t shall equal the ranks of their
underlying types (3.9.1).

— The rank of any extended signed integer type relative to another extended
signed integer type with the same size is implementation-defined, but still
subject to the other rules for determining the integer conversion rank.

— For all integer types T1, T2, and T3, if T1 has greater rank than T2 and T2
has greater rank than T3, then T1 shall have greater rank than T3.
 */
int32_t midsema_typespec_conv_rank(enum midpar_TypeSpec spec)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_BOOL:
        return 10;

    case MIDPAR_TYPESPEC_CHAR:
    case MIDPAR_TYPESPEC_SCHAR:
    case MIDPAR_TYPESPEC_UCHAR:
        return 20;

    case MIDPAR_TYPESPEC_SHORT:
    case MIDPAR_TYPESPEC_USHORT:
        return 30;

    case MIDPAR_TYPESPEC_INT:
    case MIDPAR_TYPESPEC_UINT:
        return 40;

    case MIDPAR_TYPESPEC_LONG:
    case MIDPAR_TYPESPEC_ULONG:
        return 50;

    case MIDPAR_TYPESPEC_LONGLONG:
    case MIDPAR_TYPESPEC_ULONGLONG:
        return 60;

    case MIDPAR_TYPESPEC_FLOAT:
        return 70;

    case MIDPAR_TYPESPEC_DOUBLE:
        return 80;

    case MIDPAR_TYPESPEC_LONGDOUBLE:
        return 90;

    case MIDPAR_TYPESPEC_WCHAR:
        if (midtype_wchar_signed)
            return midsema_typespec_conv_rank(
                midpar_sint_type_of_width(midtype_wchar_size));
        else
            return midsema_typespec_conv_rank(
                midpar_uint_type_of_width(midtype_wchar_size));
    case MIDPAR_TYPESPEC_CHAR16:
        return midsema_typespec_conv_rank(midpar_uint_type_of_width(16 / 8));
    case MIDPAR_TYPESPEC_CHAR32:
        return midsema_typespec_conv_rank(midpar_uint_type_of_width(32 / 8));

    default:
        MID_CRASH("type doesn't have a rank");
    }
}

struct mid_APInt midsema_integral_typespec_max(enum midpar_TypeSpec spec)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_CHAR:
        return midint_copy(midtype_char_signed ? midtype_char_smax()
                                               : midtype_char_umax());
    case MIDPAR_TYPESPEC_SCHAR:
        return midint_copy(midtype_char_smax());
    case MIDPAR_TYPESPEC_UCHAR:
        return midint_copy(midtype_char_umax());
    case MIDPAR_TYPESPEC_WCHAR:
        if (midtype_wchar_signed)
            return midsema_integral_typespec_max(
                midpar_sint_type_of_width(midtype_wchar_size));
        else
            return midsema_integral_typespec_max(
                midpar_uint_type_of_width(midtype_wchar_size));
    case MIDPAR_TYPESPEC_CHAR16:
        return midsema_integral_typespec_max(midpar_uint_type_of_width(16 / 8));
    case MIDPAR_TYPESPEC_CHAR32:
        return midsema_integral_typespec_max(midpar_uint_type_of_width(32 / 8));

    case MIDPAR_TYPESPEC_SHORT:
        return midint_copy(midtype_short_smax());
    case MIDPAR_TYPESPEC_USHORT:
        return midint_copy(midtype_short_umax());

    case MIDPAR_TYPESPEC_INT:
        return midint_copy(midtype_int_smax());
    case MIDPAR_TYPESPEC_UINT:
        return midint_copy(midtype_int_umax());

    case MIDPAR_TYPESPEC_LONG:
        return midint_copy(midtype_long_smax());
    case MIDPAR_TYPESPEC_ULONG:
        return midint_copy(midtype_long_umax());

    case MIDPAR_TYPESPEC_LONGLONG:
        return midint_copy(midtype_longlong_smax());
    case MIDPAR_TYPESPEC_ULONGLONG:
        return midint_copy(midtype_longlong_umax());

    case MIDPAR_TYPESPEC_BOOL:
        return midint_one(midtype_bool_size * 8);

    default:
        assert(!midsema_typespec_is_integral(spec));
        MID_CRASH("spec isn't integral");
    }
}

struct mid_APInt midsema_integral_typespec_min(enum midpar_TypeSpec spec)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_CHAR:
        if (midtype_char_signed)
            return midint_copy(midtype_char_smin());
        else
            return midint_zero(midtype_char_size * 8);
    case MIDPAR_TYPESPEC_SCHAR:
        return midint_copy(midtype_char_smin());
    case MIDPAR_TYPESPEC_UCHAR:
        return midint_zero(midtype_char_size * 8);
    case MIDPAR_TYPESPEC_WCHAR:
        if (midtype_wchar_signed)
            return midsema_integral_typespec_min(
                midpar_sint_type_of_width(midtype_wchar_size));
        else
            return midint_zero(midtype_wchar_size * 8);
    case MIDPAR_TYPESPEC_CHAR16:
        return midint_zero(16);
    case MIDPAR_TYPESPEC_CHAR32:
        return midint_zero(32);

    case MIDPAR_TYPESPEC_SHORT:
        return midint_copy(midtype_short_smin());
    case MIDPAR_TYPESPEC_USHORT:
        return midint_zero(midtype_short_size * 8);

    case MIDPAR_TYPESPEC_INT:
        return midint_copy(midtype_int_smin());
    case MIDPAR_TYPESPEC_UINT:
        return midint_zero(midtype_int_size * 8);

    case MIDPAR_TYPESPEC_LONG:
        return midint_copy(midtype_long_smin());
    case MIDPAR_TYPESPEC_ULONG:
        return midint_zero(midtype_long_size * 8);

    case MIDPAR_TYPESPEC_LONGLONG:
        return midint_copy(midtype_longlong_smin());
    case MIDPAR_TYPESPEC_ULONGLONG:
        return midint_zero(midtype_longlong_size * 8);

    case MIDPAR_TYPESPEC_BOOL:
        return midint_zero(midtype_bool_size * 8);

    default:
        assert(!midsema_typespec_is_integral(spec));
        MID_CRASH("spec isn't integral");
    }
}

enum midpar_TypeSpec midsema_integral_typespec_prom(enum midpar_TypeSpec spec)
{
    assert(midsema_typespec_is_integral(spec));

    if (spec == MIDPAR_TYPESPEC_BOOL)
        return MIDPAR_TYPESPEC_INT;

    int32_t spec_rank = midsema_typespec_conv_rank(spec);
    int32_t int_rank = midsema_typespec_conv_rank(MIDPAR_TYPESPEC_INT);

    if (spec_rank < int_rank) {
        uint_least32_t spec_size = midsema_typespec_size(spec);

        if (midtype_int_size > spec_size)
            return MIDPAR_TYPESPEC_INT;
        else
            // if spec is an unsigned type as big as an int then an unsigned
            // int is needed to fit it
            return midsema_typespec_is_signed_integral(spec)
                       ? MIDPAR_TYPESPEC_INT
                       : MIDPAR_TYPESPEC_UINT;
    } else {
        return spec;
    }
}

bool midsema_type_is_scalar(const struct midpar_Type *type)
{
    return midsema_n_indir(type) > 0 || type->spec == MIDPAR_TYPESPEC_ENUM ||
           midsema_typespec_is_integral(type->spec) ||
           midsema_typespec_is_floating(type->spec);
}

bool midsema_type_is_arithmetic(const struct midpar_Type *type)
{
    return midsema_type_is_integral(type) || midsema_type_is_floating(type);
}

bool midsema_type_is_integral(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 &&
           midsema_typespec_is_integral(type->spec);
}

bool midsema_type_is_floating(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 &&
           midsema_typespec_is_floating(type->spec);
}

bool midsema_type_is_ref(const struct midpar_Type *type)
{
    return type->lv_ref || type->rv_ref;
}

bool midsema_type_is_literal(const struct midpar_Type *type)
{
    if (midsema_type_is_scalar(type) || midsema_type_is_ref(type)) {
        return true;

    } else if (midsema_type_is_array(type)) {
        return midsema_type_is_literal(&type->array->elem);

    } else if (midsema_type_is_class(type)) {
        const struct midsema_Ident *ident =
            midsema_deref_identptr(&type->named);
        assert(ident->def);
        assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);
        return midsema_class_is_literal(&ident->def->class_);
    } else {
        return false;
    }
}

bool midsema_type_dquals_are_same(const struct midpar_TypeDataQual *a,
                                  mid_isize n_a,
                                  const struct midpar_TypeDataQual *b,
                                  mid_isize n_b)
{
    if (n_a != n_b)
        return false;

    for (mid_isize i = 0; i < n_a; ++i) {
        if (a[i].is_const != b[i].is_const ||
            a[i].is_volatile != b[i].is_volatile)
            return false;
    }

    return true;
}

bool midsema_type_squals_are_same(const struct midpar_TypeStorQual *a,
                                  const struct midpar_TypeStorQual *b)
{
    return memcmp(a, b, sizeof(*a)) == 0;
}

bool midsema_type_is_void(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_VOID;
}

bool midsema_type_is_void_ptr(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 1 && type->spec == MIDPAR_TYPESPEC_VOID;
}

bool midsema_type_is_nullptr_t(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_NULLPTR;
}

bool midsema_type_is_typecheckable(const struct midpar_Type *type)
{
    return midsema_typespec_is_typecheckable(type->spec);
}

static bool class_type_is_literal(const struct midpar_Type *type)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    return midsema_class_is_aggregate(&ident->def->class_);
}

bool midsema_type_is_aggregate(const struct midpar_Type *type)
{
    if (midsema_type_is_class(type))
        return class_type_is_literal(type);
    else
        return midsema_type_is_array(type);
}

enum midlit_ValueKind
midsema_type_lit_value_kind(const struct midpar_Type *type)
{
    if (midsema_n_indir(type) > 0)
        return MIDLIT_VALUE_PTR;

    switch (type->spec) {
    case MIDPAR_TYPESPEC_CHAR:
        return midtype_char_signed ? MIDLIT_VALUE_SIGNED_INT
                                   : MIDLIT_VALUE_UNSIGNED_INT;

    case MIDPAR_TYPESPEC_WCHAR:
        return midtype_wchar_signed ? MIDLIT_VALUE_SIGNED_INT
                                    : MIDLIT_VALUE_UNSIGNED_INT;

    case MIDPAR_TYPESPEC_BOOL:
        return MIDLIT_VALUE_BOOL;

    case MIDPAR_TYPESPEC_SCHAR:
    case MIDPAR_TYPESPEC_UCHAR:
    case MIDPAR_TYPESPEC_CHAR16:
    case MIDPAR_TYPESPEC_CHAR32:
    case MIDPAR_TYPESPEC_SHORT:
    case MIDPAR_TYPESPEC_INT:
    case MIDPAR_TYPESPEC_LONG:
    case MIDPAR_TYPESPEC_LONGLONG:
        return MIDLIT_VALUE_SIGNED_INT;

    case MIDPAR_TYPESPEC_USHORT:
    case MIDPAR_TYPESPEC_UINT:
    case MIDPAR_TYPESPEC_ULONG:
    case MIDPAR_TYPESPEC_ULONGLONG:
        return MIDLIT_VALUE_UNSIGNED_INT;

    case MIDPAR_TYPESPEC_FLOAT:
    case MIDPAR_TYPESPEC_DOUBLE:
    case MIDPAR_TYPESPEC_LONGDOUBLE:
        return MIDLIT_VALUE_FLOAT;

    case MIDPAR_TYPESPEC_NULLPTR:
        return MIDLIT_VALUE_PTR;

    case MIDPAR_TYPESPEC_STRUCT:
        if (midsema_type_is_literal(type))
            return MIDLIT_VALUE_STRUCT;
        else
            MID_CRASH("not a literal value");

    case MIDPAR_TYPESPEC_UNION:
        if (midsema_type_is_literal(type))
            return MIDLIT_VALUE_UNION;
        else
            MID_CRASH("not a literal value");

    case MIDPAR_TYPESPEC_ARRAY:
        if (midsema_type_is_literal(type))
            return MIDLIT_VALUE_ARRAY;
        else
            MID_CRASH("not a literal value");

    default:
        MID_CRASH("not a literal value");
    }
}

enum midflt_Kind midsema_typespec_get_flt_kind(enum midpar_TypeSpec spec)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_FLOAT:
        return midtype_float_kind;

    case MIDPAR_TYPESPEC_DOUBLE:
        return midtype_double_kind;

    case MIDPAR_TYPESPEC_LONGDOUBLE:
        return midtype_longdouble_kind;

    default:
        MID_CRASH("type spec is not floating point");
    }
}

int_least32_t midsema_typespec_size(enum midpar_TypeSpec spec)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_BOOL:
        return midtype_bool_size;

    case MIDPAR_TYPESPEC_NULLPTR:
        return midtype_ptr_size;

    case MIDPAR_TYPESPEC_CHAR:
    case MIDPAR_TYPESPEC_SCHAR:
    case MIDPAR_TYPESPEC_UCHAR:
        return midtype_char_size;

    case MIDPAR_TYPESPEC_WCHAR:
        return midtype_wchar_size;

    case MIDPAR_TYPESPEC_CHAR16:
        return 2;

    case MIDPAR_TYPESPEC_CHAR32:
        return 4;

    case MIDPAR_TYPESPEC_SHORT:
    case MIDPAR_TYPESPEC_USHORT:
        return midtype_short_size;

    case MIDPAR_TYPESPEC_INT:
    case MIDPAR_TYPESPEC_UINT:
        return midtype_int_size;

    case MIDPAR_TYPESPEC_LONG:
    case MIDPAR_TYPESPEC_ULONG:
        return midtype_long_size;

    case MIDPAR_TYPESPEC_LONGLONG:
    case MIDPAR_TYPESPEC_ULONGLONG:
        return midtype_longlong_size;

    case MIDPAR_TYPESPEC_FLOAT:
        return midtype_float_size;

    case MIDPAR_TYPESPEC_DOUBLE:
        return midtype_double_size;

    case MIDPAR_TYPESPEC_LONGDOUBLE:
        return midtype_longdouble_size;

    default:
        MID_CRASH("can't get size of type spec");
    }
}

struct mid_APInt midsema_type_size(const struct midpar_Type *type)
{
    if (midsema_n_indir(type) || type->spec == MIDPAR_TYPESPEC_NULLPTR)
        return midint_init(64, midtype_ptr_size, false);

    switch (type->spec) {
    case MIDPAR_TYPESPEC_CHAR:
    case MIDPAR_TYPESPEC_SCHAR:
    case MIDPAR_TYPESPEC_UCHAR:
        return midint_init(64, midtype_char_size, false);

    case MIDPAR_TYPESPEC_WCHAR:
        return midint_init(64, midtype_wchar_size, false);

    case MIDPAR_TYPESPEC_CHAR16:
        return midint_init(64, 2, false);

    case MIDPAR_TYPESPEC_CHAR32:
        return midint_init(64, 4, false);

    case MIDPAR_TYPESPEC_SHORT:
    case MIDPAR_TYPESPEC_USHORT:
        return midint_init(64, midtype_short_size, false);

    case MIDPAR_TYPESPEC_INT:
    case MIDPAR_TYPESPEC_UINT:
        return midint_init(64, midtype_int_size, false);

    case MIDPAR_TYPESPEC_LONG:
    case MIDPAR_TYPESPEC_ULONG:
        return midint_init(64, midtype_long_size, false);

    case MIDPAR_TYPESPEC_LONGLONG:
    case MIDPAR_TYPESPEC_ULONGLONG:
        return midint_init(64, midtype_longlong_size, false);

    case MIDPAR_TYPESPEC_FLOAT:
        return midint_init(64, midtype_float_size, false);

    case MIDPAR_TYPESPEC_DOUBLE:
        return midint_init(64, midtype_double_size, false);

    case MIDPAR_TYPESPEC_LONGDOUBLE:
        return midint_init(64, midtype_longdouble_size, false);

    case MIDPAR_TYPESPEC_ARRAY: {
        struct mid_APInt elem_size = midsema_type_size(&type->array->elem);
        midint_mul_uimm(&elem_size, type->array->len);
        return elem_size;
    }

    default:
        MID_CRASH("type doesn't have a size");
    }
}

struct mid_APInt midsema_sizeof_type(const struct midpar_Type *type)
{
    struct mid_APInt bytes = midsema_type_size(type);
    auto char_bytes = midint_init(64, midtype_char_size, false);
    midint_udiv(&bytes, &char_bytes);

    midint_deinit(&char_bytes);
    return bytes;
}

bool midsema_type_is_class(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 &&
           (type->spec == MIDPAR_TYPESPEC_STRUCT ||
            type->spec == MIDPAR_TYPESPEC_UNION);
}

bool midsema_type_is_union(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 & type->spec == MIDPAR_TYPESPEC_UNION;
}

bool midsema_type_is_struct(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 & type->spec == MIDPAR_TYPESPEC_STRUCT;
}

bool midsema_type_is_array(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_ARRAY;
}

bool midsema_type_is_array_of_class(const struct midpar_Type *type)
{
    return midsema_type_is_array(type) &&
           midsema_type_is_class(&type->array->elem);
}

bool midsema_type_is_n_dim_array_of_class(const struct midpar_Type *type)
{
    if (!midsema_type_is_array(type))
        return false;

    return midsema_type_is_class(&type->array->elem) ||
           midsema_type_is_n_dim_array_of_class(&type->array->elem);
}

static bool class_type_has_trivial_dtor(const struct midpar_Type *type)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    return midsema_class_has_trivial_dtor(&ident->def->class_);
}

bool midsema_type_has_trivial_dtor(const struct midpar_Type *type)
{
    if (midsema_type_is_class(type))
        return class_type_has_trivial_dtor(type);
    else if (midsema_type_is_array(type))
        return midsema_type_has_trivial_dtor(&type->array->elem);
    else
        return true;
}

static bool class_type_trivially_constructible(const struct midpar_Type *type)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    return midsema_class_is_trivially_constructible(&ident->def->class_);
}

bool midsema_type_is_trivially_constructible(const struct midpar_Type *type)
{
    if (midsema_type_is_class(type))
        return class_type_trivially_constructible(type);
    else if (midsema_type_is_array(type))
        return midsema_type_is_trivially_constructible(&type->array->elem);
    else
        return true;
}

static bool class_type_has_trivial_default_ctor(const struct midpar_Type *type)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    return midsema_class_has_trivial_default_ctor(&ident->def->class_);
}

static bool
class_type_is_default_constructible(const struct midpar_Type *type,
                                    const struct midsema_Scope *scope)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(&ident->def->class_, scope);
    return midsema_class_is_default_constructible(&ident->def->class_,
                                                  priviledge);
}

static bool
class_type_is_const_default_constructible(const struct midpar_Type *type,
                                          const struct midsema_Scope *scope)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(&ident->def->class_, scope);
    return midsema_class_is_const_default_constructible(&ident->def->class_,
                                                        priviledge);
}

static bool
class_type_is_const_value_constructible(const struct midpar_Type *type,
                                        const struct midsema_Scope *scope)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(&ident->def->class_, scope);
    return midsema_class_is_const_value_constructible(&ident->def->class_,
                                                      priviledge);
}

static bool
class_type_is_constexpr_default_constructible(const struct midpar_Type *type,
                                              const struct midsema_Scope *scope)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(&ident->def->class_, scope);
    return midsema_class_is_constexpr_default_constructible(&ident->def->class_,
                                                            priviledge);
}

static bool
class_type_is_constexpr_value_constructible(const struct midpar_Type *type,
                                            const struct midsema_Scope *scope)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(&ident->def->class_, scope);
    return midsema_class_is_constexpr_default_constructible(&ident->def->class_,
                                                            priviledge);
}

bool midsema_type_has_trivial_default_ctor(const struct midpar_Type *type)
{
    if (midsema_type_is_incomplete(type))
        return false;

    if (midsema_type_is_class(type))
        return class_type_has_trivial_default_ctor(type);
    else if (midsema_type_is_array(type))
        return midsema_type_has_trivial_default_ctor(&type->array->elem);
    else if (midsema_type_is_ref(type))
        return false;
    else
        return true;
}

static bool
class_type_has_user_provided_default_ctor(const struct midpar_Type *type)
{
    const struct midpar_Class *class_ =
        &midsema_deref_identptr(&type->named)->def->class_;
    if (!class_)
        return false;

    return midsema_class_has_user_provided_default_ctor(class_);
}

bool midsema_type_has_user_provided_default_ctor(const struct midpar_Type *type)
{
    if (midsema_type_is_incomplete(type))
        return false;

    if (midsema_type_is_class(type))
        return class_type_has_user_provided_default_ctor(type);
    else if (midsema_type_is_array(type))
        return midsema_type_has_user_provided_default_ctor(&type->array->elem);
    else
        return false;
}

bool midsema_type_is_default_constructible(const struct midpar_Type *type,
                                           const struct midsema_Scope *scope)
{
    if (midsema_type_is_incomplete(type))
        return false;

    if (midsema_type_is_class(type))
        return class_type_is_default_constructible(type, scope);
    else if (midsema_type_is_array(type))
        return midsema_type_is_default_constructible(&type->array->elem, scope);
    else if (midsema_type_is_ref(type))
        return false;
    else
        return true;
}

bool midsema_type_is_const_default_constructible(
    const struct midpar_Type *type, const struct midsema_Scope *scope)
{
    if (midsema_type_is_ref(type))
        return false;
    else if (midsema_type_is_incomplete(type))
        return false;

    if (midsema_type_is_class(type))
        return class_type_is_const_default_constructible(type, scope);
    else if (midsema_type_is_array(type))
        return midsema_type_is_const_default_constructible(&type->array->elem,
                                                           scope);
    else
        return false;
}

bool midsema_type_is_const_value_constructible(
    const struct midpar_Type *type, const struct midsema_Scope *scope)
{
    if (midsema_type_is_ref(type))
        return false;
    else if (midsema_type_is_incomplete(type))
        return false;

    if (midsema_type_is_class(type))
        return class_type_is_const_value_constructible(type, scope);
    else if (midsema_type_is_array(type))
        return midsema_type_is_const_value_constructible(&type->array->elem,
                                                         scope);
    else
        return true;
}

bool midsema_type_is_constexpr_default_constructible(
    const struct midpar_Type *type, const struct midsema_Scope *scope)
{
    if (midsema_type_is_incomplete(type))
        return false;

    if (midsema_type_is_class(type))
        return class_type_is_constexpr_default_constructible(type, scope);
    else if (midsema_type_is_array(type))
        return midsema_type_is_constexpr_default_constructible(
            &type->array->elem, scope);
    else if (midsema_type_is_ref(type))
        return false;
    else
        return false;
}

bool midsema_type_is_constexpr_value_constructible(
    const struct midpar_Type *type, const struct midsema_Scope *scope)
{
    if (midsema_type_is_incomplete(type))
        return false;

    if (midsema_type_is_class(type))
        return class_type_is_constexpr_value_constructible(type, scope);
    else if (midsema_type_is_array(type))
        return midsema_type_is_constexpr_value_constructible(&type->array->elem,
                                                             scope);
    else if (midsema_type_is_ref(type))
        return false;
    else
        return true;
}

static bool class_type_is_value_constructible(const struct midpar_Type *type,
                                              const struct midsema_Scope *scope)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(&ident->def->class_, scope);
    return midsema_class_can_value_init(&ident->def->class_, priviledge);
}

bool midsema_type_is_value_constructible(const struct midpar_Type *type,
                                         const struct midsema_Scope *scope)
{
    if (midsema_type_is_ref(type))
        return false;
    else if (midsema_type_is_incomplete(type))
        return false;

    if (midsema_type_is_class(type))
        return class_type_is_value_constructible(type, scope);
    else if (midsema_type_is_array(type))
        return midsema_type_is_value_constructible(&type->array->elem, scope);
    else
        return true;
}

bool midsema_type_is_incomplete(const struct midpar_Type *type)
{
    if (midsema_type_is_ref(type))
        return false;

    if (midsema_type_is_void(type)) {
        return true;
    } else if (midsema_type_is_array(type)) {
        if (!type->array->len_expr)
            return true;
        else
            return midsema_type_is_incomplete(&type->array->elem);
    } else if (midsema_type_is_class(type) || midsema_type_is_enum(type)) {
        const struct midsema_Ident *ident =
            midsema_deref_identptr(&type->named);
        return !ident->def;
    } else {
        return false;
    }
}

bool midsema_type_is_enum(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_ENUM;
}

bool midsema_type_is_unscoped_enum(const struct midpar_Type *type)
{
    // TODO: implement this once i implement enums
    return midsema_type_is_enum(type);
}

static bool constexpr_default_init_arr(const struct midpar_Type *type,
                                       struct midlit_Array *out_val)
{
    out_val->len = type->array->len;
    out_val->elems = mid_malloc(out_val->len * sizeof(*out_val->elems));

    if (out_val->len == 0)
        return true;

    if (!midsema_type_constexpr_default_init(&type->array->elem,
                                             &out_val->elems[0])) {
        free(out_val->elems);
        return false;
    }

    out_val->elems[0].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
    out_val->elems[0].raw_info.arr = midlit_get_arr_info(out_val);

    for (uint_least64_t i = 1; i < out_val->len; ++i) {
        out_val->elems[i] = midlit_copy_value(&out_val->elems[0]);
        out_val->elems[i].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
        out_val->elems[i].raw_info.arr = midlit_get_arr_info(out_val);
    }

    return true;
}

static bool value_init_arr(const struct midpar_Type *type,
                           struct midlit_Array *out_val)
{
    out_val->len = type->array->len;
    if (out_val->len == 0)
        return true;

    struct midlit_Value elem;
    if (!midsema_type_constexpr_value_init(&type->array->elem, &elem)) {
        return false;
    }

    out_val->elems = mid_calloc(out_val->len, sizeof(*out_val->elems));

    out_val->elems[0] = elem;
    out_val->elems[0].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
    out_val->elems[0].raw_info.arr = midlit_get_arr_info(out_val);

    for (uint_least64_t i = 1; i < out_val->len; ++i) {
        out_val->elems[i] = midlit_copy_value(&elem);
        out_val->elems[i].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
        out_val->elems[i].raw_info.arr = midlit_get_arr_info(out_val);
    }

    return true;
}

static struct midlit_Array zero_init_arr(const struct midpar_Type *type)
{
    struct midlit_Array val = {.len = type->array->len};
    if (val.len == 0)
        return val;

    struct midlit_Value elem =
        midsema_type_constexpr_zero_init(&type->array->elem);

    val.elems = mid_calloc(val.len, sizeof(*val.elems));

    val.elems[0] = elem;
    val.elems[0].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
    val.elems[0].raw_info.arr = midlit_get_arr_info(&val);

    for (uint_least64_t i = 1; i < val.len; ++i) {
        val.elems[i] = midlit_copy_value(&elem);
        val.elems[i].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
        val.elems[i].raw_info.arr = midlit_get_arr_info(&val);
    }

    return val;
}

bool midsema_type_constexpr_default_init(const struct midpar_Type *type,
                                         struct midlit_Value *out_val)
{
    *out_val = (struct midlit_Value){};

    if (midsema_type_is_ref(type)) {
        return false;
    } else if (midsema_n_indir(type) > 0) {
        return false;
    }

    out_val->raw_kind = midsema_type_lit_value_kind(type);

    if (type->spec == MIDPAR_TYPESPEC_ARRAY) {
        return constexpr_default_init_arr(type, &out_val->raw_v.arr);
    } else if (type->spec == MIDPAR_TYPESPEC_STRUCT) {
        struct midpar_Class *class =
            &midsema_deref_identptr(&type->named)->def->class_;
        return midsema_constexpr_default_init_struct(class,
                                                     &out_val->raw_v.struct_);
    } else if (type->spec == MIDPAR_TYPESPEC_UNION) {
        struct midpar_Class *class =
            &midsema_deref_identptr(&type->named)->def->class_;
        return midsema_constexpr_default_init_union(class,
                                                    &out_val->raw_v.union_);
    }

    return false;
}

static struct midlit_Value zero_init_basic(const struct midpar_Type *type)
{
    struct midlit_Value val = {};

    if (midsema_type_is_ref(type)) {
        val.raw_kind = MIDLIT_VALUE_REF;
        return val;
    } else if (midsema_n_indir(type) > 0) {
        val.raw_kind = MIDLIT_VALUE_PTR;
        val.raw_v.ptr = (struct midlit_Ptr){.is_null = true};
        return val;
    }

    val.raw_kind = midsema_type_lit_value_kind(type);

    switch (type->spec) {
    case MIDPAR_TYPESPEC_CHAR:
    case MIDPAR_TYPESPEC_SCHAR:
    case MIDPAR_TYPESPEC_UCHAR:
        val.raw_v.i = midint_zero(midtype_char_size * 8);
        break;

    case MIDPAR_TYPESPEC_WCHAR:
        val.raw_v.i = midint_zero(midtype_wchar_size * 8);
        break;

    case MIDPAR_TYPESPEC_CHAR16:
        val.raw_v.i = midint_zero(16);
        break;

    case MIDPAR_TYPESPEC_CHAR32:
        val.raw_v.i = midint_zero(32);
        break;

    case MIDPAR_TYPESPEC_SHORT:
    case MIDPAR_TYPESPEC_USHORT:
        val.raw_v.i = midint_zero(midtype_short_size);
        break;

    case MIDPAR_TYPESPEC_INT:
    case MIDPAR_TYPESPEC_UINT:
        val.raw_v.i = midint_zero(midtype_int_size);
        break;

    case MIDPAR_TYPESPEC_LONG:
    case MIDPAR_TYPESPEC_ULONG:
        val.raw_v.i = midint_zero(midtype_long_size);
        break;

    case MIDPAR_TYPESPEC_LONGLONG:
    case MIDPAR_TYPESPEC_ULONGLONG:
        val.raw_v.i = midint_zero(midtype_longlong_size);
        break;

    case MIDPAR_TYPESPEC_FLOAT:
        val.raw_v.flt =
            midflt_init(0.0, midtype_float_kind, midcmd_get_fpu()->rmode);
        break;

    case MIDPAR_TYPESPEC_DOUBLE:
        val.raw_v.flt =
            midflt_init(0.0, midtype_double_kind, midcmd_get_fpu()->rmode);
        break;

    case MIDPAR_TYPESPEC_LONGDOUBLE:
        val.raw_v.flt =
            midflt_init(0.0, midtype_longdouble_kind, midcmd_get_fpu()->rmode);
        break;

    default:
        MID_CRASH("can't zero init this type");
    }

    return val;
}

struct midlit_Value
midsema_type_constexpr_zero_init(const struct midpar_Type *type)
{
    struct midlit_Value val = {};

    if (midsema_type_is_class(type)) {
        struct midpar_Class *class =
            &midsema_deref_identptr(&type->named)->def->class_;
        if (midsema_type_is_struct(type)) {
            val.raw_kind = MIDLIT_VALUE_STRUCT;
            val.raw_v.struct_ = midsema_constexpr_zero_init_struct(class);
        } else {
            val.raw_kind = MIDLIT_VALUE_UNION;
            val.raw_v.union_ = midsema_constexpr_zero_init_union(class);
        }
    } else if (midsema_type_is_array(type)) {
        val.raw_kind = MIDLIT_VALUE_ARRAY;
        val.raw_v.arr = zero_init_arr(type);
    } else {
        val = zero_init_basic(type);
    }

    return val;
}

bool midsema_type_constexpr_value_init(const struct midpar_Type *type,
                                       struct midlit_Value *out_val)
{
    *out_val = (struct midlit_Value){};

    if (midsema_type_is_ref(type)) {
        return false;
    } else if (midsema_n_indir(type) > 0) {
        out_val->raw_kind = MIDLIT_VALUE_PTR;
        out_val->raw_v.ptr = (struct midlit_Ptr){.is_null = true};
        return true;
    }

    if (midsema_type_is_class(type)) {
        struct midpar_Class *class =
            &midsema_deref_identptr(&type->named)->def->class_;
        if (midsema_type_is_struct(type)) {
            out_val->raw_kind = MIDLIT_VALUE_STRUCT;
            return midsema_constexpr_value_init_struct(class,
                                                       &out_val->raw_v.struct_);
        } else {
            out_val->raw_kind = MIDLIT_VALUE_UNION;
            return midsema_constexpr_value_init_union(class,
                                                      &out_val->raw_v.union_);
        }
    } else if (midsema_type_is_array(type)) {
        out_val->raw_kind = MIDLIT_VALUE_ARRAY;
        return value_init_arr(type, &out_val->raw_v.arr);
    } else {
        *out_val = zero_init_basic(type);
        return true;
    }
}

bool midsema_type_constexpr_copy_init(const struct midpar_Type *type,
                                      const struct midpar_Expr *src,
                                      const struct midpar_FuncDecl *ctor,
                                      const struct midsema_Scope *scope,
                                      struct midlit_Value *out_val)
{
    if (ctor) {
        bool failed;
        *out_val = midsema_eval_call_to_func(
            ctor,
            &(struct midpar_ExprSpan){.arr = (struct midpar_Expr **)&src,
                                      .len = 1},
            scope, &failed);
        return !failed;
    }

    bool failed;
    *out_val =
        midsema_eval_expr(src, scope, &failed, midsema_type_is_ref(type));
    if (failed)
        return false;

    return true;
}

bool midsema_type_constexpr_direct_init(const struct midpar_Type *type,
                                        const struct midpar_ExprSpan *args,
                                        const struct midpar_FuncDecl *ctor,
                                        const struct midsema_Scope *scope,
                                        struct midlit_Value *out_val)
{
    if (ctor) {
        bool failed;
        *out_val = midsema_eval_call_to_func(ctor, args, scope, &failed);
        return !failed;
    }

    if (args->len == 0)
        return midsema_type_constexpr_value_init(type, out_val);
    else if (args->len != 1)
        return false;

    bool failed;
    *out_val = midsema_eval_expr(args->arr[0], scope, &failed,
                                 midsema_type_is_ref(type));
    if (failed)
        return false;

    return true;
}

bool midsema_type_constexpr_aggregate_init(const struct midpar_Type *type,
                                           const struct midpar_ExprSpan *args,
                                           const struct midsema_Scope *scope,
                                           struct midlit_Value *out_val)
{
    bool failed;
    *out_val = midsema_eval_aggr_init(type, args, scope, &failed);

    return !failed;
}

/*
static bool can_implicitly_convert_dquals(const struct midpar_TypeDataQual *src,
                                          const struct midpar_TypeDataQual *dst)
{
    if (dst->is_const && !src->is_const)
        return false;
    if (dst->is_volatile && !src->is_volatile)
        return false;

    return true;
}

bool midsema_can_constexpr_implicit_cast_type(const struct midpar_Type *src,
                                              const struct midpar_Type *dst)
{
    if (src->spec == MIDPAR_TYPESPEC_UNKNOWN ||
        dst->spec == MIDPAR_TYPESPEC_UNKNOWN)
        return false;
    if (src->spec == MIDPAR_TYPESPEC_TEMPLATED ||
        dst->spec == MIDPAR_TYPESPEC_TEMPLATED)
        return false;

    // make sure dquals match
    for (mid_isize i = 0; i < MID_MIN(src->dquals.len, dst->dquals.len) - 1;
         ++i) {
        mid_isize src_i = src->dquals.len - i - 1;
        mid_isize dst_i = dst->dquals.len - i - 1;

        if (!can_implicitly_convert_dquals(&src->dquals.arr[src_i],
                                           &dst->dquals.arr[dst_i]))
            return false;
    }

    if (midsema_types_are_same(src, dst, true))
        return true;

    bool src_int = midsema_type_is_integral(src);
    bool src_flt = midsema_type_is_floating(src);
    bool dst_int = midsema_type_is_integral(src);
    bool dst_flt = midsema_type_is_floating(src);

    if ((src_int && dst_flt) || (src_flt && dst_int))
        return true;

    bool src_ptr = midsema_n_indir(src) > 0;
    bool dst_ptr = midsema_n_indir(dst) > 0;

    bool dst_void_ptr = midsema_type_is_void_ptr(dst);
    if (src_ptr && dst_void_ptr)
        return true;
    if (midsema_type_is_nullptr_t(src) && dst_ptr)
        return true;

    if (src->spec == MIDPAR_TYPESPEC_ARRAY && dst_ptr) {
        struct midpar_Type src_as_ptr =
            midsema_ref_type(&src->array->elem, nullptr);
        bool convertible =
            midsema_can_constexpr_implicit_cast_type(&src_as_ptr, dst);
        midpar_Type_deinit(&src_as_ptr);
        return convertible;
    }

    return false;
}
*/

static bool func_types_are_same(const struct midpar_TypeFunc *a,
                                const struct midpar_TypeFunc *b)
{
    return a->scope != b->scope || a->name != b->name;
}

static bool fptr_types_are_same(const struct midpar_TypeFPtr *a,
                                const struct midpar_TypeFPtr *b)
{
    if (a->variadic != b->variadic)
        return false;
    if (!midsema_types_are_same(&a->ret, &b->ret))
        return false;
    if (a->params.len != b->params.len)
        return false;

    for (mid_isize i = 0; i < a->params.len; ++i) {
        const struct midpar_Type *a_param = &a->params.arr[i];
        const struct midpar_Type *b_param = &b->params.arr[i];

        if (!midsema_types_have_same_base(a_param, b_param, true))
            return false;
        else if (a_param->lv_ref != b_param->lv_ref)
            return false;
        else if (a_param->rv_ref != b_param->rv_ref)
            return false;
    }

    return true;
}

static bool array_types_are_same(const struct midpar_TypeArray *a,
                                 const struct midpar_TypeArray *b)
{
    if (a->len != b->len)
        return false;

    return midsema_types_are_same(&a->elem, &b->elem);
}

static bool named_types_are_same(const struct midsema_Ident *a,
                                 const struct midsema_Ident *b)
{
    return a == b;
}

bool midsema_types_have_same_base(const struct midpar_Type *a,
                                  const struct midpar_Type *b,
                                  bool ignore_top_level_dqual)
{
    if (a->spec != b->spec)
        return false;
    if (midsema_n_indir(a) != midsema_n_indir(b))
        return false;

    for (mid_isize i = ignore_top_level_dqual; i < a->dquals.len; ++i) {
        if (memcmp(&a->dquals.arr[i], &b->dquals.arr[i],
                   sizeof(*a->dquals.arr)) != 0)
            return false;
    }

    if (midsema_typespec_is_named(a->spec))
        return named_types_are_same(midsema_deref_identptr(&a->named),
                                    midsema_deref_identptr(&b->named));
    else if (a->spec == MIDPAR_TYPESPEC_ARRAY)
        return array_types_are_same(a->array, b->array);
    else if (a->spec == MIDPAR_TYPESPEC_FPTR)
        return fptr_types_are_same(a->fptr, b->fptr);
    else if (a->spec == MIDPAR_TYPESPEC_FUNC)
        return func_types_are_same(&a->func, &b->func);

    return true;
}

bool midsema_type_is_ref_related(const struct midpar_Type *a,
                                 const struct midpar_Type *b)
{
    if (midsema_types_have_same_base(a, b, true))
        return true;

    return midsema_type_is_or_derives_from_base(a, b);
}

bool midsema_types_are_similar(const struct midpar_Type *a,
                               const struct midpar_Type *b)
{
    if (midsema_n_indir(a) != midsema_n_indir(b))
        return false;
    else if (a->spec != b->spec)
        return false;

    if (a->spec == MIDPAR_TYPESPEC_ARRAY)
        return midsema_types_are_similar(&a->array->elem, &b->array->elem);
    else if (a->spec == MIDPAR_TYPESPEC_FPTR)
        return fptr_types_are_same(a->fptr, b->fptr);
    else if (a->spec == MIDPAR_TYPESPEC_FUNC)
        return func_types_are_same(&a->func, &b->func);
    else if (midsema_typespec_is_named(a->spec))
        return named_types_are_same(midsema_deref_identptr(&a->named),
                                    midsema_deref_identptr(&b->named));

    return true;
}

bool midsema_types_are_same(const struct midpar_Type *a,
                            const struct midpar_Type *b)
{
    if (a->spec != b->spec)
        return false;
    else if (a->lv_ref != b->lv_ref || a->rv_ref != b->rv_ref)
        return false;
    else if (!midsema_type_squals_are_same(&a->squals, &b->squals))
        return false;
    else if (!midsema_type_dquals_are_same(a->dquals.arr, a->dquals.len,
                                           b->dquals.arr, b->dquals.len))
        return false;
    else if (a->spec == MIDPAR_TYPESPEC_FPTR)
        return fptr_types_are_same(a->fptr, b->fptr);
    else if (a->spec == MIDPAR_TYPESPEC_ARRAY)
        return array_types_are_same(a->array, b->array);
    else if (a->spec == MIDPAR_TYPESPEC_FUNC)
        return func_types_are_same(&a->func, &b->func);
    else if (midsema_typespec_is_named(a->spec))
        return a->named.parent == b->named.parent &&
               a->named.idx == b->named.idx;
    else
        return true;
}

// float < double < long double
static bool float_is_smaller(enum midpar_TypeSpec lhs, enum midpar_TypeSpec rhs)
{
    if (lhs == MIDPAR_TYPESPEC_FLOAT)
        return rhs != MIDPAR_TYPESPEC_FLOAT;
    else if (lhs == MIDPAR_TYPESPEC_DOUBLE)
        return rhs == MIDPAR_TYPESPEC_LONGDOUBLE;
    else
        return false;
}

// assumes both dest and src are integrals
static bool int_can_hold_int(enum midpar_TypeSpec dest,
                             enum midpar_TypeSpec src)
{
    uint_least32_t dest_sz = midsema_typespec_size(dest);
    uint_least32_t src_sz = midsema_typespec_size(src);

    if (dest_sz != src_sz)
        return dest_sz > src_sz;

    bool dest_signed = midsema_typespec_is_signed_integral(dest);
    bool src_signed = midsema_typespec_is_signed_integral(src);
    return dest_signed == src_signed;
}

static bool
can_non_narrowing_implicit_conv_floats(enum midpar_TypeSpec dest,
                                       enum midpar_TypeSpec src,
                                       const struct midlit_Value *src_val)
{
    if (!float_is_smaller(dest, src))
        return true;

    // FIXME: check if src_val actually fits in dest
    if (src_val)
        return true;
    else
        return false;
}

static bool
can_non_narrowing_implicit_conv_ints(enum midpar_TypeSpec dest,
                                     enum midpar_TypeSpec src,
                                     const struct midlit_Value *src_val)
{
    if (int_can_hold_int(dest, src))
        return true;

    if (!src_val)
        return false;

    bool dest_signed = midsema_typespec_is_signed_integral(dest);
    bool src_signed = midsema_typespec_is_signed_integral(src);
    if (src_signed && !dest_signed && midint_is_negative(&src_val->raw_v.i))
        return false;

    int_least32_t dest_bits = midsema_typespec_size(dest) * 8;
    int_least32_t src_bits = src_signed
                                 ? midint_signed_sig_bits(&src_val->raw_v.i)
                                 : midint_unsigned_sig_bits(&src_val->raw_v.i);

    if (src_bits != dest_bits)
        return dest_bits > src_bits;
    else
        return dest_signed == src_signed;
}

static bool
can_non_narrowing_implicit_conv_int_to_float(enum midpar_TypeSpec dest,
                                             enum midpar_TypeSpec src,
                                             const struct midlit_Value *src_val)
{
    if (!src_val)
        return false;

    bool src_signed = midsema_typespec_is_signed_integral(src);
    int_least32_t src_bits;
    if (src_signed)
        // we subtract one cuz we dont need the extra sign bit
        src_bits = midint_signed_sig_bits(&src_val->raw_v.i) - 1;
    else
        src_bits = midint_unsigned_sig_bits(&src_val->raw_v.i);

    int_least32_t mant_bits =
        dest == MIDPAR_TYPESPEC_FLOAT    ? midtype_float_mant_bits
        : dest == MIDPAR_TYPESPEC_DOUBLE ? midtype_double_mant_bits
                                         : midtype_longdouble_mant_bits;

    if (src_bits <= mant_bits)
        return true;
    else if (src_bits == mant_bits + 1)
        // if src is exactly equal to 2^mant_bits then it'll still fit
        return midint_count_trailing_zeroes(&src_val->raw_v.i) == mant_bits;
    else
        return false;
}

// assumes dest and src are either an int or a float each
static enum midsema_TypeConvRank
non_narrowing_basic_conv_rank(const struct midpar_Type *dest,
                              const struct midpar_Type *src)
{
    if (dest->spec == src->spec)
        return MIDSEMA_TYPE_CONV_EXACT_MATCH;
    else if (midsema_type_is_integral(dest) != midsema_type_is_integral(src))
        return MIDSEMA_TYPE_CONV_CONVERSION;

    int dest_rank = midsema_typespec_conv_rank(dest->spec);
    int src_rank = midsema_typespec_conv_rank(src->spec);

    if (dest_rank > src_rank)
        return MIDSEMA_TYPE_CONV_PROMOTION;
    else
        return MIDSEMA_TYPE_CONV_CONVERSION;
}

bool midsema_is_conv_narrowing(const struct midpar_Type *dest,
                               const struct midpar_Expr *src,
                               const struct midsema_Scope *scope)
{
    bool src_flt = midsema_type_is_floating(&src->ret);
    bool dest_flt = midsema_type_is_floating(dest);
    bool src_int = midsema_type_is_integral(&src->ret);
    bool dest_int = midsema_type_is_integral(dest);

    bool eval_failed;
    struct midlit_Value src_val =
        midsema_eval_expr(src, scope, &eval_failed, false);
    const struct midlit_Value *src_val_ptr = eval_failed ? nullptr : &src_val;

    bool ret;
    if (src_flt && dest_int)
        ret = true;
    else if (src_flt && dest_flt)
        ret = !can_non_narrowing_implicit_conv_floats(dest->spec, src->ret.spec,
                                                      src_val_ptr);
    else if (src_int && dest_int)
        ret = !can_non_narrowing_implicit_conv_ints(dest->spec, src->ret.spec,
                                                    src_val_ptr);
    else if (src_int && dest_flt)
        ret = !can_non_narrowing_implicit_conv_int_to_float(
            dest->spec, src->ret.spec, src_val_ptr);
    else
        ret = false;

    midlit_value_deinit(&src_val);
    return ret;
}

static enum midsema_TypeConvRank get_non_narrowing_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    const struct midlit_Value *src_val, bool expects_prvalue,
    bool allow_user_defined_conv, struct midpar_FuncDecl **out_conv_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags,
    bool is_implicit)
{
    if (out_conv_func)
        *out_conv_func = nullptr;

    bool src_flt = midsema_type_is_floating(&src->ret);
    bool dest_flt = midsema_type_is_floating(dest);
    bool src_int = midsema_type_is_integral(&src->ret);
    bool dest_int = midsema_type_is_integral(dest);

    if (src_flt && dest_int) {
        return MIDSEMA_TYPE_CONV_FAILURE;
    } else if (src_flt && dest_flt) {
        return can_non_narrowing_implicit_conv_floats(dest->spec, src->ret.spec,
                                                      src_val)
                   ? non_narrowing_basic_conv_rank(dest, &src->ret)
                   : MIDSEMA_TYPE_CONV_FAILURE;
    } else if (src_int && dest_int) {
        return can_non_narrowing_implicit_conv_ints(dest->spec, src->ret.spec,
                                                    src_val)
                   ? non_narrowing_basic_conv_rank(dest, &src->ret)
                   : MIDSEMA_TYPE_CONV_FAILURE;
    } else if (src_int && dest_flt) {
        return can_non_narrowing_implicit_conv_int_to_float(
                   dest->spec, src->ret.spec, src_val)
                   ? non_narrowing_basic_conv_rank(dest, &src->ret)
                   : MIDSEMA_TYPE_CONV_FAILURE;
    }

    if (is_implicit)
        return midsema_get_implicit_conv_rank(dest, src, expects_prvalue,
                                              allow_user_defined_conv,
                                              out_conv_func, scope, diags);
    else
        return midsema_get_explicit_conv_rank(dest, src, expects_prvalue,
                                              allow_user_defined_conv,
                                              out_conv_func, scope, diags);
}

enum midsema_TypeConvRank midsema_get_non_narrowing_implicit_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    bool failed;
    struct midlit_Value src_val = midsema_eval_expr(src, scope, &failed, false);

    enum midsema_TypeConvRank rank = get_non_narrowing_conv_rank(
        dest, src, failed ? nullptr : &src_val, expects_prvalue,
        allow_user_defined_conv, out_conv_func, scope, diags, true);

    midlit_value_deinit(&src_val);
    return rank;
}

enum midsema_TypeConvRank midsema_get_non_narrowing_explicit_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    bool failed;
    struct midlit_Value src_val = midsema_eval_expr(src, scope, &failed, false);

    enum midsema_TypeConvRank rank = get_non_narrowing_conv_rank(
        dest, src, failed ? nullptr : &src_val, expects_prvalue,
        allow_user_defined_conv, out_conv_func, scope, diags, false);

    midlit_value_deinit(&src_val);
    return rank;
}

struct midpar_Type midsema_conv_arr_to_ptr(const struct midpar_Type *arr)
{
    struct midpar_Type ptr = midpar_copy_type(&arr->array->elem);
    midgen_dyninsert(&ptr.dquals, 0, (struct midpar_TypeDataQual){});
    return ptr;
}

static struct midpar_Type integral_prom(const struct midpar_Type *src)
{
    bool is_signed = midsema_typespec_is_signed_integral(src->spec);
    int_least32_t size = midsema_typespec_size(src->spec);

    if (src->spec == MIDPAR_TYPESPEC_CHAR16 ||
        src->spec == MIDPAR_TYPESPEC_CHAR32 ||
        src->spec == MIDPAR_TYPESPEC_WCHAR) {
        if (size < midtype_int_size || (is_signed && size == midtype_int_size))
            return midpar_create_simple_type(MIDPAR_TYPESPEC_INT, 0);
        else if (!is_signed && size <= midtype_int_size)
            return midpar_create_simple_type(MIDPAR_TYPESPEC_UINT, 0);
        else if (size < midtype_long_size ||
                 (is_signed && size == midtype_long_size))
            return midpar_create_simple_type(MIDPAR_TYPESPEC_LONG, 0);
        else if (!is_signed && size <= midtype_long_size)
            return midpar_create_simple_type(MIDPAR_TYPESPEC_ULONG, 0);
        else if (size < midtype_longlong_size ||
                 (is_signed && size == midtype_longlong_size))
            return midpar_create_simple_type(MIDPAR_TYPESPEC_LONGLONG, 0);
        else
            return midpar_create_simple_type(MIDPAR_TYPESPEC_ULONGLONG, 0);
    } else if (src->spec == MIDPAR_TYPESPEC_BOOL) {
        return midpar_create_simple_type(MIDPAR_TYPESPEC_INT, 0);
    } else if (midsema_typespec_conv_rank(src->spec) <
               midsema_typespec_conv_rank(MIDPAR_TYPESPEC_INT)) {
        if (size < midtype_int_size || (is_signed && size == midtype_int_size))
            return midpar_create_simple_type(MIDPAR_TYPESPEC_INT, 0);
        else
            return midpar_create_simple_type(MIDPAR_TYPESPEC_UINT, 0);
    } else if (src->spec == MIDPAR_TYPESPEC_ENUM) {
        MID_CRASH("performing integral conversion on enums isnt supported yet");
    } else {
        return midpar_copy_type(src);
    }
}

static struct midpar_Type floating_promotion(const struct midpar_Type *src)
{
    if (src->spec == MIDPAR_TYPESPEC_FLOAT)
        return midpar_create_simple_type(MIDPAR_TYPESPEC_DOUBLE, 0);
    else
        return midpar_copy_type(src);
}

// ignores qualifiers
static bool can_do_ptr_conversion(const struct midpar_Type *dest,
                                  const struct midpar_Type *src)
{
    if (src->spec == MIDPAR_TYPESPEC_NULLPTR) {
        return true;
    } else if (midsema_type_is_void_ptr(dest)) {
        return true;
    } else if (dest->spec == MIDPAR_TYPESPEC_STRUCT &&
               src->spec == MIDPAR_TYPESPEC_STRUCT &&
               midsema_n_indir(dest) == 1 && midsema_n_indir(src) == 1) {
        const struct midpar_Class *src_class =
            &midsema_deref_identptr(&src->named)->def->class_;
        const struct midpar_Class *dest_class =
            &midsema_deref_identptr(&dest->named)->def->class_;
        if (!src_class || !dest_class)
            return midsema_are_identptrs_eq(&src->named, &dest->named);
        return src_class == dest_class ||
               midsema_class_inherits_from_base(src_class, dest_class);
    } else if (midsema_typespec_is_named(dest->spec) ||
               midsema_typespec_is_named(src->spec)) {
        if (dest->spec != src->spec)
            return false;
        return midsema_are_identptrs_eq(&dest->named, &src->named);
    } else {
        return dest->spec == src->spec;
    }
}

static bool can_do_qual_conversion(const struct midpar_Type *dest,
                                   const struct midpar_Type *src)
{
    if (src->spec == MIDPAR_TYPESPEC_NULLPTR)
        return true;

    if (midsema_n_indir(dest) != midsema_n_indir(src))
        return false;

    // start at 1 cuz the top level cv qualifier doesnt matter
    for (mid_isize i = 1; i < midsema_n_indir(dest); ++i) {
        const struct midpar_TypeDataQual *dest_dq = &dest->dquals.arr[i];
        const struct midpar_TypeDataQual *src_dq = &dest->dquals.arr[i];

        if (src_dq->is_const && !dest_dq->is_const)
            return false;
        if (src_dq->is_volatile && !dest_dq->is_volatile)
            return false;
    }

    return true;
}

bool midsema_type_is_object(const struct midpar_Type *type)
{
    return !midsema_type_is_void(type) && !midsema_type_is_func(type) &&
           !midsema_type_is_ref(type);
}

bool midsema_type_is_object_ptr(const struct midpar_Type *type)
{
    if (midsema_n_indir(type) == 0)
        return false;
    else if (midsema_n_indir(type) > 1)
        return true;

    return type->spec != MIDPAR_TYPESPEC_VOID &&
           type->spec != MIDPAR_TYPESPEC_FUNC;
}

struct midpar_TypeDataQual
midsema_combine_dquals(const struct midpar_TypeDataQual *a,
                       const struct midpar_TypeDataQual *b)
{
    return (struct midpar_TypeDataQual){
        .is_const = a->is_const || b->is_const,
        .is_volatile = a->is_volatile || b->is_volatile,
    };
}

struct midpar_Type midsema_qual_combine_types(const struct midpar_Type *a,
                                              const struct midpar_Type *b)
{
    struct midpar_Type ret =
        midpar_create_simple_type(MIDPAR_TYPESPEC_INVALID, 0);

    struct midpar_Type *cur = &ret;

    mid_isize a_i = 1, b_i = 1;
    for (; a_i < a->dquals.len && b_i < b->dquals.len; ++a_i, ++b_i) {
        struct midpar_TypeDataQual comb =
            midsema_combine_dquals(&a->dquals.arr[a_i], &b->dquals.arr[b_i]);
        midgen_dynpush(&cur->dquals, comb);

        bool a_is_unknown_len_arr =
            a->spec == MIDPAR_TYPESPEC_ARRAY && a->array->len < 0;
        bool b_is_unknown_len_arr =
            b->spec == MIDPAR_TYPESPEC_ARRAY && b->array->len < 0;

        bool a_reached_arr = false;
        if (a_i == a->dquals.len - 1 && a_is_unknown_len_arr) {
            a = &a->array->elem;
            a_i = 0;
            a_reached_arr = true;
        }

        bool b_reached_arr = false;
        if (b_i == b->dquals.len - 1 && b_is_unknown_len_arr) {
            b = &b->array->elem;
            b_i = 0;
            b_reached_arr = true;
        }

        if (a_reached_arr || b_reached_arr) {
            cur->spec = MIDPAR_TYPESPEC_ARRAY;
            cur->array = mid_calloc(1, sizeof(*cur->array));
            cur->array->len = -1;
            cur = &cur->array->elem;
        }
    }

    bool a_reached_end = a_i == a->dquals.len;
    bool b_reached_end = b_i == b->dquals.len;
    assert(a_reached_end && b_reached_end &&
           "a and b dont have the same number of dquals");

    midpar_copy_type_base(cur, a);
    return ret;
}

bool midsema_composite_ptr(struct midpar_Type *out_dest,
                           const struct midpar_Expr *a,
                           const struct midpar_Expr *b)
{
    if (out_dest)
        *out_dest = (struct midpar_Type){};

    struct midpar_Type deref_a = {}, deref_b = {};

    bool a_nullptr = midsema_is_null_pointer_constant(a);
    bool b_nullptr = midsema_is_null_pointer_constant(b);

    if (a_nullptr && b_nullptr) {
        if (out_dest)
            *out_dest = midpar_create_simple_type(MIDPAR_TYPESPEC_NULLPTR, 0);
        goto success;
    } else if (a_nullptr) {
        if (out_dest)
            *out_dest = midpar_copy_type(&b->ret);
        goto success;
    } else if (b_nullptr) {
        if (out_dest)
            *out_dest = midpar_copy_type(&a->ret);
        goto success;
    }

    bool a_void_ptr = midsema_type_is_void_ptr(&a->ret);
    bool b_void_ptr = midsema_type_is_void_ptr(&b->ret);
    bool a_obj_ptr = midsema_type_is_object_ptr(&a->ret);
    bool b_obj_ptr = midsema_type_is_object_ptr(&b->ret);

    if ((a_void_ptr && (b_void_ptr || b_obj_ptr)) ||
        (b_void_ptr && (a_void_ptr || a_obj_ptr))) {
        if (out_dest) {
            *out_dest = midpar_create_simple_type(MIDPAR_TYPESPEC_VOID, 1);
            out_dest->dquals.arr[1] = midsema_combine_dquals(
                &a->ret.dquals.arr[1], &b->ret.dquals.arr[1]);
        }
        goto success;
    }

    deref_a = midsema_deref_type(&a->ret, nullptr);
    deref_b = midsema_deref_type(&b->ret, nullptr);

    if (midsema_type_is_ref_related(&deref_a, &deref_b)) {
        if (out_dest)
            *out_dest = midsema_qual_combine_types(&a->ret, &b->ret);
        goto success;
    } else if (midsema_type_is_ref_related(&deref_b, &deref_a)) {
        if (out_dest)
            *out_dest = midsema_qual_combine_types(&b->ret, &a->ret);
        goto success;
    }

    if (midsema_types_are_similar(&a->ret, &b->ret)) {
        if (out_dest)
            *out_dest = midsema_qual_combine_types(&a->ret, &b->ret);
        goto success;
    }

    midpar_type_deinit(&deref_b);
    midpar_type_deinit(&deref_a);
    return false;

success:
    midpar_type_deinit(&deref_b);
    midpar_type_deinit(&deref_a);
    return true;
}

static struct midpar_Type get_func_fptr(const struct midpar_FuncDecl *func)
{
    struct midpar_Type type =
        midpar_create_simple_type(MIDPAR_TYPESPEC_FPTR, 0);

    type.fptr = mid_calloc(1, sizeof(*type.fptr));
    type.fptr->variadic = func->variadic;
    type.fptr->ret = midpar_copy_type(&func->ret);

    for (mid_isize i = 0; i < func->params.len; ++i) {
        const struct midpar_VarDeclInst *param =
            func->params.arr[i]->insts.arr[0];
        midgen_dynpush(&type.fptr->params, midpar_copy_type(&param->type));
    }

    return type;
}

static bool func_and_fptr_matches(const struct midpar_FuncDecl *func,
                                  struct midpar_TypeFPtr *fptr)
{
    if (func->variadic != fptr->variadic)
        return false;
    if (func->params.len != fptr->params.len)
        return false;

    if (!midsema_types_are_same(&func->ret, &fptr->ret))
        return false;

    for (mid_isize i = 0; i < func->params.len; ++i) {
        const struct midpar_VarDeclInst *param =
            func->params.arr[i]->insts.arr[0];
        if (!midsema_types_are_same(&param->type, &fptr->params.arr[i]))
            return false;
    }

    return true;
}

// out_dest                 - required
static bool conv_func_to_fptr(const struct midpar_TypeFunc *type,
                              const struct midpar_Type *target,
                              struct midpar_Type *out_dest)
{
    struct midsema_IdentPtrVec overloads =
        midsema_find_overloads(type->scope, type->name);

    bool target_is_fptr = target && midsema_type_is_fptr(target);

    bool success = false;
    if (!target_is_fptr && overloads.len == 1) {
        const struct midsema_Ident *ident =
            midsema_deref_identptr(&overloads.arr[0]);
        *out_dest = get_func_fptr(&ident->decl->func_decl);
        success = true;
    } else if (target_is_fptr) {
        for (mid_isize i = 0; i < overloads.len; ++i) {
            const struct midsema_Ident *ident =
                midsema_deref_identptr(&overloads.arr[i]);

            if (func_and_fptr_matches(&ident->decl->func_decl, target->fptr)) {
                success = true;
                *out_dest = get_func_fptr(&ident->decl->func_decl);
                break;
            }
        }
    }

    midgen_dyndeinit(&overloads);
    return success;
}

// returns:
// MIDSEMA_TYPE_CONV_EXACT_MATCH    - if the type was unchanged (excluding cv
//                                    qualifiers).
// MIDSEMA_TYPE_CONV_ALMOST_EXACT_MATCH - if the type was modified (like array
//                                        decay).
// MIDSEMA_TYPE_CONV_FAILURE        - if the conversion failed.
// target                   - only used for func to fptr conversion, if NULL,
//                            the func to fptr conversion will fail if the
//                            func is overloaded.
// out_conv_type            - required, the converted to type.
static enum midsema_TypeConvRank
lvalue_transform(const struct midpar_Type *type,
                 const struct midpar_Type *target,
                 struct midpar_Type *out_conv_type)
{
    *out_conv_type = (struct midpar_Type){};

    if (midsema_type_is_func(type)) {
        if (conv_func_to_fptr(&type->func, target, out_conv_type))
            return MIDSEMA_TYPE_CONV_ALMOST_EXACT_MATCH;
        return MIDSEMA_TYPE_CONV_FAILURE;
    } else if (midsema_type_is_array(type)) {
        *out_conv_type = midsema_conv_arr_to_ptr(type);
        return MIDSEMA_TYPE_CONV_ALMOST_EXACT_MATCH;
    } else {
        if (midsema_type_is_incomplete(type))
            return MIDSEMA_TYPE_CONV_FAILURE;
        else if (midsema_type_is_class(type))
            *out_conv_type = midpar_copy_type(type);
        else
            *out_conv_type = midsema_cv_unqualify_type(type);
        return MIDSEMA_TYPE_CONV_EXACT_MATCH;
    }
}

bool midsema_lvalue_transform(struct midpar_Type *out_dest,
                              const struct midpar_Type *src,
                              const struct midpar_Type *target)
{
    return lvalue_transform(src, target, out_dest) != MIDSEMA_TYPE_CONV_FAILURE;
}

static bool can_conv_to_bool(const struct midpar_Type *src,
                             enum midpar_ExprValueType src_val_cat,
                             bool implicit)
{
    if (midsema_type_is_integral(src) || midsema_type_is_floating(src) ||
        midsema_type_is_unscoped_enum(src) || midsema_n_indir(src) > 0) {
        return true;
    } else if (!implicit && src_val_cat == MIDPAR_EXPRVALUE_PRVALUE &&
               midsema_type_is_nullptr_t(src)) {
        return true;
    }

    return false;
}

static enum midsema_TypeConvRank get_std_type_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Type *src,
    enum midpar_ExprValueType src_val_cat, bool expects_prvalue, bool implicit)
{
    enum midsema_TypeConvRank rank = MIDSEMA_TYPE_CONV_FAILURE;
    struct midpar_Type cur = {};

    if (expects_prvalue && midsema_is_glvalue(src_val_cat)) {
        enum midsema_TypeConvRank cat_conv_rank =
            lvalue_transform(src, dest, &cur);
        if (cat_conv_rank == MIDSEMA_TYPE_CONV_FAILURE) {
            goto end;
        } else if (midsema_types_have_same_base(dest, &cur, true)) {
            rank = cat_conv_rank;
            goto end;
        }
    } else {
        if (midsema_types_have_same_base(dest, src, true)) {
            rank = MIDSEMA_TYPE_CONV_EXACT_MATCH;
            goto end;
        }

        cur = midpar_copy_type(src);
    }

    bool did_prom = true;
    if (midsema_type_is_integral(&cur))
        cur = integral_prom(&cur);
    else if (midsema_type_is_floating(&cur))
        cur = floating_promotion(&cur);
    else
        did_prom = false;

    if (did_prom && midsema_types_have_same_base(dest, &cur, true)) {
        rank = MIDSEMA_TYPE_CONV_PROMOTION;
        goto end;
    }

    enum midpar_ExprValueType cur_val_cat =
        expects_prvalue || src_val_cat == MIDPAR_EXPRVALUE_PRVALUE;

    if (midsema_type_is_bool(dest)) {
        if (can_conv_to_bool(&cur, cur_val_cat, implicit))
            rank = MIDSEMA_TYPE_CONV_CONVERSION;
    } else if (midsema_n_indir(&cur) > 0 ||
               cur.spec == MIDPAR_TYPESPEC_NULLPTR) {
        if (can_do_ptr_conversion(dest, &cur) &&
            can_do_qual_conversion(dest, &cur))
            rank = MIDSEMA_TYPE_CONV_CONVERSION;
    } else if (midsema_type_is_arithmetic(&cur) &&
               midsema_type_is_arithmetic(dest)) {
        rank = MIDSEMA_TYPE_CONV_CONVERSION;
    }

end:
    midpar_type_deinit(&cur);
    return rank;
}

enum midsema_TypeConvRank midsema_get_implicit_std_type_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Type *src,
    enum midpar_ExprValueType src_val_cat, bool expects_prvalue)
{
    return get_std_type_conv_rank(dest, src, src_val_cat, expects_prvalue,
                                  true);
}

enum midsema_TypeConvRank midsema_get_explicit_std_type_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Type *src,
    enum midpar_ExprValueType src_val_cat, bool expects_prvalue)
{
    return get_std_type_conv_rank(dest, src, src_val_cat, expects_prvalue,
                                  false);
}

bool midsema_type_is_func(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_FUNC;
}

bool midsema_type_is_fptr(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_FPTR;
}

struct midpar_Type midsema_cv_unqualify_type(const struct midpar_Type *self)
{
    struct midpar_Type ret = midpar_copy_type(self);
    ret.dquals.arr[0] = (struct midpar_TypeDataQual){};
    return ret;
}

struct midpar_Type midsema_cvref_unqualify_type(const struct midpar_Type *self)
{
    struct midpar_Type ret = midsema_cv_unqualify_type(self);
    ret.lv_ref = false;
    ret.rv_ref = false;
    return ret;
}

// implicit_conv            - is this an implicit or an explicit conversion?
// diags                    - optional.
static enum midsema_TypeConvRank get_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags, bool implicit_conv)
{
    if (out_conv_func)
        *out_conv_func = nullptr;

    enum midsema_TypeConvRank rank = get_std_type_conv_rank(
        dest, src_type, src_val_cat, expects_prvalue, implicit_conv);
    if (rank != MIDSEMA_TYPE_CONV_FAILURE)
        return rank;
    if (!allow_user_defined_conv)
        return MIDSEMA_TYPE_CONV_FAILURE;

    if (midsema_type_is_class(dest)) {
        const struct midpar_Class *class_ =
            &midsema_deref_identptr(&dest->named)->def->class_;
        if (!class_)
            return MIDSEMA_TYPE_CONV_FAILURE;

        bool can_convert = implicit_conv
                               ? midsema_class_can_implicit_convert_from_ex(
                                     class_, src_type, src_val_cat, src_tok,
                                     out_conv_func, scope, diags)
                               : midsema_class_can_explicit_convert_from_ex(
                                     class_, src_type, src_val_cat, src_tok,
                                     out_conv_func, scope, diags);
        if (can_convert)
            return MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION;
    }

    return MIDSEMA_TYPE_CONV_FAILURE;
}

enum midsema_TypeConvRank midsema_get_implicit_conv_rank_ex(
    const struct midpar_Type *dest, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    return get_conv_rank(dest, src_type, src_val_cat, src_tok, expects_prvalue,
                         allow_user_defined_conv, out_conv_func, scope, diags,
                         true);
}

enum midsema_TypeConvRank midsema_get_implicit_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    // dont get the expr's token unless we need to. prevents bugs whenver
    // passing a dummy expression into this function
    const struct midlex_Token *tok = diags ? MIDPAR_GET_START(src) : nullptr;

    return midsema_get_implicit_conv_rank_ex(
        dest, &src->ret, src->valtype, tok, expects_prvalue,
        allow_user_defined_conv, out_conv_func, scope, diags);
}

enum midsema_TypeConvRank midsema_get_explicit_conv_rank_ex(
    const struct midpar_Type *dest, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    return get_conv_rank(dest, src_type, src_val_cat, src_tok, expects_prvalue,
                         allow_user_defined_conv, out_conv_func, scope, diags,
                         false);
}

enum midsema_TypeConvRank midsema_get_explicit_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    // dont get the expr's token unless we need to. prevents bugs whenver
    // passing a dummy expression into this function
    const struct midlex_Token *tok = diags ? MIDPAR_GET_START(src) : nullptr;

    return midsema_get_explicit_conv_rank_ex(
        dest, &src->ret, src->valtype, tok, expects_prvalue,
        allow_user_defined_conv, out_conv_func, scope, diags);
}

// dest_top_const               - the destination's top level constness
static bool can_ref_bind_val_cat(bool is_lv_ref, bool dest_top_const,
                                 enum midpar_ExprValueType src_val_cat)
{
    if (!is_lv_ref)
        return src_val_cat != MIDPAR_EXPRVALUE_LVALUE;

    if (src_val_cat == MIDPAR_EXPRVALUE_LVALUE)
        return true;
    // const lvalue references can bind to rvalues
    return dest_top_const;
}

static enum midsema_TypeConvRank
ref_bind_dqual_rank(const struct midpar_TypeDataQual *dest,
                    const struct midpar_TypeDataQual *src)
{
    if (memcmp(dest, src, sizeof(*dest)) == 0)
        return MIDSEMA_TYPE_CONV_EXACT_MATCH;

    if (src->is_const && !dest->is_const)
        return MIDSEMA_TYPE_CONV_FAILURE;
    else if (src->is_volatile && !dest->is_volatile)
        return MIDSEMA_TYPE_CONV_FAILURE;

    return MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH;
}

static enum midsema_TypeConvRank
same_base_ref_bind_rank(const struct midpar_TypeDataQual *dest_top,
                        const struct midpar_TypeDataQual *src_top,
                        enum midpar_ExprValueType src_val_cat, bool is_lv_ref)
{
    if (src_top->is_const && !dest_top->is_const)
        return MIDSEMA_TYPE_CONV_FAILURE;
    if (src_top->is_volatile && !dest_top->is_volatile)
        return MIDSEMA_TYPE_CONV_FAILURE;
    if (!can_ref_bind_val_cat(is_lv_ref, dest_top->is_const, src_val_cat))
        return MIDSEMA_TYPE_CONV_FAILURE;
    return ref_bind_dqual_rank(dest_top, src_top);
}

static enum midsema_TypeConvRank ref_bind_rank_no_expr(
    const struct midpar_Type *dest, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags, GetConvRankEx rank_func)
{
    if (out_conv_func)
        *out_conv_func = nullptr;

    const struct midpar_TypeDataQual *dest_top = &dest->dquals.arr[0];
    const struct midpar_TypeDataQual *src_top = &src_type->dquals.arr[0];

    if (midsema_types_have_same_base(dest, src_type, true)) {
        return same_base_ref_bind_rank(dest_top, src_top, src_val_cat,
                                       is_lv_ref);
    } else if (!is_lv_ref || dest_top->is_const) {
        enum midsema_TypeConvRank rank =
            rank_func(dest, src_type, src_val_cat, src_tok, true,
                      allow_user_defined_conv, out_conv_func, scope, diags);
        assert(rank != MIDSEMA_TYPE_CONV_EXACT_MATCH);
        return rank;
    } else {
        return MIDSEMA_TYPE_CONV_FAILURE;
    }
}

// diags                    - optional.
static enum midsema_TypeConvRank ref_bind_rank_expr(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags, GetConvRank rank_func)
{
    if (out_conv_func)
        *out_conv_func = nullptr;

    const struct midpar_TypeDataQual *dest_top = &dest->dquals.arr[0];
    const struct midpar_TypeDataQual *src_top = &src->ret.dquals.arr[0];

    if (midsema_types_have_same_base(dest, &src->ret, true)) {
        return same_base_ref_bind_rank(dest_top, src_top, src->valtype,
                                       is_lv_ref);
    } else if (!is_lv_ref || dest_top->is_const) {
        enum midsema_TypeConvRank rank =
            rank_func(dest, src, true, allow_user_defined_conv, out_conv_func,
                      scope, diags);
        assert(rank != MIDSEMA_TYPE_CONV_EXACT_MATCH);
        return rank;
    } else {
        return MIDSEMA_TYPE_CONV_FAILURE;
    }
}

enum midsema_TypeConvRank midsema_get_implicit_ref_bind_rank_ex(
    const struct midpar_Type *dest, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    return ref_bind_rank_no_expr(dest, src_type, src_val_cat, src_tok,
                                 is_lv_ref, allow_user_defined_conv,
                                 out_conv_func, scope, diags,
                                 midsema_get_implicit_conv_rank_ex);
}

enum midsema_TypeConvRank midsema_get_implicit_ref_bind_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    // dont get the expr's token unless we need to. prevents bugs whenver
    // passing a dummy expression into this function
    const struct midlex_Token *tok = diags ? MIDPAR_GET_START(src) : nullptr;

    return midsema_get_implicit_ref_bind_rank_ex(
        dest, &src->ret, src->valtype, tok, is_lv_ref, allow_user_defined_conv,
        out_conv_func, scope, diags);
}

enum midsema_TypeConvRank midsema_get_explicit_ref_bind_rank_ex(
    const struct midpar_Type *dest, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    return ref_bind_rank_no_expr(dest, src_type, src_val_cat, src_tok,
                                 is_lv_ref, allow_user_defined_conv,
                                 out_conv_func, scope, diags,
                                 midsema_get_explicit_conv_rank_ex);
}

enum midsema_TypeConvRank midsema_get_explicit_ref_bind_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    // dont get the expr's token unless we need to. prevents bugs whenver
    // passing a dummy expression into this function
    const struct midlex_Token *tok = diags ? MIDPAR_GET_START(src) : nullptr;

    return midsema_get_implicit_ref_bind_rank_ex(
        dest, &src->ret, src->valtype, tok, is_lv_ref, allow_user_defined_conv,
        out_conv_func, scope, diags);
}

enum midsema_TypeConvRank midsema_get_non_narrowing_implicit_ref_bind_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    return ref_bind_rank_expr(dest, src, is_lv_ref, allow_user_defined_conv,
                              out_conv_func, scope, diags,
                              midsema_get_non_narrowing_implicit_conv_rank);
}

enum midsema_TypeConvRank midsema_get_non_narrowing_explicit_ref_bind_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    bool is_lv_ref, bool allow_user_defined_conv,
    struct midpar_FuncDecl **out_conv_func, const struct midsema_Scope *scope,
    struct mid_DiagVec *diags)
{
    return ref_bind_rank_expr(dest, src, is_lv_ref, allow_user_defined_conv,
                              out_conv_func, scope, diags,
                              midsema_get_non_narrowing_explicit_conv_rank);
}

static struct midpar_Type *first_param_type(const struct midpar_FuncDecl *func)
{
    assert(func->params.len >= 1);
    return &func->params.arr[0]->insts.arr[0]->type;
}

// doesn't apply user defined conversions.
// returns whether or not it succeeded.
static bool convert_to_first_param(const struct midpar_FuncDecl *func,
                                   struct midpar_Expr *src,
                                   const struct midsema_Scope *scope,
                                   struct midpar_Allocators *allocs,
                                   bool implicit)
{
    const struct midpar_Type *param_type = first_param_type(func);

    enum midsema_TypeConvRank rank;
    if (midsema_type_is_ref(param_type)) {
        auto get_rank = implicit ? midsema_get_implicit_ref_bind_rank
                                 : midsema_get_explicit_ref_bind_rank;
        rank = get_rank(param_type, src, param_type->lv_ref, false, nullptr,
                        scope, nullptr);
    } else {
        auto get_rank = implicit ? midsema_get_implicit_std_type_conv_rank
                                 : midsema_get_explicit_std_type_conv_rank;
        rank = get_rank(param_type, &src->ret, src->valtype, true);
    }

    if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
        return false;
    } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
        midsema_add_implicit_cast(param_type, src, nullptr, rank, scope,
                                  allocs);
    }

    return true;
}

// inserts an implicit conversion from the return type of func to dest.
// the implicit conversion gets inserted in src.
// doesnt apply user defined conversions.
// returns whether or not it succeeded.
static bool convert_func_ret(const struct midpar_FuncDecl *func,
                             const struct midpar_Type *dest,
                             struct midpar_Expr *src, bool expects_prvalue,
                             const struct midsema_Scope *scope,
                             struct midpar_Allocators *allocs, bool implicit)
{
    enum midpar_ExprValueType val_cat = midsema_func_ret_val_cat(func);
    auto get_rank = implicit ? midsema_get_implicit_conv_rank_ex
                             : midsema_get_explicit_conv_rank_ex;
    enum midsema_TypeConvRank rank =
        get_rank(dest, &func->ret, val_cat, MIDPAR_GET_START(src),
                 expects_prvalue, false, nullptr, scope, nullptr);

    if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
        return false;
    } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
        midsema_add_implicit_cast(dest, src, nullptr, rank, scope, allocs);
    }

    return true;
}

// inserts an implicit ref bind conversion from the return type of func to dest.
// the implicit conversion gets inserted in src.
// doesnt apply user defined conversions.
// returns whether or not it succeeded.
static bool ref_bind_func_ret(const struct midpar_FuncDecl *func,
                              const struct midpar_Type *dest,
                              struct midpar_Expr *src, bool is_lv_ref,
                              const struct midsema_Scope *scope,
                              struct midpar_Allocators *allocs, bool implicit)
{
    enum midpar_ExprValueType val_cat = midsema_func_ret_val_cat(func);
    auto get_rank = implicit ? midsema_get_implicit_ref_bind_rank_ex
                             : midsema_get_explicit_ref_bind_rank_ex;
    enum midsema_TypeConvRank rank =
        get_rank(dest, &func->ret, val_cat, MIDPAR_GET_START(src), is_lv_ref,
                 false, nullptr, scope, nullptr);

    if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
        return false;
    } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
        midsema_add_implicit_cast(dest, src, nullptr, rank, scope, allocs);
    }

    return true;
}

// diags                - optional.
static bool apply_conv_sequence(const struct midpar_Type *dest,
                                struct midpar_Expr *src, bool expects_prvalue,
                                bool allow_user_defined_conv,
                                const struct midsema_Scope *scope,
                                struct midpar_Allocators *allocs,
                                struct mid_DiagVec *diags, bool implicit,
                                bool non_narrowing)
{
    struct midpar_FuncDecl *conv;
    auto get_rank =
        implicit ? (non_narrowing ? midsema_get_non_narrowing_implicit_conv_rank
                                  : midsema_get_implicit_conv_rank)
                 : (non_narrowing ? midsema_get_non_narrowing_explicit_conv_rank
                                  : midsema_get_explicit_conv_rank);
    enum midsema_TypeConvRank rank =
        get_rank(dest, src, expects_prvalue, allow_user_defined_conv, &conv,
                 scope, diags);

    if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
        return false;
    } else if (rank == MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION) {
        if (midsema_func_is_ctor(conv)) {
            assert(convert_to_first_param(conv, src, scope, allocs, implicit));
            midsema_add_implicit_cast(dest, src, conv,
                                      MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION,
                                      scope, allocs);
        } else {
            midsema_add_implicit_cast(&conv->ret, src, conv,
                                      MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION,
                                      scope, allocs);
            assert(convert_func_ret(conv, dest, src, expects_prvalue, scope,
                                    allocs, implicit));
        }
    } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
        midsema_add_implicit_cast(dest, src, nullptr, rank, scope, allocs);
    }

    return true;
}

static bool apply_ref_bind(const struct midpar_Type *dest,
                           struct midpar_Expr *src, bool is_lv_ref,
                           bool allow_user_defined_conv,
                           const struct midsema_Scope *scope,
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags, bool implicit,
                           bool non_narrowing)
{
    struct midpar_FuncDecl *conv;
    auto get_rank =
        implicit
            ? (non_narrowing ? midsema_get_non_narrowing_implicit_ref_bind_rank
                             : midsema_get_implicit_ref_bind_rank)
            : (non_narrowing ? midsema_get_non_narrowing_explicit_ref_bind_rank
                             : midsema_get_explicit_ref_bind_rank);
    enum midsema_TypeConvRank rank = get_rank(
        dest, src, is_lv_ref, allow_user_defined_conv, &conv, scope, diags);

    if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
        return false;
    } else if (rank == MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION) {
        if (midsema_func_is_ctor(conv)) {
            assert(convert_to_first_param(conv, src, scope, allocs, implicit));
            midsema_add_implicit_cast(dest, src, conv,
                                      MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION,
                                      scope, allocs);
        } else {
            midsema_add_implicit_cast(&conv->ret, src, conv,
                                      MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION,
                                      scope, allocs);
            assert(ref_bind_func_ret(conv, dest, src, !is_lv_ref, scope, allocs,
                                     implicit));
        }
    } else if (rank != MIDSEMA_TYPE_CONV_EXACT_MATCH) {
        midsema_add_implicit_cast(dest, src, nullptr, rank, scope, allocs);
    }

    return true;
}

bool midsema_apply_implicit_conv_sequence(const struct midpar_Type *dest,
                                          struct midpar_Expr *src,
                                          bool expects_prvalue,
                                          bool allow_user_defined_conv,
                                          const struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags)
{
    return apply_conv_sequence(dest, src, expects_prvalue,
                               allow_user_defined_conv, scope, allocs, diags,
                               true, false);
}

bool midsema_apply_explicit_conv_sequence(const struct midpar_Type *dest,
                                          struct midpar_Expr *src,
                                          bool expects_prvalue,
                                          bool allow_user_defined_conv,
                                          const struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags)
{
    return apply_conv_sequence(dest, src, expects_prvalue,
                               allow_user_defined_conv, scope, allocs, diags,
                               false, false);
}

bool midsema_apply_non_narrowing_implicit_conv_sequence(
    const struct midpar_Type *dest, struct midpar_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    const struct midsema_Scope *scope, struct midpar_Allocators *allocs,
    struct mid_DiagVec *diags)
{
    return apply_conv_sequence(dest, src, expects_prvalue,
                               allow_user_defined_conv, scope, allocs, diags,
                               true, true);
}

bool midsema_apply_non_narrowing_explicit_conv_sequence(
    const struct midpar_Type *dest, struct midpar_Expr *src,
    bool expects_prvalue, bool allow_user_defined_conv,
    const struct midsema_Scope *scope, struct midpar_Allocators *allocs,
    struct mid_DiagVec *diags)
{
    return apply_conv_sequence(dest, src, expects_prvalue,
                               allow_user_defined_conv, scope, allocs, diags,
                               false, true);
}

bool midsema_apply_implicit_ref_bind(const struct midpar_Type *dest,
                                     struct midpar_Expr *src, bool is_lv_ref,
                                     bool allow_user_defined_conv,
                                     const struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    return apply_ref_bind(dest, src, is_lv_ref, allow_user_defined_conv, scope,
                          allocs, diags, true, false);
}

bool midsema_apply_explicit_ref_bind(const struct midpar_Type *dest,
                                     struct midpar_Expr *src, bool is_lv_ref,
                                     bool allow_user_defined_conv,
                                     const struct midsema_Scope *scope,
                                     struct midpar_Allocators *allocs,
                                     struct mid_DiagVec *diags)
{
    return apply_ref_bind(dest, src, is_lv_ref, allow_user_defined_conv, scope,
                          allocs, diags, false, false);
}

bool midsema_apply_non_narrowing_implicit_ref_bind(
    const struct midpar_Type *dest, struct midpar_Expr *src, bool is_lv_ref,
    bool allow_user_defined_conv, const struct midsema_Scope *scope,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    return apply_ref_bind(dest, src, is_lv_ref, allow_user_defined_conv, scope,
                          allocs, diags, true, true);
}

bool midsema_apply_non_narrowing_explicit_ref_bind(
    const struct midpar_Type *dest, struct midpar_Expr *src, bool is_lv_ref,
    bool allow_user_defined_conv, const struct midsema_Scope *scope,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    return apply_ref_bind(dest, src, is_lv_ref, allow_user_defined_conv, scope,
                          allocs, diags, false, true);
}

bool midsema_type_is_or_derives_from_base(const struct midpar_Type *type,
                                          const struct midpar_Type *base)
{
    if (!midsema_type_is_class(type) || !midsema_type_is_class(base))
        return false;

    if (midsema_are_identptrs_eq(&type->named, &base->named))
        return true;

    const struct midpar_Class *type_class =
        &midsema_deref_identptr(&type->named)->def->class_;
    const struct midpar_Class *base_class =
        &midsema_deref_identptr(&base->named)->def->class_;
    if (!type_class || !base_class)
        return false;

    return midsema_class_inherits_from_base(type_class, base_class);
}

bool midsema_type_is_bool(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 && type->spec == MIDPAR_TYPESPEC_BOOL;
}

bool midsema_type_is_character(const struct midpar_Type *type)
{
    return midsema_n_indir(type) == 0 &&
           (type->spec == MIDPAR_TYPESPEC_CHAR ||
            type->spec == MIDPAR_TYPESPEC_WCHAR ||
            type->spec == MIDPAR_TYPESPEC_CHAR16 ||
            type->spec == MIDPAR_TYPESPEC_CHAR32);
}

bool midsema_type_is_const(const struct midpar_Type *type)
{
    return type->dquals.arr[0].is_const;
}

bool midsema_type_is_volatile(const struct midpar_Type *type)
{
    return type->dquals.arr[0].is_volatile;
}
