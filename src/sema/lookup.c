#include "sema/lookup.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "macros.h"
#include "parser/ast.h"
#include "parser/astvec.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/func_decl.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/class.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/type.h"
#include "sema/type_conv.h"
#include "sort.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void add_scope(struct midsema_ScopePVec *scopes,
                      const struct midsema_Scope *scope)
{
    for (mid_isize i = 0; i < scopes->len; ++i) {
        if (scopes->arr[i] == scope)
            return;
    }

    midgen_dynpush(scopes, (struct midsema_Scope *)scope);
}

// adds the scope of the innermost enclosing namespace and any classes along the
// way
static void add_nmspace_scope(const struct midsema_Scope *scope,
                              struct midsema_ScopePVec *scopes)
{
    bool stop = scope->type == MIDSEMA_SCOPETYPE_NAMESPACE ||
                scope->type == MIDSEMA_SCOPETYPE_ROOT;
    bool add = stop || scope->type == MIDSEMA_SCOPETYPE_CLASS;

    if (add)
        add_scope(scopes, scope);

    if (!stop) {
        assert(scope->parent);
        add_nmspace_scope(scope->parent, scopes);
    }
}

static void add_super_classes(const struct midpar_Class *self,
                              struct midsema_ScopePVec *scopes)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        const struct midpar_Class *super = self->bases.arr[i];
        if (MIDPAR_GET_ERR(super))
            continue;

        const struct midsema_Scope *scope =
            midsema_deref_identptr(&super->ident)->class_info.def_scope;
        if (scope) {
            add_scope(scopes, scope);
            add_nmspace_scope(scope, scopes);
        }
        add_super_classes(super, scopes);
    }
}

static void get_assoc_scopes_class(const struct midpar_Expr *arg,
                                   struct midsema_ScopePVec *scopes)
{
    assert(midsema_typespec_is_named(arg->ret.spec));

    const struct midsema_Ident *ident = midsema_deref_identptr(&arg->ret.named);
    const struct midpar_Class *class_ = &ident->decl->class_;
    if (MIDPAR_GET_ERR(class_))
        return;

    const struct midsema_Scope *scope =
        midsema_deref_identptr(&class_->ident)->class_info.def_scope;
    if (scope) {
        add_scope(scopes, scope);
        add_nmspace_scope(scope, scopes);
    }
    add_super_classes(class_, scopes);
}

static void get_assoc_scopes(const struct midpar_ExprSpan *args,
                             struct midsema_ScopePVec *scopes)
{
    for (mid_isize i = 0; i < args->len; ++i) {
        if (args->arr[i]->ret.spec == MIDPAR_TYPESPEC_STRUCT ||
            args->arr[i]->ret.spec == MIDPAR_TYPESPEC_UNION)
            get_assoc_scopes_class(args->arr[i], scopes);
    }
}

static bool already_found_func(const struct midpar_FuncDeclPVec *found,
                               const struct midpar_FuncDecl *func)
{
    const struct midsema_Ident *func_ident = midpar_func_ident(func);

    for (mid_isize i = 0; i < found->len; ++i) {
        const struct midsema_Ident *found_ident =
            midpar_func_ident(found->arr[i]);
        if (func_ident == found_ident)
            return true;
    }

    return false;
}

static void find_funcs_in_scope(const char *name,
                                const struct midsema_Scope *scope,
                                struct midpar_FuncDeclPVec *funcs)
{
    if (!name)
        return;

    for (mid_isize i = 0; i < scope->idents.len; ++i) {
        auto ident = &scope->idents.arr[i];

        if (!ident->name)
            continue;
        if (strcmp(ident->name, name))
            continue;
        if (ident->type != MIDSEMA_IDENTTYPE_FUNC)
            continue;

        struct midpar_FuncDecl *cur = &ident->decl->func_decl;
        assert(cur);
        if (MIDPAR_GET_ERR(cur))
            continue;

        if (!already_found_func(funcs, cur))
            midgen_dynpush(funcs, cur);
    }
}

static bool func_is_op_overload(const struct midpar_FuncDecl *decl,
                                enum midpar_ExprType op)
{
    return decl->is_op_overload && decl->op_overload == op;
}

static void find_op_overloads_in_scope(enum midpar_ExprType op,
                                       const struct midsema_Scope *scope,
                                       struct midpar_FuncDeclPVec *funcs)
{
    for (mid_isize i = 0; i < scope->idents.len; ++i) {
        const struct midsema_Ident *ident = &scope->idents.arr[i];

        if (ident->type != MIDSEMA_IDENTTYPE_FUNC)
            continue;

        struct midpar_FuncDecl *func = &ident->decl->func_decl;
        if (MIDPAR_GET_ERR(func))
            continue;
        if (!func_is_op_overload(func, op))
            continue;

        if (!already_found_func(funcs, &ident->decl->func_decl))
            midgen_dynpush(funcs, func);
    }
}

struct midpar_FuncDeclPVec midsema_find_candidate_funcs(
    const char *name, const struct midpar_ExprSpan *args,
    const struct midsema_Scope *scope, bool is_qualified)
{
    struct midsema_ScopePVec scopes = {};
    if (is_qualified) {
        midgen_dynpush(&scopes, (struct midsema_Scope *)scope);
    } else {
        add_nmspace_scope(scope, &scopes);
        get_assoc_scopes(args, &scopes);
    }

    struct midpar_FuncDeclPVec funcs = {};
    for (mid_isize i = 0; i < scopes.len; ++i)
        find_funcs_in_scope(name, scopes.arr[i], &funcs);

    midgen_dyndeinit(&scopes);
    return funcs;
}

struct midpar_FuncDecl *midsema_find_func(const char *name,
                                          const struct midpar_ExprSpan *args,
                                          const struct midsema_Scope *scope,
                                          bool is_qualified,
                                          bool *out_ambiguous)
{
    if (out_ambiguous)
        *out_ambiguous = false;

    struct midpar_FuncDeclPVec funcs =
        midsema_find_candidate_funcs(name, args, scope, is_qualified);

    struct midpar_FuncDecl *ret = midsema_best_viable_func(
        args, scope, &funcs, nullptr, true, out_ambiguous);

    midgen_dyndeinit(&funcs);
    return ret;
}

struct midpar_FuncDeclPVec
midsema_find_candidate_methods(const char *name,
                               const struct midsema_Scope *scope)
{
    assert(scope->type == MIDSEMA_SCOPETYPE_CLASS);

    struct midpar_FuncDeclPVec funcs = {};
    find_funcs_in_scope(name, scope, &funcs);

    return funcs;
}

struct midpar_FuncDecl *
midsema_find_method(const char *name, const struct midpar_ExprSpan *args,
                    const struct midsema_Scope *scope,
                    const struct midpar_TypeDataQual *this_quals,
                    bool *out_ambiguous)
{
    if (out_ambiguous)
        *out_ambiguous = false;

    assert(this_quals);
    assert(scope->type == MIDSEMA_SCOPETYPE_CLASS);

    auto funcs = midsema_find_candidate_methods(name, scope);

    struct midpar_FuncDecl *ret = nullptr;
    if (funcs.len > 0)
        ret = midsema_best_viable_func(args, scope, &funcs, this_quals, true,
                                       out_ambiguous);

    midgen_dyndeinit(&funcs);
    return ret;
}

struct midpar_FuncDecl *
midsema_find_op_overload(enum midpar_ExprType op,
                         const struct midpar_ExprSpan *args,
                         const struct midsema_Scope *scope, bool *out_ambiguous)
{
    if (out_ambiguous)
        *out_ambiguous = false;

    struct midsema_ScopePVec scopes = {};
    add_nmspace_scope(scope, &scopes);
    get_assoc_scopes(args, &scopes);

    struct midpar_FuncDeclPVec funcs = {};
    for (mid_isize i = 0; i < scopes.len; ++i) {
        find_op_overloads_in_scope(op, scopes.arr[i], &funcs);
    }

    struct midpar_FuncDecl *ret = nullptr;
    if (funcs.len > 0)
        ret = midsema_best_viable_func(args, scope, &funcs, nullptr, true,
                                       out_ambiguous);

    midgen_dyndeinit(&funcs);
    midgen_dyndeinit(&scopes);
    return ret;
}

struct midpar_FuncDecl *midsema_find_call_overload(
    const struct midpar_Type *callee, const struct midpar_ExprSpan *args,
    const struct midsema_Scope *scope, bool *out_ambiguous)
{
    if (out_ambiguous)
        *out_ambiguous = false;

    if (!midsema_type_is_class(callee))
        return nullptr;

    const struct midpar_Class *class =
        &midsema_deref_identptr(&callee->named)->def->class_;
    if (!class)
        return nullptr;

    const struct midsema_Scope *class_scope =
        midsema_deref_identptr(&class->ident)->class_info.def_scope;

    struct midpar_FuncDeclPVec funcs = {};
    find_op_overloads_in_scope(MIDPAR_EXPRTYPE_FUNC_CALL, class_scope, &funcs);

    struct midpar_FuncDecl *ret = nullptr;
    if (funcs.len > 0) {
        ret = midsema_best_viable_func(
            args, scope, &funcs, &callee->dquals.arr[0], true, out_ambiguous);
    }

    midgen_dyndeinit(&funcs);
    return ret;
}

static bool param_has_default(const struct midpar_FuncDecl *func,
                              mid_isize param)
{
    return midpar_func_ident(func)->func_info.default_args[param] != nullptr;
}

static bool valid_this_arg(const struct midpar_FuncDecl *func,
                           const struct midpar_Expr *arg)
{
    assert(midsema_func_takes_implicit_this(func));

    if (arg->ret.spec != MIDPAR_TYPESPEC_STRUCT &&
        arg->ret.spec != MIDPAR_TYPESPEC_UNION)
        return false;
    if (midsema_n_indir(&arg->ret) > 0)
        return false;
    if (midsema_deref_identptr(&func->ret.named)->class_info.def_scope !=
        midpar_func_parent(func))
        return false;
    if (arg->ret.dquals.arr[0].is_const && !func->quals.is_const)
        return false;
    if (arg->ret.dquals.arr[0].is_volatile && !func->quals.is_volatile)
        return false;

    return true;
}

static bool func_n_params_viable(mid_isize n_args, bool implicit_this,
                                 const struct midpar_FuncDecl *func)
{
    mid_isize n_params = func->params.len;

    bool skip_first = !implicit_this && midsema_func_takes_implicit_this(func);
    if (skip_first)
        --n_args;

    if (n_params == n_args)
        return true;
    else if (func->variadic && n_params < n_args)
        return true;
    else if (n_params > n_args && param_has_default(func, n_args))
        return true;
    return false;
}

static enum midsema_TypeConvRank param_implicit_conv_rank(
    const struct midpar_Type *dest, const struct midpar_Expr *src,
    const struct midsema_Scope *scope, bool allow_user_defined_conv)
{
    enum midsema_TypeConvRank rank;
    if (midsema_type_is_ref(dest)) {
        rank = midsema_get_implicit_ref_bind_rank(dest, src, dest->lv_ref,
                                                  allow_user_defined_conv,
                                                  nullptr, scope, nullptr);
    } else {
        struct midpar_FuncDecl *conv;
        rank = midsema_get_implicit_conv_rank(
            dest, src, true, allow_user_defined_conv, &conv, scope, nullptr);

        if (midsema_type_is_class(dest) && conv && midsema_func_is_ctor(conv)) {
            assert(rank == MIDSEMA_TYPE_CONV_USER_DEFINED_CONVERSION);
            // can we construct from the temporary produced by the user provided
            // converting ctor?
            struct midpar_Type tmp = midsema_cvref_unqualify_type(dest);

            struct midpar_Class *class_ =
                &midsema_deref_identptr(&dest->named)->def->class_;
            if (!class_ || !midsema_class_can_copy_init_ex(
                               class_, &tmp, MIDPAR_EXPRVALUE_PRVALUE,
                               MIDPAR_GET_START(src), nullptr, scope, nullptr))
                rank = MIDSEMA_TYPE_CONV_FAILURE;

            midpar_type_deinit(&tmp);
        } else if (midsema_type_is_class(dest) && conv) {
            MID_CRASH("handling type cast overloads not implemented yet");
        }
    }

    return rank;
}

static bool should_ignore(const struct midpar_FuncDecl *func)
{
    if (MIDPAR_GET_ERR(func))
        return true;

    // deleted implicitly-declared move assignments are ignored
    if (MIDPAR_GET_IS_IMPLICIT(func) && func->quals.is_delete &&
        midsema_func_is_move_assign(func)) {
        return true;
    }

    return false;
}

bool midsema_is_func_viable(const struct midpar_ExprSpan *args,
                            const struct midsema_Scope *call_scope,
                            const struct midpar_FuncDecl *func,
                            const struct midpar_TypeDataQual *this_quals,
                            bool allow_user_defined_conv)
{
    if (should_ignore(func))
        return false;

    bool implicit_this = this_quals;

    if (!func_n_params_viable(args->len, implicit_this, func)) {
        return false;
    }

    if (!implicit_this && midsema_func_takes_implicit_this(func) &&
        !valid_this_arg(func, args->arr[0])) {
        return false;
    } else if (implicit_this) {
        if (!midsema_func_takes_implicit_this(func)) {
            return false;
        } else if ((this_quals->is_const && !func->quals.is_const) ||
                   (this_quals->is_volatile && !func->quals.is_volatile)) {
            return false;
        }
    }

    mid_isize n = MID_MIN(args->len, func->params.len);
    for (mid_isize param_i = 0; param_i < n; ++param_i) {
        // if this is passed and the function implicitly takes this we can skip
        // the first arg
        const struct midpar_Expr *cur_arg =
            !implicit_this && midsema_func_takes_implicit_this(func)
                ? args->arr[param_i + 1]
                : args->arr[param_i];

        const struct midpar_Type *param =
            &func->params.arr[param_i]->insts.arr[0]->type;

        if (param_implicit_conv_rank(param, cur_arg, call_scope,
                                     allow_user_defined_conv) ==
            MIDSEMA_TYPE_CONV_FAILURE) {
            return false;
        }
    }

    return true;
}

struct midpar_FuncDeclPVec midsema_viable_funcs(
    const struct midpar_ExprSpan *args, const struct midsema_Scope *call_scope,
    const struct midpar_FuncDeclPVec *funcs,
    const struct midpar_TypeDataQual *this_quals, bool allow_user_defined_conv)
{
    struct midpar_FuncDeclPVec ret = {};

    for (mid_isize i = 0; i < funcs->len; ++i) {
        auto func = funcs->arr[i];
        if (midsema_is_func_viable(args, call_scope, func, this_quals,
                                   allow_user_defined_conv))
            midgen_dynpush(&ret, func);
    }

    return ret;
}

int midsema_cmp_viable_funcs(const struct midpar_FuncDecl *lhs,
                             const struct midpar_FuncDecl *rhs,
                             const struct midpar_ExprSpan *args,
                             const struct midsema_Scope *call_scope,
                             bool allow_user_defined_conv)
{
    bool rhs_has_better = false;
    bool lhs_has_better = false;
    for (mid_isize i = 0; i < args->len; ++i) {
        // keep in mind that variadic params have the lowest conversion rank
        bool in_lhs_variadic = i >= lhs->params.len;
        bool in_rhs_variadic = i >= rhs->params.len;
        if (in_lhs_variadic && in_rhs_variadic) {
            break;
        } else if (in_rhs_variadic) {
            lhs_has_better = true;
            continue;
        } else if (in_lhs_variadic) {
            rhs_has_better = true;
            continue;
        }

        const struct midpar_Expr *arg = args->arr[i];
        const struct midpar_VarDeclInst *lhs_param =
            lhs->params.arr[i]->insts.arr[0];
        const struct midpar_VarDeclInst *rhs_param =
            rhs->params.arr[i]->insts.arr[0];

        enum midsema_TypeConvRank lhs_rank = param_implicit_conv_rank(
            &lhs_param->type, arg, call_scope, allow_user_defined_conv);
        enum midsema_TypeConvRank rhs_rank = param_implicit_conv_rank(
            &rhs_param->type, arg, call_scope, allow_user_defined_conv);

        if (lhs_rank < rhs_rank)
            rhs_has_better = true;
        else if (lhs_rank > rhs_rank)
            lhs_has_better = true;
    }

    if (lhs_has_better == rhs_has_better)
        return 0;
    else if (lhs_has_better)
        return 1;
    else
        return -1;
}

struct CmpViableFuncsInfo {
    const struct midsema_Scope *call_scope;
    const struct midpar_ExprSpan *args;
    bool allow_user_defined_conv;
};

static int compare_viable_funcs(const void *lhs_raw, const void *rhs_raw,
                                const void *info_raw)
{
    auto lhs = *(const struct midpar_FuncDecl **)lhs_raw;
    auto rhs = *(const struct midpar_FuncDecl **)rhs_raw;
    const struct CmpViableFuncsInfo *info = info_raw;

    return midsema_cmp_viable_funcs(lhs, rhs, info->args, info->call_scope,
                                    info->allow_user_defined_conv);
}

struct midpar_FuncDecl *
midsema_best_viable_func(const struct midpar_ExprSpan *args,
                         const struct midsema_Scope *call_scope,
                         const struct midpar_FuncDeclPVec *funcs,
                         const struct midpar_TypeDataQual *this_quals,
                         bool allow_user_defined_conv, bool *out_ambiguous)
{
    if (out_ambiguous)
        *out_ambiguous = false;

    if (funcs->len == 0)
        return nullptr;

    struct midpar_FuncDeclPVec viable = midsema_viable_funcs(
        args, call_scope, funcs, this_quals, allow_user_defined_conv);
    if (viable.len == 0)
        return nullptr;

    struct CmpViableFuncsInfo info = {.call_scope = call_scope,
                                      .args = args,
                                      .allow_user_defined_conv =
                                          allow_user_defined_conv};

    mid_qsort(viable.arr, viable.len, sizeof(*viable.arr), compare_viable_funcs,
              &info);

    if (viable.len > 1 && out_ambiguous) {
        *out_ambiguous =
            compare_viable_funcs(&viable.arr[viable.len - 1],
                                 &viable.arr[viable.len - 2], &info) == 0;
    }

    auto ret = viable.arr[viable.len - 1];
    midgen_dyndeinit(&viable);
    return ret;
}
