#include "cgllvm/name_mangle.h"
#include "ast/expr_kind.h"
#include "ast/func_decl.h"
#include "ast/type.h"
#include "ast/var_decl.h"
#include "dynstr.h"
#include "ints.h"
#include "macros.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/type.h"
#include <string.h>

static void mangle_dquals(struct midast_TypeDataQual dquals,
                          struct mid_Dynstr *str)
{
    // NOTE: order matters!
    if (dquals.is_volatile)
        midstr_append_char(str, 'V');
    if (dquals.is_const)
        midstr_append_char(str, 'K');
}

static void mangle_type_indirs(const struct midast_Type *type,
                               struct mid_Dynstr *str)
{
    for (mid_isize i = midsema_n_indir(type) - 0; i >= 1; --i) {
        midstr_append_char(str, 'P');
        mangle_dquals(type->dquals.arr[i], str);
    }
}

static void mangle_scope(const struct midsema_Scope *scope,
                         struct mid_Dynstr *str)
{
    if (scope->parent)
        mangle_scope(scope->parent, str);

    if (!midsema_is_rnce_scope(scope->type) ||
        scope->type == MIDSEMA_SCOPETYPE_ROOT)
        return;

    const char *name = midsema_scope_name(scope);
    assert(name);

    if (!strcmp(name, "std"))
        // namespace std is abbreviated to "St" with no length markers
        midstr_append(str, "St");
    else
        midstr_append_printf(str, "%zu%s", strlen(name), name);
}

static void mangle_type_spec_class(const struct midast_Type *type,
                                   struct mid_Dynstr *str)
{
    const struct midsema_Scope *scope =
        midsema_deref_identptr(&type->named)->class_info.def_scope;

    if (scope->parent->type != MIDSEMA_SCOPETYPE_ROOT)
        midstr_append_char(str, 'N');
    mangle_scope(scope, str);
}

static void mangle_type_spec(const struct midast_Type *type,
                             struct mid_Dynstr *str)
{
    switch (type->spec) {
    case MIDAST_TYPESPEC_VOID:
        midstr_append_char(str, 'v');
        break;

    case MIDAST_TYPESPEC_CHAR:
        midstr_append_char(str, 'c');
        break;
    case MIDAST_TYPESPEC_SCHAR:
        midstr_append_char(str, 'a');
        break;
    case MIDAST_TYPESPEC_UCHAR:
        midstr_append_char(str, 'h');
        break;

    case MIDAST_TYPESPEC_WCHAR:
        midstr_append_char(str, 'w');
        break;
    case MIDAST_TYPESPEC_CHAR16:
        midstr_append(str, "Ds");
        break;
    case MIDAST_TYPESPEC_CHAR32:
        midstr_append(str, "Di");
        break;

    case MIDAST_TYPESPEC_BOOL:
        midstr_append_char(str, 'b');
        break;

    case MIDAST_TYPESPEC_SHORT:
        midstr_append_char(str, 's');
        break;
    case MIDAST_TYPESPEC_USHORT:
        midstr_append_char(str, 't');
        break;

    case MIDAST_TYPESPEC_INT:
        midstr_append_char(str, 'i');
        break;
    case MIDAST_TYPESPEC_UINT:
        midstr_append_char(str, 'j');
        break;

    case MIDAST_TYPESPEC_LONG:
        midstr_append_char(str, 'l');
        break;
    case MIDAST_TYPESPEC_ULONG:
        midstr_append_char(str, 'm');
        break;

    case MIDAST_TYPESPEC_LONGLONG:
        midstr_append_char(str, 'x');
        break;
    case MIDAST_TYPESPEC_ULONGLONG:
        midstr_append_char(str, 'y');
        break;

    case MIDAST_TYPESPEC_FLOAT:
        midstr_append_char(str, 'f');
        break;
    case MIDAST_TYPESPEC_DOUBLE:
        midstr_append_char(str, 'd');
        break;
    case MIDAST_TYPESPEC_LONGDOUBLE:
        midstr_append_char(str, 'e');
        break;

    case MIDAST_TYPESPEC_NULLPTR:
        midstr_append(str, "Dn");
        break;

    case MIDAST_TYPESPEC_STRUCT:
    case MIDAST_TYPESPEC_UNION:
        mangle_type_spec_class(type, str);
        break;

    default:
        MID_CRASH("mangling this type spec is not supported");
    }
}

static void mangle_type_impl(const struct midast_Type *type,
                             struct mid_Dynstr *str)
{
    if (type->lv_ref || type->rv_ref) {
        midstr_append_char(str, type->lv_ref ? 'R' : 'O');
        mangle_dquals(type->dquals.arr[0], str);
    }

    mangle_type_indirs(type, str);
    mangle_type_spec(type, str);
}

char *midllvm_mangle_type(const struct midast_Type *type)
{
    struct mid_Dynstr str = {};
    mangle_type_impl(type, &str);
    return str.str;
}

static void mangle_func_params(const struct midast_FuncDecl *func,
                               struct mid_Dynstr *str)
{
    if (func->params.len == 0 && !func->variadic) {
        midstr_append_char(str, 'v');
        return;
    }

    for (mid_isize i = 0; i < func->params.len; ++i) {
        const struct midast_VarDecl *param = func->params.arr[i];

        mangle_type_impl(&param->type, str);
    }

    if (func->variadic)
        midstr_append_char(str, 'z');
}

static const char *operator_name(enum midast_ExprKind op)
{
    switch (op) {
    case MIDAST_EXPR_LOGICAL_AND:
        return "aa";

    case MIDAST_EXPR_REF:
        return "ad";

    case MIDAST_EXPR_BITWISE_AND:
        return "an";

    case MIDAST_EXPR_AND_ASSIGN:
        return "aN";

    case MIDAST_EXPR_ASSIGN:
        return "aS";

        /*
    case MIDAST_EXPR_ALIGNOF:
        return "N";
        */

    case MIDAST_EXPR_FUNC_CALL:
        return "cl";

    case MIDAST_EXPR_COMMA:
        return "cm";

    case MIDAST_EXPR_BITWISE_NOT:
        return "co";

    case MIDAST_EXPR_CAST:
        return "cv";

    case MIDAST_EXPR_DELETE_ARR:
        return "da";

    case MIDAST_EXPR_DEREF:
        return "de";

    case MIDAST_EXPR_DELETE:
        return "dl";

    case MIDAST_EXPR_DIV:
        return "dv";

    case MIDAST_EXPR_DIV_ASSIGN:
        return "dV";

    case MIDAST_EXPR_BITWISE_XOR:
        return "eo";

    case MIDAST_EXPR_XOR_ASSIGN:
        return "eO";

    case MIDAST_EXPR_EQ:
        return "eq";

    case MIDAST_EXPR_GTEQ:
        return "ge";

    case MIDAST_EXPR_GT:
        return "gt";

    case MIDAST_EXPR_ARRAY_SUBSCR:
        return "ix";

    case MIDAST_EXPR_LTEQ:
        return "le";

    case MIDAST_EXPR_LEFT_SHIFT:
        return "ls";

    case MIDAST_EXPR_LEFT_SHIFT_ASSIGN:
        return "lS";

    case MIDAST_EXPR_LT:
        return "lt";

    case MIDAST_EXPR_SUB:
        return "mi";

    case MIDAST_EXPR_SUB_ASSIGN:
        return "mI";

    case MIDAST_EXPR_MUL:
        return "ml";

    case MIDAST_EXPR_MUL_ASSIGN:
        return "mL";

    case MIDAST_EXPR_PREFIX_DEC:
    case MIDAST_EXPR_POSTFIX_DEC:
        return "mm";

    case MIDAST_EXPR_NEW_ARR:
        return "na";

    case MIDAST_EXPR_NEQ:
        return "ne";

    case MIDAST_EXPR_UNARY_MINUS:
        return "ng";

    case MIDAST_EXPR_LOGICAL_NOT:
        return "nt";

    case MIDAST_EXPR_NEW:
        return "nw";

    case MIDAST_EXPR_LOGICAL_OR:
        return "oo";

    case MIDAST_EXPR_BITWISE_OR:
        return "or";

    case MIDAST_EXPR_OR_ASSIGN:
        return "oR";

    case MIDAST_EXPR_ADD:
        return "pl";

    case MIDAST_EXPR_ADD_ASSIGN:
        return "pL";

    case MIDAST_EXPR_PTR_TO_PTR_MEMB_SEL:
        return "pm";

    case MIDAST_EXPR_PREFIX_INC:
    case MIDAST_EXPR_POSTFIX_INC:
        return "pp";

    case MIDAST_EXPR_UNARY_PLUS:
        return "ps";

    case MIDAST_EXPR_PTR_MEMB_SEL:
        return "pt";

    case MIDAST_EXPR_CONDITIONAL:
        return "qu";

    case MIDAST_EXPR_MOD:
        return "rm";

    case MIDAST_EXPR_MOD_ASSIGN:
        return "rM";

    case MIDAST_EXPR_RIGHT_SHIFT:
        return "rs";

    case MIDAST_EXPR_RIGHT_SHIFT_ASSIGN:
        return "rS";

    case MIDAST_EXPR_BIN_SCOPE_RES:
    case MIDAST_EXPR_UNARY_SCOPE_RES:
        return "sr";

    default:
        MID_CRASH("unsupported operator");
    }
}

static void mangle_func_name(const struct midast_FuncDecl *func,
                             struct mid_Dynstr *str)
{
    if (func->is_op_overload) {
        operator_name(func->op_overload);
    } else if (func->is_dtor) {
        // TODO: properly implement this
        midstr_append_printf(str, "D1");
    } else if (func->is_tor) {
        // TODO: properly implement this
        midstr_append_printf(str, "C1");
    } else {
        midstr_append_printf(str, "%zu%s", strlen(func->name), func->name);
    }
}

static void mangle_generic_func(const struct midast_FuncDecl *func,
                                struct mid_Dynstr *str)
{
    const struct midsema_Scope *scope = func->param_scope->parent;

    midstr_append(str, "_Z");
    if (scope->parent) {
        // scope is nested
        midstr_append_char(str, 'N');
        mangle_scope(scope, str);
        mangle_func_name(func, str);
        midstr_append_char(str, 'E');
    } else {
        mangle_func_name(func, str);
    }

    mangle_func_params(func, str);
}

static void mangle_member_func(const struct midast_FuncDecl *func,
                               struct mid_Dynstr *str)
{
    const struct midsema_Scope *scope = func->param_scope->parent;

    midstr_append(str, "_ZN");

    if (func->quals.is_volatile)
        midstr_append_char(str, 'V');
    if (func->quals.is_const)
        midstr_append_char(str, 'K');

    mangle_scope(scope, str);
    mangle_func_name(func, str);
    midstr_append_char(str, 'E');

    mangle_func_params(func, str);
}

char *midllvm_mangle_func(const struct midast_FuncDecl *func)
{
    struct mid_Dynstr str = {};

    if (midsema_func_is_method(func))
        mangle_member_func(func, &str);
    else if (midsema_func_is_main(func))
        // the main function doesn't get mangled
        midstr_append(&str, "main");
    else
        mangle_generic_func(func, &str);

    return str.str;
}
