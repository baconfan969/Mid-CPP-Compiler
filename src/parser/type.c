#include "parser/type.h"
#include "apint.h"
#include "cmd.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "literal.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/expr.h"
#include "parser/find_twin.h"
#include "parser/scope.h"
#include "parser/template.h"
#include "sema/expr_eval.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/template.h"
#include "sema/type.h"
#include "types.h"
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

void midpar_type_deinit(struct midpar_Type *self)
{
    if (self->spec == MIDPAR_TYPESPEC_FPTR) {
        midgen_dyndeinit(&self->fptr->params, midpar_type_deinit);
        midpar_type_deinit(&self->fptr->ret);
        free(self->fptr);
    } else if (self->spec == MIDPAR_TYPESPEC_ARRAY) {
        midpar_type_deinit(&self->array->elem);
        free(self->array);
    }

    midgen_dyndeinit(&self->dquals);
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

static struct mid_Diag unnecessary_qual_warn(const char *qual,
                                             const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("unnecessary '%s' qualifier", qual),
        .warn = MIDDIAG_WARN_UNNECESSARY_QUALIFIER,
        .type = MIDDIAG_TYPE_WARNING,
    };
}

static struct mid_Diag expected_paren(bool left, const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("expected '%c'", left ? '(' : ')'),
        .err = MIDDIAG_ERR_MISSING_PAREN,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct mid_Diag spec_unsignable_err(const char *type_name,
                                           const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("type '%s' cannot be made signed or unsigned",
                                 type_name),
        .err = MIDDIAG_ERR_TYPE_UNSIGNABLE,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static struct mid_Diag bad_qual_err(const char *type_name,
                                    const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("bad qualifier '%s'", type_name),
        .err = MIDDIAG_ERR_TYPE_UNSIGNABLE,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static enum midpar_TypeSpec make_spec_signed(enum midpar_TypeSpec spec,
                                             const struct midlex_Token *tok,
                                             struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_CHAR:
    case MIDPAR_TYPESPEC_SCHAR:
    case MIDPAR_TYPESPEC_UCHAR:
        return MIDPAR_TYPESPEC_SCHAR;

    case MIDPAR_TYPESPEC_SHORT:
    case MIDPAR_TYPESPEC_USHORT:
        return MIDPAR_TYPESPEC_SHORT;

    case MIDPAR_TYPESPEC_INT:
    case MIDPAR_TYPESPEC_UINT:
        return MIDPAR_TYPESPEC_INT;

    case MIDPAR_TYPESPEC_LONG:
    case MIDPAR_TYPESPEC_ULONG:
        return MIDPAR_TYPESPEC_LONG;

    case MIDPAR_TYPESPEC_LONGLONG:
    case MIDPAR_TYPESPEC_ULONGLONG:
        return MIDPAR_TYPESPEC_LONGLONG;

    default:
        midgen_dynpush(diags,
                       spec_unsignable_err(midsema_typespec_to_str(spec), tok));
        return spec;
    }
}

static enum midpar_TypeSpec make_spec_unsigned(enum midpar_TypeSpec spec,
                                               const struct midlex_Token *tok,
                                               struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_CHAR:
    case MIDPAR_TYPESPEC_SCHAR:
    case MIDPAR_TYPESPEC_UCHAR:
        return MIDPAR_TYPESPEC_UCHAR;

    case MIDPAR_TYPESPEC_SHORT:
    case MIDPAR_TYPESPEC_USHORT:
        return MIDPAR_TYPESPEC_USHORT;

    case MIDPAR_TYPESPEC_INT:
    case MIDPAR_TYPESPEC_UINT:
        return MIDPAR_TYPESPEC_UINT;

    case MIDPAR_TYPESPEC_LONG:
    case MIDPAR_TYPESPEC_ULONG:
        return MIDPAR_TYPESPEC_ULONG;

    case MIDPAR_TYPESPEC_LONGLONG:
    case MIDPAR_TYPESPEC_ULONGLONG:
        return MIDPAR_TYPESPEC_ULONGLONG;

    default:
        midgen_dynpush(diags,
                       spec_unsignable_err(midsema_typespec_to_str(spec), tok));
        return spec;
    }
}

static enum midpar_TypeSpec make_spec_short(enum midpar_TypeSpec spec,
                                            const struct midlex_Token *tok,
                                            struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_INT:
        return MIDPAR_TYPESPEC_SHORT;
    case MIDPAR_TYPESPEC_UINT:
        return MIDPAR_TYPESPEC_USHORT;

    default:
        midgen_dynpush(diags, bad_qual_err("short", tok));
        return spec;
    }
}

static enum midpar_TypeSpec make_spec_long(enum midpar_TypeSpec spec,
                                           const struct midlex_Token *tok,
                                           struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_INT:
        return MIDPAR_TYPESPEC_LONG;
    case MIDPAR_TYPESPEC_UINT:
        return MIDPAR_TYPESPEC_ULONG;
    case MIDPAR_TYPESPEC_DOUBLE:
        return MIDPAR_TYPESPEC_LONGDOUBLE;

    default:
        midgen_dynpush(diags, bad_qual_err("long", tok));
        return spec;
    }
}

static enum midpar_TypeSpec make_spec_longlong(enum midpar_TypeSpec spec,
                                               const struct midlex_Token *tok,
                                               struct mid_DiagVec *diags)
{
    switch (spec) {
    case MIDPAR_TYPESPEC_INT:
        return MIDPAR_TYPESPEC_LONGLONG;
    case MIDPAR_TYPESPEC_UINT:
        return MIDPAR_TYPESPEC_ULONGLONG;

    default:
        midgen_dynpush(diags, bad_qual_err("long long", tok));
        return spec;
    }
}

void midpar_set_squal_flag(struct midpar_TypeStorQual *qual,
                           enum midlex_TokenType type)
{
    switch (type) {
    case MIDLEX_TOKENTYPE_STATIC:
        qual->is_static = true;
        break;

    case MIDLEX_TOKENTYPE_CONSTEXPR:
        qual->is_constexpr = true;
        break;

    case MIDLEX_TOKENTYPE_TYPEDEF:
        qual->is_typedef = true;
        break;

    case MIDLEX_TOKENTYPE_EXPLICIT:
        qual->is_explicit = true;
        break;

    default:
        MID_CRASH("token is not a storage qualifier");
    }
}

void midpar_set_dqual_flag(struct midpar_TypeDataQual *qual,
                           enum midlex_TokenType type)
{
    switch (type) {
    case MIDLEX_TOKENTYPE_CONST:
        qual->is_const = true;
        break;

    case MIDLEX_TOKENTYPE_VOLATILE:
        qual->is_volatile = true;
        break;

    default:
        MID_CRASH("token is not a data qualifier");
    }
}

midlex_TokenIter midpar_parse_quals(midlex_TokenIter start,
                                    struct midpar_TypeStorQual *squals,
                                    struct midpar_TypeDataQual *dquals)
{
    midlex_TokenIter i;
    for (i = start; midlex_is_typequal(i->type); ++i) {
        if (midlex_is_typestorqual(i->type))
            midpar_set_squal_flag(squals, i->type);
        else
            midpar_set_dqual_flag(dquals, i->type);
    }

    return i;
}

static struct midpar_Type type_name_type(midlex_TokenIter ident_end,
                                         midlex_TokenIter *out_end,
                                         const struct midsema_Ident *ident,
                                         struct midpar_Allocators *allocs,
                                         struct mid_DiagVec *diags)
{
    if (!midsema_ident_is_tmplt(ident->type)) {
        if (out_end)
            *out_end = ident_end;

        struct midpar_Type ret;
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
    struct midpar_TmpltArgVec args = midpar_parse_tmplt_args(
        l_angle, &r_angle, ident->parent, allocs, diags);
    if (out_end)
        *out_end = r_angle + 1;

    auto tmplt = ident->decl->parent;
    struct midpar_Type ret =
        midsema_instantiate_class_tmplt(tmplt, &args, allocs);

    midgen_dyndeinit(&args, midpar_tmplt_arg_deinit);
    return ret;
}

// parses the type specifier and its preceding qualifiers
// static const int *const &x
// ^^^^^^^^^^^^^^^^
struct midpar_Type midpar_parse_type_base(midlex_TokenIter start,
                                          midlex_TokenIter *out_end,
                                          struct midsema_Scope *scope,
                                          struct midpar_Allocators *allocs,
                                          struct mid_DiagVec *diags)
{
    struct midpar_Type ret = {};

    auto i = start;

    // this could definitely be written way better

    // point to the token holding the modifier
    midlex_TokenIter is_signed = NULL;
    midlex_TokenIter is_unsigned = NULL;
    midlex_TokenIter is_short = NULL;
    midlex_TokenIter is_long = NULL;
    midlex_TokenIter is_longlong = NULL;

    struct midpar_TypeDataQual dquals = {};
    struct midpar_TypeStorQual squals = {};

    bool spec_is_typedef = false;
    bool missing_spec = true;

    for (; midlex_is_typequal(i->type) || midlex_is_funcqual(i->type) ||
           midlex_is_typemod(i->type) || tok_is_type_spec(scope, i) ||
           tok_is_namespace_name(scope, i) ||
           i->type == MIDLEX_TOKENTYPE_SCOPE_RES;
         ++i) {
        if (midlex_is_typedataqual(i->type)) {
            midpar_set_dqual_flag(&dquals, i->type);
        } else if (i->type == MIDLEX_TOKENTYPE_SIGNED) {
            if (is_signed)
                midgen_dynpush(diags, unnecessary_qual_warn("signed", i));
            if (is_unsigned)
                midgen_dynpush(diags, bad_qual_err("signed", i));
            is_signed = i;
        } else if (i->type == MIDLEX_TOKENTYPE_UNSIGNED) {
            if (is_unsigned)
                midgen_dynpush(diags, unnecessary_qual_warn("unsigned", i));
            if (is_signed)
                midgen_dynpush(diags, bad_qual_err("unsigned", i));
            is_unsigned = i;
        } else if (i->type == MIDLEX_TOKENTYPE_SHORT) {
            if (is_short)
                midgen_dynpush(diags, unnecessary_qual_warn("short", i));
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
            midpar_set_squal_flag(&squals, i->type);
        } else if (missing_spec) {
            missing_spec = false;
            if (midpar_is_scope_res(i)) {
                const struct midsema_Ident *ident =
                    midpar_parse_scope_res(i, &i, scope, diags);
                if (!ident)
                    ret = midpar_create_unknown_type();
                else
                    ret = type_name_type(i, &i, ident, allocs, diags);
                --i;
            } else if (i->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
                const struct midsema_Ident *ident =
                    midsema_find_ident(scope, i->ident);
                if (!ident) {
                    midgen_dynpush(
                        diags,
                        middiag_ident_undeclared_err(
                            i->ident, i, MIDDIAG_ERR_UNDECLARED_IDENTIFIER));
                    ret = midpar_create_unknown_type();
                } else {
                    ++i;
                    ret = type_name_type(i, &i, ident, allocs, diags);
                    --i;
                }
            } else {
                ret = midpar_toktype_to_type(i->type);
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
        ret.spec = MIDPAR_TYPESPEC_INT;
    } else if (missing_spec) {
        struct mid_Diag err = {.pos = start->pos,
                               .line = start->line,
                               .msg = strdup("expected a type specifier"),
                               .err = MIDDIAG_ERR_MISSING_TYPESPEC,
                               .type = MIDDIAG_TYPE_ERROR};
        midgen_dynpush(diags, err);
        ret.spec = MIDPAR_TYPESPEC_INT; // default to int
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

    if (out_end)
        *out_end = i;
    return ret;
}

static struct mid_Diag nonconstexpr_arr_len_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str(
            "the length of an array must be a constant expression"),
        .err = MIDDIAG_ERR_BAD_ARRAY_LENGTH,
        .type = MIDDIAG_TYPE_ERROR};
}

static struct mid_Diag nonint_arr_len_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg =
            midcmd_fmt_to_str("the length of an array must be an integer type"),
        .err = MIDDIAG_ERR_BAD_ARRAY_LENGTH,
        .type = MIDDIAG_TYPE_ERROR};
}

static struct mid_Diag negative_arr_len_err(const struct midlex_Token *tok)
{
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("the length of an array can't be negative"),
        .err = MIDDIAG_ERR_BAD_ARRAY_LENGTH,
        .type = MIDDIAG_TYPE_ERROR};
}

static void set_array_len(struct midpar_TypeArray *arr,
                          const struct midsema_Scope *scope,
                          struct mid_DiagVec *diags)
{
    if (!arr->len_expr)
        return;

    // defaults to zero on error for now
    arr->len = 0;

    if (!midsema_type_is_integral(&arr->len_expr->ret))
        midgen_dynpush(diags, nonint_arr_len_err(arr->len_expr->tok));
    else if (!arr->len_expr->constant)
        midgen_dynpush(diags, nonconstexpr_arr_len_err(arr->len_expr->tok));
    else {
        bool failed;
        struct midlit_Value val =
            midsema_eval_expr(arr->len_expr, scope, &failed, false);
        assert(!failed);

        if (midlit_kind(&val) == MIDLIT_VALUE_SIGNED_INT &&
            midint_is_negative(&midlit_v(&val)->i))
            midgen_dynpush(diags, negative_arr_len_err(arr->len_expr->tok));
        else
            arr->len = midint_to_uint(&midlit_v(&val)->i);
    }
}

struct midpar_TypeFPtr midpar_copy_fptr_type(const struct midpar_TypeFPtr *fptr)
{
    struct midpar_TypeFPtr ret = {.has_ellipsis = fptr->has_ellipsis};
    ret.ret = midpar_copy_type(&fptr->ret);

    for (mid_isize i = 0; i < fptr->params.len; ++i)
        midgen_dynpush(&ret.params, midpar_copy_type(&fptr->params.arr[i]));

    return ret;
}

struct midpar_TypeArray
midpar_copy_array_type(const struct midpar_TypeArray *arr)
{
    struct midpar_TypeArray ret = {};
    ret.elem = midpar_copy_type(&arr->elem);
    ret.len = arr->len;
    return ret;
}

static void parse_decl_part_loop(midlex_TokenIter start,
                                 midlex_TokenIter *out_end,
                                 midlex_TokenIter *out_declname,
                                 struct midpar_Type *res, bool in_expr,
                                 struct midsema_Scope *scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags);

static void parse_fptr(midlex_TokenIter lparen, midlex_TokenIter param_lparen,
                       midlex_TokenIter *out_end,
                       midlex_TokenIter *out_declname, struct midpar_Type *res,
                       struct midsema_Scope *scope,
                       struct midpar_Allocators *allocs,
                       struct mid_DiagVec *diags);

static void parse_array_brackets(midlex_TokenIter lbracket,
                                 midlex_TokenIter *out_end,
                                 struct midpar_Type *res,
                                 struct midsema_Scope *scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    midlex_TokenIter rbracket = lbracket + 1;
    if (rbracket->type != MIDLEX_TOKENTYPE_R_SQBRACKET) {
        midgen_bumpmalloc(&allocs->expr, &res->array->len_expr);
        *res->array->len_expr = midpar_parse_assign_expr(
            lbracket + 1, &rbracket, scope, allocs, diags);
    }

    if (rbracket->type != MIDLEX_TOKENTYPE_R_SQBRACKET)
        midgen_dynpush(
            diags, middiag_expected_token_err("']'", lbracket,
                                              MIDDIAG_ERR_MISSING_SQBRACKET));

    if (out_end)
        *out_end = rbracket + 1;

    set_array_len(res->array, scope, diags);
}

// shallow-copies elem
static struct midpar_Type create_array(struct midpar_Type *elem)
{
    struct midpar_Type type =
        midpar_create_simple_type(MIDPAR_TYPESPEC_ARRAY, 0);
    type.array = mid_calloc(1, sizeof(*type.array));
    type.array->elem = *elem;

    return type;
}

// shallow-copies elem
static struct midpar_Type create_fptr(struct midpar_Type *ret)
{
    struct midpar_Type type =
        midpar_create_simple_type(MIDPAR_TYPESPEC_FPTR, 0);
    type.fptr = mid_calloc(1, sizeof(*type.fptr));
    type.fptr->ret = *ret;

    return type;
}

static struct mid_Diag
array_of_incomplete_type_err(const struct midpar_Type *elem,
                             const struct midlex_Token *tok)
{
    char *elem_str = midsema_type_to_str(elem, nullptr);

    struct mid_Diag ret = {
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("array of incomplete type '%s'", elem_str),
        .err = MIDDIAG_ERR_BAD_TYPE,
        .type = MIDDIAG_TYPE_ERROR,
    };

    free(elem_str);
    return ret;
}

static struct midpar_Type *get_next_type(const struct midpar_Type *type)
{
    if (type->spec == MIDPAR_TYPESPEC_ARRAY)
        return &type->array->elem;
    else if (type->spec == MIDPAR_TYPESPEC_FPTR)
        return &type->fptr->ret;

    MID_CRASH("cant get next type");
}

static void parse_trailing_fptrs_arrays(midlex_TokenIter start,
                                        midlex_TokenIter *out_end,
                                        struct midpar_Type *res,
                                        struct midsema_Scope *scope,
                                        struct midpar_Allocators *allocs,
                                        struct mid_DiagVec *diags)
{
    midlex_TokenIter cur = start;
    struct midpar_Type *cur_type = get_next_type(res);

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
                        midlex_TokenIter *out_declname, struct midpar_Type *res,
                        struct midsema_Scope *scope,
                        struct midpar_Allocators *allocs,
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
    return (struct mid_Diag){
        .pos = tok->pos,
        .line = tok->line,
        .msg = midcmd_fmt_to_str("expected a parameter type"),
        .err = MIDDIAG_ERR_MISSING_PARAMETER,
        .type = MIDDIAG_TYPE_ERROR,
    };
}

static void
parse_fptr_params(midlex_TokenIter param_lparen, midlex_TokenIter *out_end,
                  struct midpar_Type *res, struct midsema_Scope *scope,
                  struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    midlex_TokenIter param_rparen =
        midpar_find_twin_paren(param_lparen, nullptr);
    if (!param_rparen) {
        midgen_dynpush(diags,
                       middiag_expected_token_err("')'", param_lparen,
                                                  MIDDIAG_ERR_MISSING_PAREN));
        param_rparen = param_lparen;
    }

    if (out_end)
        *out_end = param_rparen + 1;

    for (midlex_TokenIter i = param_lparen + 1; i < param_rparen;) {
        if (i->type == MIDLEX_TOKENTYPE_ELLIPSIS) {
            res->fptr->has_ellipsis = true;
            if ((++i)->type == MIDLEX_TOKENTYPE_R_PAREN)
                continue;

            midgen_dynpush(diags, expected_paren(false, i));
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
            midgen_dynpush(diags, expected_paren(false, i));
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
                       midlex_TokenIter *out_declname, struct midpar_Type *res,
                       struct midsema_Scope *scope,
                       struct midpar_Allocators *allocs,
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
                            struct midpar_Type *res, struct mid_DiagVec *diags)
{
    midlex_TokenIter i = start;
    while (is_ptr_tok(i->type)) {
        // function ptrs will already have that first level of indirection
        if (i != start || res->spec != MIDPAR_TYPESPEC_FPTR)
            midgen_dyninsert(&res->dquals, 0, (struct midpar_TypeDataQual){});
        ++i;

        while (midlex_is_typedataqual(i->type)) {
            if (i->type == MIDLEX_TOKENTYPE_CONST) {
                if (res->dquals.arr[0].is_const)
                    midgen_dynpush(diags, unnecessary_qual_warn("const", i));
                res->dquals.arr[0].is_const = true;
            } else {
                if (res->dquals.arr[0].is_volatile)
                    midgen_dynpush(diags, unnecessary_qual_warn("volatile", i));
                res->dquals.arr[0].is_volatile = true;
            }

            ++i;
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
                                 struct midpar_Type *res, bool in_expr,
                                 struct midsema_Scope *scope,
                                 struct midpar_Allocators *allocs,
                                 struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    parse_type_ptrs(start, &i, res, diags);

    if (!in_expr && i->type == MIDLEX_TOKENTYPE_L_PAREN) {
        midlex_TokenIter rparen = midpar_find_twin_paren(i, nullptr);
        if (!rparen) {
            midgen_dynpush(diags, middiag_expected_token_err(
                                      "')'", i, MIDDIAG_ERR_MISSING_PAREN));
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

static struct midpar_Type
parse_decl_part(midlex_TokenIter start, midlex_TokenIter *out_end,
                midlex_TokenIter *out_declname, const struct midpar_Type *base,
                bool in_expr, struct midsema_Scope *scope,
                struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    struct midpar_Type res = midpar_copy_type(base);
    struct midpar_TypeStorQual squals = res.squals;
    res.squals = (struct midpar_TypeStorQual){};

    if (out_declname)
        *out_declname = nullptr;

    parse_decl_part_loop(start, out_end, out_declname, &res, in_expr, scope,
                         allocs, diags);

    // make sure the storage qualifiers are applied to the top of the type
    res.squals = squals;
    return res;
}

static struct midpar_Type parse_type_no_base_impl(
    midlex_TokenIter start, midlex_TokenIter *out_end,
    const struct midpar_Type *base, struct midsema_Scope *scope,
    midlex_TokenIter *out_declname, bool is_type_id, bool in_expr,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    if (in_expr)
        assert(is_type_id);

    midlex_TokenIter declname;
    struct midpar_Type type = parse_decl_part(start, out_end, &declname, base,
                                              in_expr, scope, allocs, diags);

    if (declname && is_type_id)
        midgen_dynpush(
            diags, middiag_type_id_w_name_err(declname, MIDDIAG_ERR_BAD_TYPE));

    if (out_declname)
        *out_declname = declname;

    return type;
}

struct midpar_Type
midpar_parse_type(midlex_TokenIter start, midlex_TokenIter *out_end,
                  struct midsema_Scope *scope, midlex_TokenIter *out_declname,
                  bool is_type_id, struct midpar_Allocators *allocs,
                  struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    struct midpar_Type base =
        midpar_parse_type_base(start, &i, scope, allocs, diags);

    struct midpar_Type ret = midpar_parse_type_no_base(
        i, out_end, &base, scope, out_declname, is_type_id, allocs, diags);

    midpar_type_deinit(&base);
    return ret;
}

struct midpar_Type midpar_parse_type_in_expr(midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             struct midsema_Scope *scope,
                                             struct midpar_Allocators *allocs,
                                             struct mid_DiagVec *diags)
{
    midlex_TokenIter i;
    struct midpar_Type base =
        midpar_parse_type_base(start, &i, scope, allocs, diags);

    struct midpar_Type ret = parse_type_no_base_impl(
        i, out_end, &base, scope, nullptr, true, true, allocs, diags);

    midpar_type_deinit(&base);
    return ret;
}

struct midpar_Type midpar_parse_type_no_base(
    midlex_TokenIter start, midlex_TokenIter *out_end,
    const struct midpar_Type *base, struct midsema_Scope *scope,
    midlex_TokenIter *out_declname, bool is_type_id,
    struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    return parse_type_no_base_impl(start, out_end, base, scope, out_declname,
                                   is_type_id, false, allocs, diags);
}

struct midpar_Type midpar_copy_type(const struct midpar_Type *type)
{
    struct midpar_Type ret = {
        .spec = type->spec,
        .squals = type->squals,
        .lv_ref = type->lv_ref,
        .rv_ref = type->rv_ref,
    };

    for (mid_isize i = 0; i < type->dquals.len; ++i)
        midgen_dynpush(&ret.dquals, type->dquals.arr[i]);

    if (type->spec == MIDPAR_TYPESPEC_FPTR) {
        ret.fptr = mid_malloc(sizeof(*ret.fptr));
        *ret.fptr = midpar_copy_fptr_type(type->fptr);
    } else if (type->spec == MIDPAR_TYPESPEC_ARRAY) {
        ret.array = mid_malloc(sizeof(*ret.array));
        *ret.array = midpar_copy_array_type(type->array);
    } else if (midsema_typespec_is_named(type->spec)) {
        ret.named = type->named;
    } else if (type->spec == MIDPAR_TYPESPEC_FUNC) {
        ret.func = type->func;
    }

    return ret;
}

struct midpar_Type midpar_toktype_to_type(enum midlex_TokenType type)
{
    struct midpar_Type ret = {};
    midgen_dynpush(&ret.dquals, (struct midpar_TypeDataQual){});

    switch (type) {
    case MIDLEX_TOKENTYPE_VOID:
        ret.spec = MIDPAR_TYPESPEC_VOID;
        break;

    case MIDLEX_TOKENTYPE_CHAR:
        ret.spec = MIDPAR_TYPESPEC_CHAR;
        break;

    case MIDLEX_TOKENTYPE_WCHAR:
        ret.spec = MIDPAR_TYPESPEC_WCHAR;
        break;

    case MIDLEX_TOKENTYPE_CHAR16:
        ret.spec = MIDPAR_TYPESPEC_CHAR16;
        break;

    case MIDLEX_TOKENTYPE_CHAR32:
        ret.spec = MIDPAR_TYPESPEC_CHAR32;
        break;

    case MIDLEX_TOKENTYPE_INT:
        ret.spec = MIDPAR_TYPESPEC_INT;
        break;

    case MIDLEX_TOKENTYPE_FLOAT:
        ret.spec = MIDPAR_TYPESPEC_FLOAT;
        break;

    case MIDLEX_TOKENTYPE_DOUBLE:
        ret.spec = MIDPAR_TYPESPEC_DOUBLE;
        break;

    case MIDLEX_TOKENTYPE_BOOL:
        ret.spec = MIDPAR_TYPESPEC_BOOL;
        break;

    case MIDLEX_TOKENTYPE_STRUCT:
    case MIDLEX_TOKENTYPE_CLASS:
        ret.spec = MIDPAR_TYPESPEC_STRUCT;
        break;

    case MIDLEX_TOKENTYPE_UNION:
        ret.spec = MIDPAR_TYPESPEC_UNION;
        break;

    case MIDLEX_TOKENTYPE_ENUM:
        ret.spec = MIDPAR_TYPESPEC_ENUM;
        break;

    case MIDLEX_TOKENTYPE_AUTO:
        ret.spec = MIDPAR_TYPESPEC_AUTO;
        break;

    default:
        MID_CRASH("can only convert POD type spec tokens to midpar_Type");
    }

    return ret;
}

bool midpar_valid_type_start(midlex_TokenIter tok,
                             const struct midsema_Scope *scope)
{
    if (midlex_is_typemod(tok->type) || midlex_is_typequal(tok->type) ||
        midlex_is_funcqual(tok->type))
        return true;

    if (midpar_is_scope_res(tok)) {
        struct mid_DiagVec tmp = {};
        midlex_TokenIter ident_end;
        const struct midsema_Ident *ident =
            midpar_parse_scope_res(tok, &ident_end, scope, &tmp);
        midgen_dyndeinit(&tmp);

        if (!ident)
            return false;
        return midsema_ident_is_type_name(ident->type);
    } else if (tok->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
        return midsema_is_type_name(scope, tok->ident);
    } else {
        return midlex_is_typespec(tok->type);
    }
}

enum midpar_TypeSpec midpar_uint_type_of_width(int32_t bytes)
{
    if (midtype_char_size == bytes)
        return MIDPAR_TYPESPEC_UCHAR;
    else if (midtype_short_size == bytes)
        return MIDPAR_TYPESPEC_USHORT;
    else if (midtype_int_size == bytes)
        return MIDPAR_TYPESPEC_UINT;
    else if (midtype_long_size == bytes)
        return MIDPAR_TYPESPEC_ULONG;
    else if (midtype_longlong_size == bytes)
        return MIDPAR_TYPESPEC_ULONGLONG;
    else
        return MIDPAR_TYPESPEC_INVALID;
}

enum midpar_TypeSpec midpar_sint_type_of_width(int32_t bytes)
{
    if (midtype_char_size == bytes)
        return MIDPAR_TYPESPEC_SCHAR;
    else if (midtype_short_size == bytes)
        return MIDPAR_TYPESPEC_SHORT;
    else if (midtype_int_size == bytes)
        return MIDPAR_TYPESPEC_INT;
    else if (midtype_long_size == bytes)
        return MIDPAR_TYPESPEC_LONG;
    else if (midtype_longlong_size == bytes)
        return MIDPAR_TYPESPEC_LONGLONG;
    else
        return MIDPAR_TYPESPEC_INVALID;
}

struct midpar_Type midpar_create_func_type(struct midsema_Scope *scope,
                                           const char *name)
{
    struct midpar_Type ret = {};
    ret.spec = MIDPAR_TYPESPEC_FUNC;
    ret.func.scope = scope;
    ret.func.name = name;

    midgen_dynpush(&ret.dquals, ((struct midpar_TypeDataQual){}));

    return ret;
}

struct midpar_Type midpar_create_named_type(struct midsema_IdentPtr ident,
                                            enum midpar_TypeSpec spec)
{
    struct midpar_Type ret = {.spec = spec};
    ret.named = ident;

    midgen_dynpush(&ret.dquals, ((struct midpar_TypeDataQual){}));

    return ret;
}

struct midpar_Type midpar_create_templated_type(struct midsema_IdentPtr ident)
{
    return midpar_create_named_type(ident, MIDPAR_TYPESPEC_TEMPLATED);
}

struct midpar_Type midpar_create_simple_type(enum midpar_TypeSpec spec,
                                             int n_indir)
{
    struct midpar_Type ret = {.spec = spec};

    for (int i = 0; i < n_indir + 1; ++i)
        midgen_dynpush(&ret.dquals, ((struct midpar_TypeDataQual){}));

    return ret;
}

struct midpar_Type midpar_create_unknown_type()
{
    return midpar_create_simple_type(MIDPAR_TYPESPEC_UNKNOWN, 0);
}
