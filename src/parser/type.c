#include "parser/type.h"
#include "apint.h"
#include "ast/allocator.h"
#include "ast/type.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "literal.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/expr.h"
#include "parser/find_twin.h"
#include "parser/scope.h"
#include "parser/template.h"
#include "sema/expr_eval.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/template.h"
#include "sema/type.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool tok_is_type_spec(const struct midsema_Scope *scope,
                             const struct midlex_Token *tok)
{
    return midlex_is_typespec(tok->type) ||
           (tok->type == MIDLEX_TOKENTYPE_IDENTIFIER &&
            midsema_is_type_name(scope, tok->ident));
}

static bool tok_is_namespace_name(const struct midsema_Scope *scope,
                                  const struct midlex_Token *tok)
{
    return tok->type == MIDLEX_TOKENTYPE_IDENTIFIER &&
           midsema_is_namespace_name(scope, tok->ident);
}

static bool is_ptr_tok(enum midlex_TokenType type)
{
    return type == MIDLEX_TOKENTYPE_MUL;
}

static bool is_lv_ref_tok(enum midlex_TokenType type)
{
    return type == MIDLEX_TOKENTYPE_BITWISE_AND;
}

static bool is_rv_ref_tok(enum midlex_TokenType type)
{
    return type == MIDLEX_TOKENTYPE_LOGICAL_AND;
}

static struct mid_Diag duplicate_qual_warn(const char *qual,
                                           const struct midlex_Token *tok)
{
    return middiag_create_warn(MIDDIAG_WARN_DUPLICATE_DECL_SPECIFIER, tok,
                               "duplicate '%s' declaration specifier", qual);
}

static struct mid_Diag spec_unsignable_err(const char *type_name,
                                           const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "type '%s' can not be made signed or unsigned",
                                 type_name);
}

static struct mid_Diag bad_qual_err(const char *type_name,
                                    const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok, "bad qualifier '%s'",
                                 type_name);
}

static enum midast_TypeSpec make_spec_signed(enum midast_TypeSpec spec,
                                             const struct midlex_Token *tok,
                                             struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDAST_TYPESPEC_CHAR:
    case MIDAST_TYPESPEC_SCHAR:
    case MIDAST_TYPESPEC_UCHAR:
        return MIDAST_TYPESPEC_SCHAR;

    case MIDAST_TYPESPEC_SHORT:
    case MIDAST_TYPESPEC_USHORT:
        return MIDAST_TYPESPEC_SHORT;

    case MIDAST_TYPESPEC_INT:
    case MIDAST_TYPESPEC_UINT:
        return MIDAST_TYPESPEC_INT;

    case MIDAST_TYPESPEC_LONG:
    case MIDAST_TYPESPEC_ULONG:
        return MIDAST_TYPESPEC_LONG;

    case MIDAST_TYPESPEC_LONGLONG:
    case MIDAST_TYPESPEC_ULONGLONG:
        return MIDAST_TYPESPEC_LONGLONG;

    default:
        midgen_dynpush(diags,
                       spec_unsignable_err(midsema_typespec_to_str(spec), tok));
        return spec;
    }
}

static enum midast_TypeSpec make_spec_unsigned(enum midast_TypeSpec spec,
                                               const struct midlex_Token *tok,
                                               struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDAST_TYPESPEC_CHAR:
    case MIDAST_TYPESPEC_SCHAR:
    case MIDAST_TYPESPEC_UCHAR:
        return MIDAST_TYPESPEC_UCHAR;

    case MIDAST_TYPESPEC_SHORT:
    case MIDAST_TYPESPEC_USHORT:
        return MIDAST_TYPESPEC_USHORT;

    case MIDAST_TYPESPEC_INT:
    case MIDAST_TYPESPEC_UINT:
        return MIDAST_TYPESPEC_UINT;

    case MIDAST_TYPESPEC_LONG:
    case MIDAST_TYPESPEC_ULONG:
        return MIDAST_TYPESPEC_ULONG;

    case MIDAST_TYPESPEC_LONGLONG:
    case MIDAST_TYPESPEC_ULONGLONG:
        return MIDAST_TYPESPEC_ULONGLONG;

    default:
        midgen_dynpush(diags,
                       spec_unsignable_err(midsema_typespec_to_str(spec), tok));
        return spec;
    }
}

static enum midast_TypeSpec make_spec_short(enum midast_TypeSpec spec,
                                            const struct midlex_Token *tok,
                                            struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDAST_TYPESPEC_INT:
        return MIDAST_TYPESPEC_SHORT;
    case MIDAST_TYPESPEC_UINT:
        return MIDAST_TYPESPEC_USHORT;

    default:
        midgen_dynpush(diags, bad_qual_err("short", tok));
        return spec;
    }
}

static enum midast_TypeSpec make_spec_long(enum midast_TypeSpec spec,
                                           const struct midlex_Token *tok,
                                           struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDAST_TYPESPEC_INT:
        return MIDAST_TYPESPEC_LONG;
    case MIDAST_TYPESPEC_UINT:
        return MIDAST_TYPESPEC_ULONG;
    case MIDAST_TYPESPEC_DOUBLE:
        return MIDAST_TYPESPEC_LONGDOUBLE;

    default:
        midgen_dynpush(diags, bad_qual_err("long", tok));
        return spec;
    }
}

static enum midast_TypeSpec make_spec_longlong(enum midast_TypeSpec spec,
                                               const struct midlex_Token *tok,
                                               struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDAST_TYPESPEC_INT:
        return MIDAST_TYPESPEC_LONGLONG;
    case MIDAST_TYPESPEC_UINT:
        return MIDAST_TYPESPEC_ULONGLONG;

    default:
        midgen_dynpush(diags, bad_qual_err("long long", tok));
        return spec;
    }
}

void midpar_set_squal_flag(struct midast_TypeStorQual *qual,
                           const struct midlex_Token *tok,
                           struct mid_DiagVec *diags)
{
    switch (tok->type) {
    case MIDLEX_TOKENTYPE_STATIC:
        if (diags && qual->is_static)
            midgen_dynpush(diags, duplicate_qual_warn("static", tok));
        qual->is_static = true;
        break;

    case MIDLEX_TOKENTYPE_CONSTEXPR:
        if (diags && qual->is_constexpr)
            midgen_dynpush(diags, duplicate_qual_warn("constexpr", tok));
        qual->is_constexpr = true;
        break;

    case MIDLEX_TOKENTYPE_TYPEDEF:
        if (diags && qual->is_typedef)
            midgen_dynpush(diags, duplicate_qual_warn("typedef", tok));
        qual->is_typedef = true;
        break;

    case MIDLEX_TOKENTYPE_EXPLICIT:
        if (diags && qual->is_explicit)
            midgen_dynpush(diags, duplicate_qual_warn("explicit", tok));
        qual->is_explicit = true;
        break;

    default:
        MID_CRASH("token is not a storage qualifier");
    }
}

void midpar_set_dqual_flag(struct midast_TypeDataQual *qual,
                           const struct midlex_Token *tok,
                           struct mid_DiagVec *diags)
{
    switch (tok->type) {
    case MIDLEX_TOKENTYPE_CONST:
        if (diags && qual->is_const)
            midgen_dynpush(diags, duplicate_qual_warn("const", tok));
        qual->is_const = true;
        break;

    case MIDLEX_TOKENTYPE_VOLATILE:
        if (diags && qual->is_volatile)
            midgen_dynpush(diags, duplicate_qual_warn("volatile", tok));
        qual->is_volatile = true;
        break;

    default:
        MID_CRASH("token is not a data qualifier");
    }
}

midlex_TokenIter midpar_parse_quals(midlex_TokenIter start,
                                    struct midast_TypeStorQual *squals,
                                    struct midast_TypeDataQual *dquals,
                                    struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    for (i = start; midlex_is_typequal(i->type); ++i) {
        if (midlex_is_typestorqual(i->type))
            midpar_set_squal_flag(squals, i, diags);
        else
            midpar_set_dqual_flag(dquals, i, diags);
    }

    return i;
}

static struct midast_Type toktype_to_type(enum midlex_TokenType type)
{
    struct midast_Type ret = {};
    midgen_dynpush(&ret.dquals, (struct midast_TypeDataQual){});

    switch (type) {
    case MIDLEX_TOKENTYPE_VOID:
        ret.spec = MIDAST_TYPESPEC_VOID;
        break;

    case MIDLEX_TOKENTYPE_CHAR:
        ret.spec = MIDAST_TYPESPEC_CHAR;
        break;

    case MIDLEX_TOKENTYPE_WCHAR:
        ret.spec = MIDAST_TYPESPEC_WCHAR;
        break;

    case MIDLEX_TOKENTYPE_CHAR16:
        ret.spec = MIDAST_TYPESPEC_CHAR16;
        break;

    case MIDLEX_TOKENTYPE_CHAR32:
        ret.spec = MIDAST_TYPESPEC_CHAR32;
        break;

    case MIDLEX_TOKENTYPE_INT:
        ret.spec = MIDAST_TYPESPEC_INT;
        break;

    case MIDLEX_TOKENTYPE_FLOAT:
        ret.spec = MIDAST_TYPESPEC_FLOAT;
        break;

    case MIDLEX_TOKENTYPE_DOUBLE:
        ret.spec = MIDAST_TYPESPEC_DOUBLE;
        break;

    case MIDLEX_TOKENTYPE_BOOL:
        ret.spec = MIDAST_TYPESPEC_BOOL;
        break;

    case MIDLEX_TOKENTYPE_STRUCT:
    case MIDLEX_TOKENTYPE_CLASS:
        ret.spec = MIDAST_TYPESPEC_STRUCT;
        break;

    case MIDLEX_TOKENTYPE_UNION:
        ret.spec = MIDAST_TYPESPEC_UNION;
        break;

    case MIDLEX_TOKENTYPE_ENUM:
        ret.spec = MIDAST_TYPESPEC_ENUM;
        break;

    case MIDLEX_TOKENTYPE_AUTO:
        ret.spec = MIDAST_TYPESPEC_AUTO;
        break;

    default:
        MID_CRASH("can only convert POD type spec tokens to midast_Type");
    }

    return ret;
}

static struct midast_Type type_name_type(midlex_TokenIter ident_end,
                                         midlex_TokenIter *out_end,
                                         const struct midsema_Ident *ident,
                                         struct midast_Allocators *allocs,
                                         struct mid_DiagVec *diags)
{
    if (!midsema_ident_is_tmplt(ident->type)) {
        if (out_end)
            *out_end = ident_end;

        struct midast_Type ret;
        assert(midsema_get_ident_type(ident, &ret));
        return ret;
    }

    // the type is a template and therefore we need to parse the template
    // arguments. example:
    //  Type<...>
    //  ^
    // toks[start]
    auto l_angle = ident_end;
    midlex_TokenIter r_angle;
    struct midast_TmpltArgVec args = midpar_parse_tmplt_args(
        l_angle, &r_angle, ident->parent, allocs, diags);
    if (out_end)
        *out_end = r_angle + 1;

    auto tmplt = ident->decl->parent;
    struct midast_Type ret =
        midsema_instantiate_class_tmplt(tmplt, &args, allocs, diags);

    midgen_dyndeinit(&args, midast_tmplt_arg_deinit);
    return ret;
}

// parses the type specifier and its preceding qualifiers
// static const int *const &x
// ^^^^^^^^^^^^^^^^
struct midast_Type midpar_parse_type_base(midlex_TokenIter start,
                                          midlex_TokenIter *out_end,
                                          struct midsema_Scope *scope,
                                          struct midast_Allocators *allocs,
                                          struct mid_DiagVec *diags)
{
    struct midast_Type ret = {};

    auto i = start;

    // this could definitely be written way better

    // point to the token holding the modifier
    midlex_TokenIter is_signed = nullptr;
    midlex_TokenIter is_unsigned = nullptr;
    midlex_TokenIter is_short = nullptr;
    midlex_TokenIter is_long = nullptr;
    midlex_TokenIter is_longlong = nullptr;

    struct midast_TypeDataQual dquals = {};
    struct midast_TypeStorQual squals = {};

    bool spec_is_typedef = false;
    bool missing_spec = true;

    // FIXME: organize this better

    for (; midlex_is_typequal(i->type) || midlex_is_funcqual(i->type) ||
           midlex_is_typemod(i->type) || tok_is_type_spec(scope, i) ||
           tok_is_namespace_name(scope, i) ||
           i->type == MIDLEX_TOKENTYPE_SCOPE_RES;
         ++i) {
        if (midlex_is_typedataqual(i->type)) {
            midpar_set_dqual_flag(&dquals, i, diags);
        } else if (i->type == MIDLEX_TOKENTYPE_SIGNED) {
            if (is_signed)
                midgen_dynpush(diags, duplicate_qual_warn("signed", i));
            if (is_unsigned)
                midgen_dynpush(diags, bad_qual_err("signed", i));
            is_signed = i;
        } else if (i->type == MIDLEX_TOKENTYPE_UNSIGNED) {
            if (is_unsigned)
                midgen_dynpush(diags, duplicate_qual_warn("unsigned", i));
            if (is_signed)
                midgen_dynpush(diags, bad_qual_err("unsigned", i));
            is_unsigned = i;
        } else if (i->type == MIDLEX_TOKENTYPE_SHORT) {
            if (is_short)
                midgen_dynpush(diags, duplicate_qual_warn("short", i));
            else if (is_long || is_longlong)
                midgen_dynpush(diags, bad_qual_err("short", i));
            is_short = i;
        } else if (i->type == MIDLEX_TOKENTYPE_LONG) {
            if (is_longlong || is_short) {
                midgen_dynpush(diags, bad_qual_err("long", i));
            } else if (is_long) {
                is_longlong = i;
                is_long = NULL;
            } else {
                is_long = i;
            }
        } else if (midlex_is_typequal(i->type) || midlex_is_funcqual(i->type)) {
            midpar_set_squal_flag(&squals, i, diags);
        } else if (missing_spec) {
            missing_spec = false;
            if (midpar_is_scope_res(i)) {
                struct midpar_ScopeResResult scope_res =
                    midpar_parse_scope_res(i, &i, scope, diags);

                if (scope_res.failed) {
                    ret = midast_create_unknown_type();
                } else if (scope_res.is_operator) {
                    midgen_dynpush(
                        diags, middiag_expected_token_err("identifier", i - 1));
                    ret = midast_create_unknown_type();
                } else {
                    ret = type_name_type(i, &i, scope_res.ident, allocs, diags);
                }
                --i;
            } else if (i->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
                const struct midsema_Ident *ident =
                    midsema_find_ident(scope, i->ident);
                if (!ident) {
                    midgen_dynpush(diags,
                                   middiag_ident_undeclared_err(i->ident, i));
                    ret = midast_create_unknown_type();
                } else {
                    ++i;
                    ret = type_name_type(i, &i, ident, allocs, diags);
                    --i;
                }
            } else {
                ret = toktype_to_type(i->type);
            }
            spec_is_typedef = ret.squals.is_typedef;
        } else {
            break;
        }
    }
    ret.squals = squals;
    if (!spec_is_typedef && !missing_spec)
        ret.dquals.arr[0] = dquals;
    else if (!spec_is_typedef && missing_spec)
        midgen_dynpush(&ret.dquals, dquals);

    // short, long and long long don't need a type spec
    if ((is_short || is_long || is_longlong) && missing_spec) {
        missing_spec = false;
        ret.spec = MIDAST_TYPESPEC_INT;
    } else if (missing_spec) {
        midgen_dynpush(diags,
                       middiag_expected_token_err("type specifier", start));
        ret.spec = MIDAST_TYPESPEC_UNKNOWN;
    }

    if (is_signed)
        ret.spec = make_spec_signed(ret.spec, is_signed, diags);
    else if (is_unsigned)
        ret.spec = make_spec_unsigned(ret.spec, is_unsigned, diags);

    if (is_short)
        ret.spec = make_spec_short(ret.spec, is_short, diags);
    else if (is_long)
        ret.spec = make_spec_long(ret.spec, is_long, diags);
    else if (is_longlong)
        ret.spec = make_spec_longlong(ret.spec, is_longlong, diags);

    if (ret.squals.is_constexpr)
        ret.dquals.arr[0].is_const = true;

    if (out_end)
        *out_end = i;
    return ret;
}

static void set_array_len(struct midast_TypeArray *arr,
                          const struct midsema_Scope *scope,
                          struct mid_DiagVec *diags)
{
    if (!arr->len_expr)
        return;

    // defaults to zero on error for now
    arr->len = 0;

    if (!midsema_type_is_integral(&arr->len_expr->ret))
        midgen_dynpush(diags,
                       middiag_create_simple(
                           MIDDIAG_TYPE_ERROR, MIDAST_GET_START(arr->len_expr),
                           "the length of an array must be integral"));
    else if (!arr->len_expr->constant)
        midgen_dynpush(
            diags, middiag_create_simple(
                       MIDDIAG_TYPE_ERROR, MIDAST_GET_START(arr->len_expr),
                       "the length of an array must be a constant expression"));
    else {
        bool failed;
        struct midlit_Value val =
            midsema_eval_expr(arr->len_expr, scope, &failed, false);
        assert(!failed);

        if (midlit_kind(&val) == MIDLIT_VALUE_SIGNED_INT &&
            midint_is_negative(&midlit_v(&val)->i))
            midgen_dynpush(
                diags, middiag_create_simple(
                           MIDDIAG_TYPE_ERROR, MIDAST_GET_START(arr->len_expr),
                           "the length of an array can't be negative"));
        else
            arr->len = midint_to_uint(&midlit_v(&val)->i);
    }
}

static void parse_decl_part_loop(midlex_TokenIter start,
                                 midlex_TokenIter *out_end,
                                 midlex_TokenIter *out_declname,
                                 struct midast_Type *res, bool in_expr,
                                 struct midsema_Scope *scope,
                                 struct midast_Allocators *allocs,
                                 struct mid_DiagVec *diags);

static void parse_fptr(midlex_TokenIter lparen, midlex_TokenIter param_lparen,
                       midlex_TokenIter *out_end,
                       midlex_TokenIter *out_declname, struct midast_Type *res,
                       struct midsema_Scope *scope,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags);

static void parse_array_brackets(midlex_TokenIter lbracket,
                                 midlex_TokenIter *out_end,
                                 struct midast_Type *res,
                                 struct midsema_Scope *scope,
                                 struct midast_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    midlex_TokenIter rbracket = lbracket + 1;
    if (rbracket->type != MIDLEX_TOKENTYPE_R_SQBRACKET) {
        res->array->len_expr = midpar_parse_assign_expr(
            nullptr, lbracket + 1, &rbracket, scope, allocs, diags);
    }

    if (rbracket->type != MIDLEX_TOKENTYPE_R_SQBRACKET)
        midgen_dynpush(diags, middiag_expected_token_err("']'", lbracket));

    if (out_end)
        *out_end = rbracket + 1;

    set_array_len(res->array, scope, diags);
}

// shallow-copies elem
static struct midast_Type create_array(struct midast_Type *elem)
{
    struct midast_Type type =
        midast_create_simple_type(MIDAST_TYPESPEC_ARRAY, 0);

    type.array = mid_calloc(1, sizeof(*type.array));
    type.array->elem = *elem;

    type.squals = type.array->elem.squals;
    type.dquals.arr[0] = type.array->elem.dquals.arr[0];

    return type;
}

// shallow-copies elem
static struct midast_Type create_fptr(struct midast_Type *ret)
{
    struct midast_Type type =
        midast_create_simple_type(MIDAST_TYPESPEC_FPTR, 0);

    type.fptr = mid_calloc(1, sizeof(*type.fptr));
    type.fptr->ret = *ret;

    return type;
}

static struct mid_Diag
array_of_incomplete_type_err(const struct midast_Type *elem,
                             const struct midlex_Token *tok)
{
    char *elem_str = midsema_type_to_str(elem, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok, "array of incomplete type '%s'", elem_str);

    free(elem_str);
    return ret;
}

static struct midast_Type *get_next_type(const struct midast_Type *type)
{
    if (type->spec == MIDAST_TYPESPEC_ARRAY)
        return &type->array->elem;
    else if (type->spec == MIDAST_TYPESPEC_FPTR)
        return &type->fptr->ret;

    MID_CRASH("cant get next type");
}

static void parse_trailing_fptrs_arrays(midlex_TokenIter start,
                                        midlex_TokenIter *out_end,
                                        struct midast_Type *res,
                                        struct midsema_Scope *scope,
                                        struct midast_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    midlex_TokenIter cur = start;
    struct midast_Type *cur_type = get_next_type(res);

    while (cur->type == MIDLEX_TOKENTYPE_L_SQBRACKET ||
           cur->type == MIDLEX_TOKENTYPE_L_PAREN) {
        if (cur->type == MIDLEX_TOKENTYPE_L_PAREN) {
            parse_fptr(nullptr, cur, &cur, nullptr, cur_type, scope, allocs,
                       diags);
            continue;
        }

        *cur_type = create_array(cur_type);

        midlex_TokenIter cur_lbracket = cur;
        parse_array_brackets(cur, &cur, cur_type, scope, allocs, diags);

        if (!cur_type->array->len_expr)
            midgen_dynpush(
                diags, array_of_incomplete_type_err(cur_type, cur_lbracket));

        cur_type = get_next_type(res);
    }

    if (out_end)
        *out_end = cur;
}

// lparen           - set to NULL if there isnt one, like for simple types such
//                    as "int arr[x]"
// example:
//          int (**array)[height][width]
//              ^        ^             ^
//           lparen  lbracket    out_end - 1
static void parse_array(midlex_TokenIter lparen, midlex_TokenIter lbracket,
                        midlex_TokenIter *out_end,
                        midlex_TokenIter *out_declname, struct midast_Type *res,
                        struct midsema_Scope *scope,
                        struct midast_Allocators *allocs,
                        struct mid_DiagVec *diags)
{
    *res = create_array(res);

    midlex_TokenIter cur = lbracket;
    parse_array_brackets(cur, &cur, res, scope, allocs, diags);

    parse_trailing_fptrs_arrays(cur, &cur, res, scope, allocs, diags);

    if (out_end)
        *out_end = cur;

    if (lparen)
        parse_decl_part_loop(lparen + 1, nullptr, out_declname, res, false,
                             scope, allocs, diags);
}

static struct mid_Diag expected_param_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "expected a parameter type");
}

static void
parse_fptr_params(midlex_TokenIter param_lparen, midlex_TokenIter *out_end,
                  struct midast_Type *res, struct midsema_Scope *scope,
                  struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    midlex_TokenIter param_rparen =
        midpar_find_twin_paren(param_lparen, nullptr);
    if (!param_rparen) {
        midgen_dynpush(diags, middiag_expected_token_err("')'", param_lparen));
        param_rparen = param_lparen;
    }

    if (out_end)
        *out_end = param_rparen + 1;

    for (midlex_TokenIter i = param_lparen + 1; i < param_rparen;) {
        if (i->type == MIDLEX_TOKENTYPE_ELLIPSIS) {
            res->fptr->variadic = true;
            if ((++i)->type == MIDLEX_TOKENTYPE_R_PAREN)
                continue;

            midgen_dynpush(diags, middiag_expected_token_err("')'", i));
            if (i->type == MIDLEX_TOKENTYPE_COMMA)
                ++i;
        }

        if (i->type == MIDLEX_TOKENTYPE_COMMA) {
            midgen_dynpush(diags, expected_param_err(i++ - 1));
            continue;
        }

        midgen_dynpush(
            &res->fptr->params,
            midpar_parse_type(i, &i, scope, nullptr, false, allocs, diags));

        if (i->type != MIDLEX_TOKENTYPE_COMMA &&
            i->type != MIDLEX_TOKENTYPE_R_PAREN) {
            midgen_dynpush(diags, middiag_expected_token_err("')'", i));
        } else {
            ++i;
        }
    }
    if ((param_rparen - 1)->type == MIDLEX_TOKENTYPE_COMMA)
        midgen_dynpush(diags, expected_param_err(param_rparen - 1));
}

// lparen           - set to NULL if there isnt one, like for types such as
//                    as "int fptr(int, ...)"
// example:
//          int (*const *fptr)(int, int, ...)
//              ^             ^             ^
//           lparen     param_lparen    out_end - 1
static void parse_fptr(midlex_TokenIter lparen, midlex_TokenIter param_lparen,
                       midlex_TokenIter *out_end,
                       midlex_TokenIter *out_declname, struct midast_Type *res,
                       struct midsema_Scope *scope,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
    *res = create_fptr(res);

    midlex_TokenIter cur = param_lparen;
    parse_fptr_params(cur, &cur, res, scope, allocs, diags);

    parse_trailing_fptrs_arrays(cur, &cur, res, scope, allocs, diags);

    if (out_end)
        *out_end = cur;

    if (lparen)
        parse_decl_part_loop(lparen + 1, nullptr, out_declname, res, false,
                             scope, allocs, diags);
}

static void parse_type_ptrs(midlex_TokenIter start, midlex_TokenIter *out_end,
                            struct midast_Type *res, struct mid_DiagVec *diags)
{
    midlex_TokenIter i = start;
    while (is_ptr_tok(i->type)) {
        // function ptrs will already have that first level of indirection
        if (i != start || res->spec != MIDAST_TYPESPEC_FPTR)
            midgen_dyninsert(&res->dquals, 0, (struct midast_TypeDataQual){});
        ++i;

        for (; midlex_is_typedataqual(i->type); ++i) {
            midpar_set_dqual_flag(&res->dquals.arr[0], i, diags);
        }
    }

    if (is_lv_ref_tok(i->type)) {
        res->lv_ref = true;
        ++i;
    } else if (is_rv_ref_tok(i->type)) {
        res->rv_ref = true;
        ++i;
    }

    if (out_end)
        *out_end = i;
}

// starts right after the type specifier
// int const *((*const x)(int))
//           ^
//         start
static void parse_decl_part_loop(midlex_TokenIter start,
                                 midlex_TokenIter *out_end,
                                 midlex_TokenIter *out_declname,
                                 struct midast_Type *res, bool in_expr,
                                 struct midsema_Scope *scope,
                                 struct midast_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    parse_type_ptrs(start, &i, res, diags);

    if (!in_expr && i->type == MIDLEX_TOKENTYPE_L_PAREN) {
        midlex_TokenIter rparen = midpar_find_twin_paren(i, nullptr);
        if (!rparen) {
            midgen_dynpush(diags, middiag_expected_token_err("')'", i));
            return;
        }

        midlex_TokenIter next = rparen + 1;
        if (next->type == MIDLEX_TOKENTYPE_L_SQBRACKET) {
            parse_array(i, next, out_end, out_declname, res, scope, allocs,
                        diags);
        } else if (next->type == MIDLEX_TOKENTYPE_L_PAREN) {
            parse_fptr(i, next, out_end, out_declname, res, scope, allocs,
                       diags);
        } else {
            if (out_end)
                *out_end = next;
            parse_decl_part_loop(i + 1, nullptr, out_declname, res, false,
                                 scope, allocs, diags);
        }
    } else {
        if (i->type == MIDLEX_TOKENTYPE_IDENTIFIER ||
            i->type == MIDLEX_TOKENTYPE_OPERATOR ||
            i->type == MIDLEX_TOKENTYPE_SCOPE_RES) {
            if (out_declname)
                *out_declname = i;

            if (midpar_is_scope_res(i))
                i = midpar_skip_scope_res(i);
            else
                ++i;
        }

        if (i->type == MIDLEX_TOKENTYPE_L_SQBRACKET) {
            parse_array(nullptr, i, out_end, nullptr, res, scope, allocs,
                        diags);
        } else if (out_end) {
            *out_end = i;
        }
    }
}

static struct midast_Type
parse_decl_part(midlex_TokenIter start, midlex_TokenIter *out_end,
                midlex_TokenIter *out_declname, const struct midast_Type *base,
                bool in_expr, struct midsema_Scope *scope,
                struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    struct midast_Type res = midast_copy_type(base);
    struct midast_TypeStorQual squals = res.squals;
    res.squals = (struct midast_TypeStorQual){};

    if (out_declname)
        *out_declname = nullptr;

    parse_decl_part_loop(start, out_end, out_declname, &res, in_expr, scope,
                         allocs, diags);

    // make sure the storage qualifiers are applied to the top of the type
    res.squals = squals;
    return res;
}

static struct midast_Type parse_type_no_base_impl(
    midlex_TokenIter start, midlex_TokenIter *out_end,
    const struct midast_Type *base, struct midsema_Scope *scope,
    midlex_TokenIter *out_declname, bool is_type_id, bool in_expr,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    if (in_expr)
        assert(is_type_id);

    midlex_TokenIter declname;
    struct midast_Type type = parse_decl_part(start, out_end, &declname, base,
                                              in_expr, scope, allocs, diags);

    if (declname && is_type_id)
        midgen_dynpush(diags,
                       middiag_create_simple(MIDDIAG_TYPE_ERROR, declname,
                                             "a type-id can't have a name"));

    if (out_declname)
        *out_declname = declname;

    return type;
}

struct midast_Type
midpar_parse_type(midlex_TokenIter start, midlex_TokenIter *out_end,
                  struct midsema_Scope *scope, midlex_TokenIter *out_declname,
                  bool is_type_id, struct midast_Allocators *allocs,
                  struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    struct midast_Type base =
        midpar_parse_type_base(start, &i, scope, allocs, diags);

    struct midast_Type ret = midpar_parse_type_no_base(
        i, out_end, &base, scope, out_declname, is_type_id, allocs, diags);

    midast_type_deinit(&base);
    return ret;
}

struct midast_Type midpar_parse_type_in_expr(midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             struct midsema_Scope *scope,
                                             struct midast_Allocators *allocs,
                                             struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    struct midast_Type base =
        midpar_parse_type_base(start, &i, scope, allocs, diags);

    struct midast_Type ret = parse_type_no_base_impl(
        i, out_end, &base, scope, nullptr, true, true, allocs, diags);

    midast_type_deinit(&base);
    return ret;
}

struct midast_Type midpar_parse_type_no_base(
    midlex_TokenIter start, midlex_TokenIter *out_end,
    const struct midast_Type *base, struct midsema_Scope *scope,
    midlex_TokenIter *out_declname, bool is_type_id,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags)
{
    return parse_type_no_base_impl(start, out_end, base, scope, out_declname,
                                   is_type_id, false, allocs, diags);
}

bool midpar_valid_type_start(midlex_TokenIter tok,
                             const struct midsema_Scope *scope)
{
    if (midlex_is_typemod(tok->type) || midlex_is_typequal(tok->type) ||
        midlex_is_funcqual(tok->type))
        return true;

    if (midpar_is_scope_res(tok)) {
        midlex_TokenIter ident_end;
        struct midpar_ScopeResResult scope_res =
            midpar_parse_scope_res(tok, &ident_end, scope, nullptr);

        if (scope_res.failed || scope_res.is_operator)
            return false;
        return midsema_ident_is_type_name(scope_res.ident->type);
    } else if (tok->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
        return midsema_is_type_name(scope, tok->ident);
    } else {
        return midlex_is_typespec(tok->type);
    }
}
