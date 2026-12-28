#include "sema/expr_eval.h"
#include "apfloat.h"
#include "apint.h"
#include "cmd.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "literal.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/ast.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/func_decl.h"
#include "parser/return.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/class.h"
#include "sema/class_lit.h"
#include "sema/expr.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/init_kind.h"
#include "sema/scope.h"
#include "sema/type.h"
#include "sema/type_conv.h"
#include "sema/var.h"
#include <stdint.h>
#include <string.h>

struct FuncArgVal {
    struct midlit_Value val;
    const char *param; // name of the parameter the value is assigned to
};
midgen_dynarray_struct_named(FuncArgValVec, struct FuncArgVal);

// deinit_queue     - a deinit queue is used to extend the life time of
//                    temporaries until the end of the expression.
// f_args           - if the expr is inside of a func call we're evaluating,
//                    then this holds the relevant func arguments; otherwise
//                    this parameter is NULL.
// failed           - must be non-NULL. set to false on failure, unmodified on
//                    success.
// recursion_depth  - amount of constexpr func calls deep we are.
// steps            - amount of constexpr steps that have been evaluated.
static struct midlit_Value eval_expr(const struct midpar_Expr *expr,
                                     const struct midsema_Scope *scope,
                                     struct midlit_ValueVec *deinit_queue,
                                     const struct FuncArgValVec *f_args,
                                     bool *failed, int recursion_depth,
                                     int32_t *steps);

// this                         - optional, if provided it will be passed as the
//                                implicit "this" parameter to the function
static struct midlit_Value eval_call_to_func(
    const struct midpar_FuncDecl *func, struct midlit_Value *this,
    const struct midpar_ExprSpan *args, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, const struct FuncArgValVec *f_args,
    bool *failed, int recursion_depth, int32_t *steps);

static struct midlit_Value eval_ctor_call(const struct midpar_FuncDecl *ctor,
                                          const struct FuncArgValVec *args,
                                          struct midlit_ValueVec *deinit_queue,
                                          bool *failed, int recursion_depth,
                                          int32_t *steps);

static void handle_refs_ex(struct midlit_Value *val, bool expects_ref,
                           bool preserve_ref,
                           struct midlit_ValueVec *deinit_queue)
{
    if (expects_ref) {
        if (val->raw_kind != MIDLIT_VALUE_REF)
            *val = midlit_create_strong_ref(val);
    } else if (!preserve_ref && val->raw_kind == MIDLIT_VALUE_REF) {
        midgen_dynpush(deinit_queue, *val);
        *val = midlit_copy_value(val);
    }
}

// automatically wraps val in a reference if target is a reference, and
// unwraps any references around val if target isnt a reference.
static void handle_refs(struct midlit_Value *val,
                        const struct midpar_Type *target,
                        struct midlit_ValueVec *deinit_queue)
{
    handle_refs_ex(val, midsema_type_is_ref(target), false, deinit_queue);
}

static struct FuncArgValVec get_func_arg_vals(
    const struct midpar_FuncDecl *func, const struct midpar_ExprSpan *args,
    const struct midsema_Scope *scope, struct midlit_ValueVec *deinit_queue,
    const struct FuncArgValVec *f_args, bool *failed, int recursion_depth,
    int32_t *steps)
{
    assert(args->len <= func->params.len);

    struct FuncArgValVec arg_vals = {};
    midgen_dynreserve(&arg_vals, func->params.len);

    for (int i = 0; i < args->len; ++i) {
        const struct midpar_VarDeclInst *param =
            func->params.arr[i]->insts.arr[0];

        struct FuncArgVal arg_val;
        arg_val.param = param->name;
        arg_val.val = eval_expr(args->arr[i], scope, deinit_queue, f_args,
                                failed, recursion_depth, steps);
        if (*failed)
            goto failure;

        midgen_dynpush(&arg_vals, arg_val);
    }

    // apply default arguments
    for (int i = args->len; i < func->params.len; ++i) {
        const struct midpar_VarDeclInst *param =
            func->params.arr[i]->insts.arr[0];
        const struct midpar_VarDeclInst *def_arg =
            midpar_func_ident(func)->func_info.default_args[i];
        assert(def_arg);

        struct FuncArgVal arg_val;
        arg_val.param = param->name;
        *failed = midsema_var_initialize(def_arg, &arg_val.val);
        if (*failed)
            goto failure;

        midgen_dynpush(&arg_vals, arg_val);
    }

    return arg_vals;

failure:
    for (mid_isize i = 0; i < arg_vals.len; ++i)
        midgen_dynpush(deinit_queue, arg_vals.arr[i].val);
    midgen_dyndeinit(&arg_vals);
    return (struct FuncArgValVec){};
}

static struct FuncArgVal create_this_arg(struct midlit_Value *this)
{
    return (struct FuncArgVal){.val = midlit_ref_val(this), .param = "this"};
}

static struct midpar_Return *
find_constexpr_func_ret(const struct midpar_FuncDecl *func)
{
    for (mid_isize i = 0; i < func->nodes.len; ++i) {
        struct midpar_ASTNode *node = func->nodes.arr[i];
        if (node->type == MIDPAR_ASTNODETYPE_RETURN)
            return &node->ret;
    }

    return nullptr;
}

static struct midlit_Value
eval_regular_func_call(const struct midpar_FuncDecl *func,
                       const struct FuncArgValVec *args,
                       struct midlit_ValueVec *deinit_queue, bool *failed,
                       int recursion_depth, int32_t *steps)
{
    if (MIDPAR_GET_ERR(func)) {
        *failed = true;
        return (struct midlit_Value){};
    }

    if (recursion_depth >= midcmd_get_args()->max_constexpr_recursion) {
        *failed = true;
        return (struct midlit_Value){};
    }

    const struct midpar_Return *ret_stmt = find_constexpr_func_ret(func);
    if (!ret_stmt) {
        *failed = true;
        return (struct midlit_Value){};
    }

    if (!ret_stmt->expr)
        return (struct midlit_Value){};

    struct midlit_Value val =
        eval_expr(ret_stmt->expr, midpar_func_ident(func)->func_info.def_scope,
                  deinit_queue, args, failed, recursion_depth + 1, steps);
    if (*failed)
        return (struct midlit_Value){};

    handle_refs(&val, &func->ret, deinit_queue);
    return val;
}

static struct midlit_Value smart_copy_value(
    const struct midlit_Value *src, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, bool *failed, int recursion_depth,
    int32_t *steps);

static struct midlit_Value smart_copy_class(
    const struct midlit_Value *src, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, bool *failed, int recursion_depth,
    int32_t *steps)
{
    const struct midpar_Class *class =
        &midsema_deref_identptr(&src_type->named)->def->class_;
    if (!class) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midpar_FuncDecl *ctor;
    if (!midsema_class_can_copy_init_ex(class, src_type, src_val_cat, nullptr,
                                        &ctor, scope, nullptr)) {
        *failed = true;
        return (struct midlit_Value){};
    }

    const struct midpar_VarDeclInst *ctor_param =
        ctor->params.arr[0]->insts.arr[0];
    const struct midpar_Type *ctor_ptype = &ctor_param->type;

    enum midsema_TypeConvRank rank;
    if (midsema_type_is_ref(ctor_ptype)) {
        rank = midsema_get_implicit_ref_bind_rank_ex(
            ctor_ptype, src_type, src_val_cat, nullptr, ctor_ptype->lv_ref,
            false, nullptr, scope, nullptr);
    } else {
        rank = midsema_get_implicit_conv_rank_ex(
            ctor_ptype, src_type, src_val_cat, nullptr, true, false, nullptr,
            scope, nullptr);
    }

    struct FuncArgVal arg = {.param = ctor_param->name};

    if (rank == MIDSEMA_TYPE_CONV_FAILURE) {
        *failed = true;
        return (struct midlit_Value){};
    } else if (rank < MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH) {
        arg.val = midlit_copy_value(src);
        midlit_convert_value(&arg.val, ctor_ptype);
    } else {
        arg.val = midlit_create_weak_ref(src);
    }

    struct midlit_Value val =
        eval_ctor_call(ctor, &(struct FuncArgValVec){.arr = &arg, .len = 1},
                       deinit_queue, failed, recursion_depth, steps);

    midgen_dynpush(deinit_queue, arg.val);
    return val;
}

static struct midlit_Value smart_copy_array(
    const struct midlit_Value *src, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, bool *failed, int recursion_depth,
    int32_t *steps)
{
    const struct midlit_Array *src_arr = &midlit_v(src)->arr;

    if (*steps + src_arr->len >=
        (uint_least64_t)midcmd_get_args()->max_constexpr_steps) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midlit_Value dest = {.raw_kind = MIDLIT_VALUE_ARRAY};
    struct midlit_Array *dest_arr = &dest.raw_v.arr;
    dest_arr->len = src_arr->len;
    dest_arr->elems = mid_calloc(dest_arr->len, sizeof(*dest_arr->elems));

    for (uint_least64_t i = 0; i < src_arr->len; ++i) {
        dest_arr->elems[i] = smart_copy_value(
            &src_arr->elems[i], &src_type->array->elem, src_val_cat, scope,
            deinit_queue, failed, recursion_depth, steps);
        if (*failed)
            goto failure;

        dest_arr->elems[i].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
        dest_arr->elems[i].raw_info.arr = midlit_get_arr_info(dest_arr);
    }

    return dest;

failure:
    midlit_value_deinit(&dest);
    return (struct midlit_Value){};
}

static struct midlit_Value smart_copy_value(
    const struct midlit_Value *src, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, bool *failed, int recursion_depth,
    int32_t *steps)
{
    if (*steps >= midcmd_get_args()->max_constexpr_steps) {
        *failed = true;
        return (struct midlit_Value){};
    }
    ++*steps;

    if (midsema_type_is_array(src_type))
        return smart_copy_array(src, src_type, src_val_cat, scope, deinit_queue,
                                failed, recursion_depth, steps);
    else if (midsema_type_is_class(src_type))
        return smart_copy_class(src, src_type, src_val_cat, scope, deinit_queue,
                                failed, recursion_depth, steps);
    else
        return midlit_copy_value(src);
}

static struct midlit_Value eval_array_copy(const struct midpar_Expr *src,
                                           const struct FuncArgValVec *f_args,
                                           const struct midsema_Scope *scope,
                                           struct midlit_ValueVec *deinit_queue,
                                           bool *failed, int recursion_depth,
                                           int32_t *steps)
{
    if (!midsema_type_is_array(&src->ret)) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midlit_Value arr = eval_expr(src, scope, deinit_queue, f_args,
                                        failed, recursion_depth, steps);
    if (*failed)
        return (struct midlit_Value){};

    struct midlit_Value val =
        smart_copy_array(&arr, &src->ret, src->valtype, scope, deinit_queue,
                         failed, recursion_depth, steps);

    midgen_dynpush(deinit_queue, arr);
    return val;
}

static struct midlit_Value
eval_ctor_memb_init(const struct midpar_CtorMemberInit *init,
                    const struct FuncArgValVec *f_args,
                    const struct midsema_Scope *scope,
                    struct midlit_ValueVec *deinit_queue, bool *failed,
                    int recursion_depth, int32_t *steps)
{
    if (!init->field) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midlit_Value val = {};
    if (init->ctor) {
        val = eval_call_to_func(
            init->ctor, nullptr, &MIDPAR_EXPRSPAN(init->args), scope,
            deinit_queue, f_args, failed, recursion_depth + 1, steps);
    } else if (init->init_kind == MIDSEMA_INIT_ARRAY_INIT) {
        if (init->args.len != 1) {
            *failed = true;
        } else {
            val = eval_array_copy(init->args.arr[0], f_args, scope,
                                  deinit_queue, failed, recursion_depth, steps);
        }
    } else if (init->args.len == 0) {
        *failed = !midsema_type_constexpr_value_init(&init->field->type, &val);
    } else if (init->args.len == 1) {
        val = eval_expr(init->args.arr[0], scope, deinit_queue, f_args, failed,
                        recursion_depth, steps);
    } else {
        *failed = true;
    }

    if (*failed)
        return (struct midlit_Value){};

    handle_refs(&val, &init->field->type, deinit_queue);
    return val;
}

struct midlit_Value
midsema_eval_ctor_memb_init(const struct midpar_CtorMemberInit *init,
                            const struct midsema_Scope *scope, bool *failed)
{
    *failed = false;

    struct midlit_ValueVec deinit_queue = {};

    int32_t steps = 0;
    struct midlit_Value val = eval_ctor_memb_init(
        init, nullptr, scope, &deinit_queue, failed, 0, &steps);

    midgen_dyndeinit(&deinit_queue, midlit_value_deinit);
    return val;
}

static const struct midpar_CtorMemberInit *
get_ctor_memb_init(const struct midpar_CtorMemberInitPVec *inits,
                   const struct midpar_VarDeclInst *field)
{
    for (mid_isize i = 0; i < inits->len; ++i) {
        if (inits->arr[i]->field == field)
            return inits->arr[i];
    }

    return nullptr;
}

static struct midlit_Value eval_struct_ctor_call(
    struct midpar_Class *struct_, const struct midpar_FuncDecl *ctor,
    const struct FuncArgValVec *args, struct midlit_ValueVec *deinit_queue,
    bool *failed, int recursion_depth, int32_t *steps)
{
    ++recursion_depth;

    struct midlit_Value val = {.raw_kind = MIDLIT_VALUE_STRUCT,
                               .raw_v.struct_ =
                                   midsema_alloc_struct_lit(struct_)};

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(struct_);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midlit_Value *field = &val.raw_v.struct_.dfields[i];

        const struct midpar_CtorMemberInit *memb_init =
            get_ctor_memb_init(&ctor->memb_inits, dfields.arr[i]);

        if (!memb_init) {
            *failed = midsema_class_field_default_value(
                struct_, dfields.arr[i]->name, field);
        } else {
            *field = eval_ctor_memb_init(
                memb_init, args, midpar_func_ident(ctor)->func_info.def_scope,
                deinit_queue, failed, recursion_depth, steps);
        }

        if (*failed)
            goto failure;

        field->raw_info_kind = MIDLIT_VALUE_INFO_STRUCT;
        field->raw_info.struct_ = midlit_get_struct_info(&val.raw_v.struct_);
    }

    midgen_dyndeinit(&dfields);
    return val;

failure:
    midgen_dyndeinit(&dfields);
    midlit_value_deinit(&val);
    return (struct midlit_Value){};
}

/*
static struct midlit_Value eval_union_ctor_call(
    struct midpar_Class *union_, const struct midpar_FuncDecl *func,
    const struct FuncArgValVec *args, struct midlit_ValueVec *deinit_queue,
    bool *failed, int recursion_depth, int32_t *steps)
{
    struct midlit_Value val = {
        .raw_kind = MIDLIT_VALUE_UNION,
        .raw_v.union_.is_rtval = true,
        .raw_v.union_.class_ = union_,
    };

    for (mid_isize i = 0; i < );
}
*/

static struct midlit_Value eval_ctor_call(const struct midpar_FuncDecl *ctor,
                                          const struct FuncArgValVec *args,
                                          struct midlit_ValueVec *deinit_queue,
                                          bool *failed, int recursion_depth,
                                          int32_t *steps)
{
    if (MIDPAR_GET_ERR(ctor) ||
        midpar_func_parent(ctor)->type != MIDSEMA_SCOPETYPE_CLASS) {
        *failed = true;
        return (struct midlit_Value){};
    }

    if (recursion_depth >= midcmd_get_args()->max_constexpr_recursion) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midpar_Class *class_ = midsema_get_method_class(ctor);
    if (class_->type == MIDPAR_CLASSTYPE_UNION)
        MID_CRASH("evaluating union ctor calls not implemented yet");
    else
        return eval_struct_ctor_call(class_, ctor, args, deinit_queue, failed,
                                     recursion_depth, steps);
}

static struct midlit_Value eval_call_to_func(
    const struct midpar_FuncDecl *func, struct midlit_Value *this,
    const struct midpar_ExprSpan *args, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, const struct FuncArgValVec *f_args,
    bool *failed, int recursion_depth, int32_t *steps)
{
    func = midsema_get_func_definition(func);
    if (!func || !func->quals.is_constexpr || func->quals.is_delete ||
        MIDPAR_GET_ERR(func)) {
        *failed = true;
        return (struct midlit_Value){};
    }

    if (recursion_depth >= midcmd_get_args()->max_constexpr_recursion) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct FuncArgValVec arg_vals =
        get_func_arg_vals(func, args, scope, deinit_queue, f_args, failed,
                          recursion_depth, steps);
    if (*failed)
        return (struct midlit_Value){};

    if (this)
        midgen_dynpush(&arg_vals, create_this_arg(this));

    struct midlit_Value res;
    if (midsema_func_is_ctor(func)) {
        res = eval_ctor_call(func, &arg_vals, deinit_queue, failed,
                             recursion_depth, steps);
    } else {
        res = eval_regular_func_call(func, &arg_vals, deinit_queue, failed,
                                     recursion_depth, steps);
    }

    for (int i = 0; i < arg_vals.len; ++i)
        midgen_dynpush(deinit_queue, arg_vals.arr[i].val);
    midgen_dyndeinit(&arg_vals);

    return res;
}

struct midlit_Value
midsema_eval_call_to_func(const struct midpar_FuncDecl *func,
                          const struct midpar_ExprSpan *args,
                          const struct midsema_Scope *scope, bool *failed)
{
    *failed = false;

    struct midlit_ValueVec deinit_queue = {};

    int32_t steps = 0;
    struct midlit_Value val = eval_call_to_func(
        func, nullptr, args, scope, &deinit_queue, nullptr, failed, 0, &steps);

    midgen_dyndeinit(&deinit_queue, midlit_value_deinit);
    return val;
}

// returns a ptr to the subscripted element
static struct midlit_Value eval_subscr_ref(const struct midlit_Value *lhs,
                                           const struct midlit_Value *rhs,
                                           bool *failed)
{
    bool lhs_int = midlit_kind(lhs) == MIDLIT_VALUE_SIGNED_INT ||
                   midlit_kind(lhs) == MIDLIT_VALUE_UNSIGNED_INT;
    const struct midlit_Value *arr = lhs_int ? rhs : lhs;
    const struct midlit_Value *idx = lhs_int ? lhs : rhs;

    assert(midlit_kind(idx) == MIDLIT_VALUE_SIGNED_INT ||
           midlit_kind(idx) == MIDLIT_VALUE_UNSIGNED_INT);
    assert(midlit_kind(arr) == MIDLIT_VALUE_PTR ||
           midlit_kind(arr) == MIDLIT_VALUE_ARRAY ||
           midlit_kind(arr) == MIDLIT_VALUE_STR);

    if (midlit_kind(arr) == MIDLIT_VALUE_PTR) {
        struct midlit_Value elem_ptr = midlit_copy_value(arr);
        if (!midlit_inc_ptr(&midlit_v(&elem_ptr)->ptr,
                            midint_to_sint(&midlit_v(idx)->i))) {
            *failed = true;
            midlit_value_deinit(&elem_ptr);
            return (struct midlit_Value){};
        }

        return elem_ptr;
    } else if (midlit_kind(arr) == MIDLIT_VALUE_STR) {
        struct midlit_Value ptr = midlit_ref_val(&midlit_v(arr)->str.nums[0]);
        return eval_subscr_ref(&ptr, rhs, failed);
    } else {
        struct midlit_Value ptr = midlit_ref_val(&midlit_v(arr)->arr.elems[0]);
        return eval_subscr_ref(&ptr, rhs, failed);
    }
}

static struct midlit_Value eval_subscr(const struct midlit_Value *lhs,
                                       const struct midlit_Value *rhs,
                                       struct midlit_ValueVec *deinit_queue,
                                       bool *failed)
{
    struct midlit_Value elem_ptr = eval_subscr_ref(lhs, rhs, failed);
    if (*failed || midlit_ptr_is_null(&midlit_v(&elem_ptr)->ptr) ||
        midlit_v(&elem_ptr)->ptr.past_end) {
        *failed = true;
        return (struct midlit_Value){};
    }

    midgen_dynpush(deinit_queue, elem_ptr);
    return midlit_copy_value(midlit_deref_ptr(&midlit_v(&elem_ptr)->ptr));
}

// "this" as in the implicit parameter in nonstatic methods
static struct midlit_Value *
get_this_value_raw(const struct FuncArgValVec *f_args, bool *failed)
{
    // an f_arg with the name "this" holds the current this value

    if (!f_args) {
        *failed = true;
        return nullptr;
    }

    for (mid_isize i = 0; i < f_args->len; ++i) {
        if (!strcmp("this", f_args->arr[i].param))
            return &f_args->arr[i].val;
    }

    *failed = true;
    return nullptr;
}

static struct midlit_Value get_this_value(const struct FuncArgValVec *f_args,
                                          bool *failed)
{
    struct midlit_Value *raw = get_this_value_raw(f_args, failed);
    if (*failed)
        return (struct midlit_Value){};

    return midlit_create_weak_ref(raw);
}

static struct midlit_Value *
get_ident_value_raw(const struct midpar_Expr *expr,
                    const struct midsema_Scope *scope,
                    const struct FuncArgValVec *f_args, bool *failed)
{
    if (f_args) {
        for (int i = 0; i < f_args->len; ++i) {
            if (!strcmp(expr->info.ident, f_args->arr[i].param))
                return &f_args->arr[i].val;
        }
    }

    auto ident = midsema_find_ident(scope, expr->info.ident);
    if (!ident) {
        *failed = true;
        return nullptr;
    }

    // TODO: add support for constexpr function ptrs
    if (ident->type == MIDSEMA_IDENTTYPE_FUNC) {
        *failed = true;
        return nullptr;
    }

    assert(ident->type == MIDSEMA_IDENTTYPE_VAR);
    const struct midpar_VarDeclInst *inst = &ident->decl->var_inst;
    if (inst->constexpr_val)
        return inst->constexpr_val;

    *failed = true;
    return nullptr;
}

static struct midlit_Value get_ident_value(const struct midpar_Expr *expr,
                                           const struct midsema_Scope *scope,
                                           const struct FuncArgValVec *f_args,
                                           bool *failed)
{
    struct midlit_Value *raw = get_ident_value_raw(expr, scope, f_args, failed);
    if (*failed)
        return (struct midlit_Value){};

    return midlit_create_weak_ref(raw);
}

static struct midlit_Value create_nullptr_val()
{
    return (struct midlit_Value){.raw_kind = MIDLIT_VALUE_PTR,
                                 .raw_v.ptr = midlit_null_ptr()};
}

static struct midlit_Value
eval_special_memb_func_param_field(const struct midpar_Expr *expr,
                                   const struct FuncArgValVec *f_args,
                                   bool *failed)
{
    if (!f_args) {
        *failed = true;
        return (struct midlit_Value){};
    }
    assert(f_args->len == 1);

    const struct midlit_Value *param = &f_args->arr[0].val;
    const struct midpar_VarDeclInst *field = &expr->node->var_inst;
    const struct midpar_Class *parent = &expr->info.extra_node->class_;
    mid_isize field_idx =
        midsema_class_nonstatic_dfield_idx(parent, field->name);

    if (midlit_kind(param) == MIDLIT_VALUE_STRUCT) {
        const struct midsema_StructLit *struct_ = &midlit_v(param)->struct_;
        return midlit_create_weak_ref(&struct_->dfields[field_idx]);
    } else {
        // MIDPAR_EXPRTYPE_SPECIAL_MEMB_FUNC_PARAM_FIELD shouldnt ever refer to
        // the field of a union
        *failed = true;
        return (struct midlit_Value){};
    }
}

static struct midlit_Value eval_leaf(const struct midpar_Expr *expr,
                                     const struct midsema_Scope *scope,
                                     const struct FuncArgValVec *f_args,
                                     bool *failed)
{
    // FIXME: strlits should be referenced not copied cuz they're lvalues.

    if (expr->type == MIDPAR_EXPRTYPE_NULLPTR_LIT) {
        return create_nullptr_val();
    } else if (expr->type == MIDPAR_EXPRTYPE_SPECIAL_MEMB_FUNC_PARAM_FIELD) {
        return eval_special_memb_func_param_field(expr, f_args, failed);
    } else if (midsema_is_numlit(expr->type)) {
        return midlit_copy_value(&expr->info.val);
    } else if (midsema_is_strlit(expr->type)) {
        return midlit_create_weak_ref(&expr->info.val);
    } else if (expr->type == MIDPAR_EXPRTYPE_IDENTIFIER) {
        return get_ident_value(expr, scope, f_args, failed);
    } else if (expr->type == MIDPAR_EXPRTYPE_THIS) {
        return get_this_value(f_args, failed);
    }

    *failed = true;
    return (struct midlit_Value){};
}

static struct midlit_Value *eval_expr_ref(const struct midpar_Expr *expr,
                                          const struct midsema_Scope *scope,
                                          struct midlit_ValueVec *deinit_queue,
                                          const struct FuncArgValVec *f_args,
                                          bool *failed, int recursion_depth,
                                          int32_t *steps);

static struct midlit_Value *eval_memb_sel_raw(const struct midpar_Expr *expr,
                                              const struct midlit_Value *lhs,
                                              bool *failed)
{
    // are we getting the member of a struct or a union
    bool is_struct = expr->info.bin.lhs->ret.spec == MIDPAR_TYPESPEC_STRUCT;

    if (midlit_kind(lhs) == MIDLIT_VALUE_PTR)
        lhs = midlit_deref_ptr(&midlit_v(lhs)->ptr);

    const char *field_name = expr->info.bin.rhs->info.ident;

    if (is_struct) {
        struct midlit_Value *field =
            midsema_struct_lit_get_field(&midlit_v(lhs)->struct_, field_name);
        assert(field);
        return field;
    } else if (midlit_v(lhs)->union_.is_rtval) {
        mid_isize idx = midsema_class_nonstatic_dfield_idx(
            midlit_v(lhs)->union_.class_, field_name);

        return &midlit_v(lhs)->union_.info.rt.dfields[idx];
    } else {
        if (strcmp(field_name,
                   midlit_v(lhs)->union_.info.ct.active_field->name)) {
            *failed = true;
            return nullptr;
        }

        return midlit_v(lhs)->union_.info.ct.val;
    }

    /*
    else {
        if (midlit_v(lhs)->union_.active_field &&
            strcmp(field_name, midlit_v(lhs)->union_.active_field->name)) {
            *failed = true;
            return nullptr;
        }

        return midlit_v(lhs)->union_.val;
    }
    */
}

static struct midlit_Value eval_memb_sel(const struct midpar_Expr *expr,
                                         const struct midlit_Value *lhs,
                                         bool *failed)
{
    struct midlit_Value *val = eval_memb_sel_raw(expr, lhs, failed);
    if (*failed)
        return (struct midlit_Value){};

    return midlit_create_weak_ref(val);
}

static struct midlit_Value *ref_eval_memb_sel(
    const struct midpar_Expr *expr, const struct midsema_Scope *scope,
    const struct FuncArgValVec *f_args, struct midlit_ValueVec *deinit_queue,
    bool *failed, int recursion_depth, int32_t *steps)
{
    const struct midpar_Expr *lhs_expr = expr->info.bin.lhs;

    // if we're getting the member of a value with a scope greater than this
    // expression we need to make sure we're getting a pointer straight to
    // the original value's field, rather than a local copy which will go out
    // of scope once the expression has ended and give us an invalid pointer.
    bool ref_failed = false;
    struct midlit_Value *lhs_ref =
        eval_expr_ref(lhs_expr, scope, deinit_queue, f_args, &ref_failed,
                      recursion_depth, steps);
    if (!ref_failed)
        return eval_memb_sel_raw(expr, lhs_ref, failed);

    struct midlit_Value lhs = eval_expr(lhs_expr, scope, deinit_queue, f_args,
                                        failed, recursion_depth, steps);
    if (*failed)
        return nullptr;

    struct midlit_Value *memb = eval_memb_sel_raw(expr, &lhs, failed);

    midgen_dynpush(deinit_queue, lhs);
    return memb;
}

static struct midlit_Value *ref_eval_subscr(
    const struct midpar_Expr *expr, const struct midsema_Scope *scope,
    const struct FuncArgValVec *f_args, struct midlit_ValueVec *deinit_queue,
    bool *failed, int recursion_depth, int32_t *steps)
{
    struct midlit_Value lhs = eval_expr(expr->info.bin.lhs, scope, deinit_queue,
                                        f_args, failed, recursion_depth, steps);
    if (*failed)
        return nullptr;

    struct midlit_Value rhs = eval_expr(expr->info.bin.rhs, scope, deinit_queue,
                                        f_args, failed, recursion_depth, steps);
    if (*failed) {
        midlit_value_deinit(&lhs);
        return nullptr;
    }

    struct midlit_Value res = eval_subscr_ref(&lhs, &rhs, failed);

    midgen_dynpush(deinit_queue, lhs);
    midgen_dynpush(deinit_queue, rhs);
    return midlit_deref_ptr(&midlit_v(&res)->ptr);
}

static struct midlit_Value *eval_expr_ref(const struct midpar_Expr *expr,
                                          const struct midsema_Scope *scope,
                                          struct midlit_ValueVec *deinit_queue,
                                          const struct FuncArgValVec *f_args,
                                          bool *failed, int recursion_depth,
                                          int32_t *steps)
{
    if (*steps >= midcmd_get_args()->max_constexpr_steps) {
        *failed = true;
        return nullptr;
    }
    ++*steps;

    if (expr->type == MIDPAR_EXPRTYPE_IDENTIFIER)
        return get_ident_value_raw(expr, scope, f_args, failed);
    else if (expr->type == MIDPAR_EXPRTYPE_THIS)
        return get_this_value_raw(f_args, failed);
    else if (midsema_is_memb_sel(expr->type))
        return ref_eval_memb_sel(expr, scope, f_args, deinit_queue, failed,
                                 recursion_depth, steps);
    else if (expr->type == MIDPAR_EXPRTYPE_ARRAY_SUBSCR)
        return ref_eval_subscr(expr, scope, f_args, deinit_queue, failed,
                               recursion_depth, steps);

    *failed = true;
    return nullptr;
}

static struct midlit_Value eval_ref_op(const struct midpar_Expr *expr,
                                       const struct midsema_Scope *scope,
                                       struct midlit_ValueVec *deinit_queue,
                                       const struct FuncArgValVec *f_args,
                                       bool *failed, int recursion_depth,
                                       int32_t *steps)
{
    const struct midpar_Expr *child = expr->info.child;

    struct midlit_Value *res = eval_expr_ref(child, scope, deinit_queue, f_args,
                                             failed, recursion_depth, steps);
    if (*failed)
        return (struct midlit_Value){};

    return midlit_ref_val(res);
}

static struct midlit_Value
eval_cast(const struct midpar_Type *dest, const struct midpar_Expr *src,
          enum midsema_TypeConvRank rank, const struct midsema_Scope *scope,
          struct midlit_ValueVec *deinit_queue,
          const struct FuncArgValVec *f_args,
          const struct midpar_FuncDecl *ctor, bool *failed, int recursion_depth,
          int32_t *steps)
{
    if (ctor) {
        return eval_call_to_func(
            ctor, nullptr,
            &(struct midpar_ExprSpan){.arr = (struct midpar_Expr **)&src,
                                      .len = 1},
            scope, deinit_queue, f_args, failed, recursion_depth, steps);
    }

    struct midlit_Value val = eval_expr(src, scope, deinit_queue, f_args,
                                        failed, recursion_depth, steps);
    if (*failed)
        return (struct midlit_Value){};

    if (rank != MIDSEMA_TYPE_CONV_REF_ALMOST_EXACT_MATCH)
        midlit_convert_value(&val, dest);
    return val;
}

static struct midlit_Value eval_unaryop_basic(
    const struct midpar_Expr *expr, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, const struct FuncArgValVec *f_args,
    bool *failed, int recursion_depth, int32_t *steps)
{
    const struct midpar_Expr *child = expr->info.child;

    struct midlit_Value res = {};
    if (expr->type != MIDPAR_EXPRTYPE_SIZEOF)
        res = eval_expr(child, scope, deinit_queue, f_args, failed,
                        recursion_depth, steps);
    if (*failed)
        return (struct midlit_Value){};

    if (res.is_rtval) {
        *failed = true;
        return (struct midlit_Value){};
    }

    // make sure we dont modify a reference
    if (res.raw_kind == MIDLIT_VALUE_REF)
        res = midlit_copy_value(&res);

    bool is_integral = midlit_kind(&res) == MIDLIT_VALUE_SIGNED_INT ||
                       midlit_kind(&res) == MIDLIT_VALUE_UNSIGNED_INT;

    switch (expr->type) {
    case MIDPAR_EXPRTYPE_BITWISE_NOT:
        assert(is_integral);
        midint_not(&res.raw_v.i);
        break;

    case MIDPAR_EXPRTYPE_LOGICAL_NOT:
        --res.raw_v.bool_;
        break;

    case MIDPAR_EXPRTYPE_UNARY_PLUS:
        break;

    case MIDPAR_EXPRTYPE_UNARY_MINUS:
        if (is_integral)
            midint_negate(&res.raw_v.i);
        else
            midflt_flip_sign(&res.raw_v.flt);
        break;

    case MIDPAR_EXPRTYPE_SIZEOF:
        res.raw_v.i = midsema_sizeof_type(&child->ret);
        res.raw_kind = MIDLIT_VALUE_UNSIGNED_INT;
        break;

    case MIDPAR_EXPRTYPE_REF: {
        midgen_dynpush(deinit_queue, res);
        res = midlit_ref_val(&res);
        break;
    }

    case MIDPAR_EXPRTYPE_DEREF: {
        struct midlit_Value *val = midlit_deref_ptr(&res.raw_v.ptr);
        if (!val) {
            *failed = true;
            midlit_value_deinit(&res);
            return (struct midlit_Value){};
        }
        midgen_dynpush(deinit_queue, res);
        res = midlit_copy_value(val);
        break;
    }

    default:
        MID_CRASH("constant folding expr type not supported");
    }

    return res;
}

static struct midlit_Value eval_unaryop(const struct midpar_Expr *expr,
                                        const struct midsema_Scope *scope,
                                        struct midlit_ValueVec *deinit_queue,
                                        const struct FuncArgValVec *f_args,
                                        bool *failed, int recursion_depth,
                                        int32_t *steps)
{
    const struct midpar_Expr *child = expr->info.child;

    if (expr->type == MIDPAR_EXPRTYPE_REF)
        return eval_ref_op(expr, scope, deinit_queue, f_args, failed,
                           recursion_depth, steps);
    else if (midsema_is_cast(expr->type))
        return eval_cast(&expr->ret, child, expr->conv_rank, scope,
                         deinit_queue, f_args, &expr->node->func_decl, failed,
                         recursion_depth, steps);
    else
        return eval_unaryop_basic(expr, scope, deinit_queue, f_args, failed,
                                  recursion_depth, steps);
}

static struct midlit_Value ptr_to_val(struct midlit_Ptr *self)
{
    return (struct midlit_Value){.raw_v.ptr = *self,
                                 .raw_kind = MIDLIT_VALUE_PTR};
}

static struct midlit_Value
eval_arith_ptr_binop(const struct midpar_Expr *expr,
                     const struct midlit_Value *lhs,
                     const struct midlit_Value *rhs,
                     struct midlit_ValueVec *deinit_queue, bool *failed)
{
    const struct midlit_Value *ptr =
        midlit_kind(lhs) == MIDLIT_VALUE_PTR ? lhs : rhs;
    const struct midlit_Value *off =
        midlit_kind(lhs) == MIDLIT_VALUE_PTR ? rhs : lhs;

    assert(midlit_kind(off) == MIDLIT_VALUE_SIGNED_INT ||
           midlit_kind(off) == MIDLIT_VALUE_UNSIGNED_INT);

    struct midlit_Value res = {};
    if (expr->type != MIDPAR_EXPRTYPE_ARRAY_SUBSCR)
        res = midlit_copy_value(ptr);

    int_least64_t off_val = midlit_kind(off) == MIDLIT_VALUE_UNSIGNED_INT
                                ? midint_to_uint(&midlit_v(off)->i)
                                : midint_to_sint(&midlit_v(off)->i);

    switch (expr->type) {
    case MIDPAR_EXPRTYPE_ADD:
        if (!midlit_inc_ptr(&res.raw_v.ptr, off_val))
            *failed = true;
        break;

    case MIDPAR_EXPRTYPE_SUB:
        if (!midlit_dec_ptr(&res.raw_v.ptr, off_val))
            *failed = true;
        break;

    case MIDPAR_EXPRTYPE_ARRAY_SUBSCR: {
        struct midlit_Ptr tmp = midlit_copy_ptr(&midlit_v(ptr)->ptr);
        if (!midlit_inc_ptr(&tmp, off_val)) {
            *failed = true;
            break;
        }
        res = midlit_copy_value(midlit_deref_ptr(&tmp));
        midgen_dynpush(deinit_queue, ptr_to_val(&tmp));
        break;
    }

    default:
        MID_CRASH("expr type is not a valid binary ptr arithmetic operator");
    }

    if (*failed) {
        midlit_value_deinit(&res);
        return (struct midlit_Value){};
    }

    return res;
}

static struct midlit_Value
eval_arith_arr_binop(const struct midpar_Expr *expr,
                     const struct midlit_Value *lhs,
                     const struct midlit_Value *rhs,
                     struct midlit_ValueVec *deinit_queue, bool *failed)
{
    const struct midlit_Value *arr =
        midlit_kind(lhs) == MIDLIT_VALUE_ARRAY ? lhs : rhs;
    const struct midlit_Value *off =
        midlit_kind(lhs) == MIDLIT_VALUE_ARRAY ? rhs : lhs;

    struct midlit_Value ptr = midlit_ref_val(&midlit_v(arr)->arr.elems[0]);

    struct midlit_Value res =
        eval_arith_ptr_binop(expr, &ptr, off, deinit_queue, failed);

    midgen_dynpush(deinit_queue, ptr);
    return res;
}

static struct midlit_Value
eval_arith_str_binop(const struct midpar_Expr *expr,
                     const struct midlit_Value *lhs,
                     const struct midlit_Value *rhs,
                     struct midlit_ValueVec *deinit_queue, bool *failed)
{
    const struct midlit_Value *str =
        midlit_kind(lhs) == MIDLIT_VALUE_STR ? lhs : rhs;
    const struct midlit_Value *off =
        midlit_kind(lhs) == MIDLIT_VALUE_STR ? rhs : lhs;

    struct midlit_Value ptr = midlit_ref_val(&midlit_v(str)->str.nums[0]);

    struct midlit_Value res =
        eval_arith_ptr_binop(expr, &ptr, off, deinit_queue, failed);

    midgen_dynpush(deinit_queue, ptr);
    return res;
}

static bool binop_has_ptr_arg(const struct midlit_Value *lhs,
                              const struct midlit_Value *rhs)
{
    return midlit_kind(lhs) == MIDLIT_VALUE_PTR ||
           midlit_kind(rhs) == MIDLIT_VALUE_PTR;
}

static bool binop_has_arr_arg(const struct midlit_Value *lhs,
                              const struct midlit_Value *rhs)
{
    return midlit_kind(lhs) == MIDLIT_VALUE_ARRAY ||
           midlit_kind(rhs) == MIDLIT_VALUE_ARRAY;
}

static bool binop_has_str_arg(const struct midlit_Value *lhs,
                              const struct midlit_Value *rhs)
{
    return midlit_kind(lhs) == MIDLIT_VALUE_STR ||
           midlit_kind(rhs) == MIDLIT_VALUE_STR;
}

static bool binop_has_rtval_arg(const struct midlit_Value *lhs,
                                const struct midlit_Value *rhs)
{
    return lhs->is_rtval || rhs->is_rtval;
}

static struct midlit_Value eval_logical_binop(const struct midpar_Expr *expr,
                                              struct midlit_Value *lhs,
                                              struct midlit_Value *rhs,
                                              bool *failed)
{
    if (binop_has_rtval_arg(lhs, rhs)) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midlit_Value res = {.raw_kind = MIDLIT_VALUE_BOOL};

    switch (expr->type) {
    case MIDPAR_EXPRTYPE_LOGICAL_AND:
        res.raw_v.bool_ = midlit_v(lhs)->bool_ && midlit_v(rhs)->bool_;
        break;

    case MIDPAR_EXPRTYPE_LOGICAL_OR:
        res.raw_v.bool_ = midlit_v(lhs)->bool_ || midlit_v(rhs)->bool_;
        break;

    default:
        MID_CRASH("expr type is not a binary logical operator");
    }

    return res;
}

static struct midlit_Value eval_comp_binop(const struct midpar_Expr *expr,
                                           struct midlit_Value *lhs,
                                           struct midlit_Value *rhs,
                                           bool *failed)
{
    if (binop_has_rtval_arg(lhs, rhs)) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midlit_Value res = {.raw_kind = MIDLIT_VALUE_BOOL};

    int cmp;
    if (midlit_kind(lhs) == MIDLIT_VALUE_SIGNED_INT) {
        cmp = midint_signed_cmp(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
    } else if (midlit_kind(lhs) == MIDLIT_VALUE_UNSIGNED_INT) {
        cmp = midint_unsigned_cmp(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
    } else if (midlit_kind(lhs) == MIDLIT_VALUE_PTR) {
        *failed =
            midlit_cmp_ptrs(&midlit_v(lhs)->ptr, &midlit_v(rhs)->ptr, &cmp);
        if (*failed)
            return (struct midlit_Value){};
    }

    bool flt = midlit_kind(lhs) == MIDLIT_VALUE_FLOAT;

    switch (expr->type) {
    case MIDPAR_EXPRTYPE_LT:
        if (flt) {
            res.raw_v.bool_ =
                midflt_is_lt(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        } else {
            res.raw_v.bool_ = cmp < 0;
        }
        break;

    case MIDPAR_EXPRTYPE_LTEQ:
        if (flt) {
            res.raw_v.bool_ =
                midflt_is_lteq(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        } else {
            res.raw_v.bool_ = cmp <= 0;
        }
        break;

    case MIDPAR_EXPRTYPE_GT:
        if (flt) {
            res.raw_v.bool_ =
                midflt_is_gt(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        } else {
            res.raw_v.bool_ = cmp > 0;
        }
        break;

    case MIDPAR_EXPRTYPE_GTEQ:
        if (flt) {
            res.raw_v.bool_ =
                midflt_is_gteq(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        } else {
            res.raw_v.bool_ = cmp >= 0;
        }
        break;

    case MIDPAR_EXPRTYPE_EQ:
        if (flt) {
            res.raw_v.bool_ =
                midflt_is_eq(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        } else {
            res.raw_v.bool_ = cmp == 0;
        }
        break;

    case MIDPAR_EXPRTYPE_NEQ:
        if (flt) {
            res.raw_v.bool_ =
                !midflt_is_eq(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        } else {
            res.raw_v.bool_ = cmp != 0;
        }
        break;

    default:
        MID_CRASH("expr type is not a comparison operator");
    }

    return res;
}

static struct midlit_Value
eval_arith_binop(const struct midpar_Expr *expr, struct midlit_Value *lhs,
                 struct midlit_Value *rhs, struct midlit_ValueVec *deinit_queue,
                 bool *failed)
{
    if (binop_has_rtval_arg(lhs, rhs)) {
        *failed = true;
        return (struct midlit_Value){};
    }

    if (binop_has_ptr_arg(lhs, rhs))
        return eval_arith_ptr_binop(expr, lhs, rhs, deinit_queue, failed);
    else if (binop_has_arr_arg(lhs, rhs))
        return eval_arith_arr_binop(expr, lhs, rhs, deinit_queue, failed);
    else if (binop_has_str_arg(lhs, rhs))
        return eval_arith_str_binop(expr, lhs, rhs, deinit_queue, failed);

    enum midlit_ValueKind res_kind = midsema_type_lit_value_kind(&expr->ret);
    bool is_integral = res_kind == MIDLIT_VALUE_SIGNED_INT ||
                       res_kind == MIDLIT_VALUE_UNSIGNED_INT;

    if (res_kind == MIDLIT_VALUE_STR)
        MID_CRASH("can't const fold arithmetic operations on strings");

    struct midlit_Value res = {.raw_kind = res_kind};

    switch (expr->type) {
    case MIDPAR_EXPRTYPE_ADD:
        if (is_integral)
            res.raw_v.i = midint_nip_add(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            res.raw_v.flt =
                midflt_nip_add(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        break;

    case MIDPAR_EXPRTYPE_SUB:
        if (is_integral)
            res.raw_v.i = midint_nip_sub(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            res.raw_v.flt =
                midflt_nip_sub(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        break;

    case MIDPAR_EXPRTYPE_MUL:
        if (is_integral)
            res.raw_v.i = midint_nip_mul(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            res.raw_v.flt =
                midflt_nip_mul(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        break;

    case MIDPAR_EXPRTYPE_DIV:
        if (res.raw_kind == MIDLIT_VALUE_SIGNED_INT)
            res.raw_v.i = midint_nip_sdiv(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else if (res.raw_kind == MIDLIT_VALUE_UNSIGNED_INT)
            res.raw_v.i = midint_nip_udiv(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            res.raw_v.flt =
                midflt_nip_div(&midlit_v(lhs)->flt, &midlit_v(rhs)->flt);
        break;

    case MIDPAR_EXPRTYPE_MOD:
        if (res.raw_kind == MIDLIT_VALUE_SIGNED_INT)
            res.raw_v.i = midint_nip_srem(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else if (res.raw_kind == MIDLIT_VALUE_UNSIGNED_INT)
            res.raw_v.i = midint_nip_urem(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            MID_CRASH("can't compute remainder of floats");
        break;

    case MIDPAR_EXPRTYPE_LEFT_SHIFT:
        if (is_integral)
            res.raw_v.i = midint_nip_shl(&midlit_v(lhs)->i, &midlit_v(lhs)->i);
        else
            MID_CRASH("can't left shift a float");

    case MIDPAR_EXPRTYPE_RIGHT_SHIFT:
        if (res.raw_kind == MIDLIT_VALUE_SIGNED_INT)
            res.raw_v.i = midint_nip_ashr(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else if (res.raw_kind == MIDLIT_VALUE_UNSIGNED_INT)
            res.raw_v.i = midint_nip_lshr(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            MID_CRASH("can't right shift a float");
        break;

    case MIDPAR_EXPRTYPE_BITWISE_AND:
        if (is_integral)
            res.raw_v.i = midint_nip_and(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            MID_CRASH("can't bitwise AND a float");
        break;

    case MIDPAR_EXPRTYPE_BITWISE_XOR:
        if (is_integral)
            res.raw_v.i = midint_nip_xor(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            MID_CRASH("can't bitwise XOR a float");
        break;

    case MIDPAR_EXPRTYPE_BITWISE_OR:
        if (is_integral)
            res.raw_v.i = midint_nip_or(&midlit_v(lhs)->i, &midlit_v(rhs)->i);
        else
            MID_CRASH("can't bitwise OR a float");
        break;

    default:
        MID_CRASH("expr type is not a binary arithmetic operator");
    }

    return res;
}

static bool should_eval_binop_rhs(const struct midpar_Expr *expr)
{
    return !midsema_is_memb_sel(expr->type);
}

static struct midlit_Value eval_binop(const struct midpar_Expr *expr,
                                      const struct midsema_Scope *scope,
                                      struct midlit_ValueVec *deinit_queue,
                                      const struct FuncArgValVec *f_args,
                                      bool *failed, int recursion_depth,
                                      int32_t *steps)
{
    const struct midpar_Expr *lhs = expr->info.bin.lhs;
    const struct midpar_Expr *rhs = expr->info.bin.rhs;

    struct midlit_Value res_rhs = {};
    bool rhs_evaled = false;

    struct midlit_Value res_lhs = eval_expr(lhs, scope, deinit_queue, f_args,
                                            failed, recursion_depth, steps);
    if (*failed)
        goto failure;

    rhs_evaled = should_eval_binop_rhs(expr);
    if (rhs_evaled) {
        res_rhs = eval_expr(rhs, scope, deinit_queue, f_args, failed,
                            recursion_depth, steps);
        if (*failed)
            goto failure;
    }

    struct midlit_Value res;

    if (midsema_is_arith_op(expr->type))
        res = eval_arith_binop(expr, &res_lhs, &res_rhs, deinit_queue, failed);
    else if (midsema_is_logical_op(expr->type))
        res = eval_logical_binop(expr, &res_lhs, &res_rhs, failed);
    else if (midsema_is_comp_op(expr->type))
        res = eval_comp_binop(expr, &res_lhs, &res_rhs, failed);
    else if (midsema_is_memb_sel(expr->type))
        res = eval_memb_sel(expr, &res_lhs, failed);
    else if (expr->type == MIDPAR_EXPRTYPE_ARRAY_SUBSCR)
        res = eval_subscr(&res_lhs, &res_rhs, deinit_queue, failed);
    else
        MID_CRASH("constant folding expr type not supported");

    midgen_dynpush(deinit_queue, res_lhs);
    if (rhs_evaled)
        midgen_dynpush(deinit_queue, res_rhs);
    return res;

failure:
    midlit_value_deinit(&res_lhs);
    if (rhs_evaled)
        midlit_value_deinit(&res_rhs);

    return (struct midlit_Value){};
}

static struct midlit_Value eval_ternaryop(const struct midpar_Expr *expr,
                                          const struct midsema_Scope *scope,
                                          struct midlit_ValueVec *deinit_queue,
                                          const struct FuncArgValVec *f_args,
                                          bool *failed, int recursion_depth,
                                          int32_t *steps)
{
    const struct midpar_Expr *e1_expr = expr->info.tri.args[0];
    const struct midpar_Expr *e2_expr = expr->info.tri.args[1];
    const struct midpar_Expr *e3_expr = expr->info.tri.args[2];

    struct midlit_Value e1 = {};
    struct midlit_Value res = {};

    e1 = eval_expr(e1_expr, scope, deinit_queue, f_args, failed,
                   recursion_depth, steps);
    if (*failed || e1.is_rtval) {
        *failed = true;
        goto failure;
    }

    assert(expr->type == MIDPAR_EXPRTYPE_CONDITIONAL);
    assert(midlit_kind(&e1) == MIDLIT_VALUE_BOOL);

    if (midlit_v(&e1)->bool_) {
        res = eval_expr(e2_expr, scope, deinit_queue, f_args, failed,
                        recursion_depth, steps);
    } else {
        res = eval_expr(e3_expr, scope, deinit_queue, f_args, failed,
                        recursion_depth, steps);
    }

    if (*failed || res.is_rtval) {
        *failed = true;
        goto failure;
    }

    midgen_dynpush(deinit_queue, e1);
    return res;

failure:
    midlit_value_deinit(&res);
    midlit_value_deinit(&e1);
    return (struct midlit_Value){};
}

static struct midlit_Value eval_func_call(const struct midpar_Expr *call,
                                          const struct midsema_Scope *scope,
                                          struct midlit_ValueVec *deinit_queue,
                                          const struct FuncArgValVec *f_args,
                                          bool *failed, int recursion_depth,
                                          int32_t *steps)
{
    if (!call->node) {
        *failed = true;
        return (struct midlit_Value){};
    }

    const struct midpar_FuncDecl *func = &call->node->func_decl;

    return eval_call_to_func(
        func, nullptr, &MIDPAR_EXPRSPAN(call->info.call.args), scope,
        deinit_queue, f_args, failed, recursion_depth, steps);
}

static struct midlit_Value eval_functional_cast(
    const struct midpar_Expr *cast, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, const struct FuncArgValVec *f_args,
    bool *failed, int recursion_depth, int32_t *steps)
{
    if (!cast->node) {
        *failed = true;
        return (struct midlit_Value){};
    }

    const struct midpar_FuncDecl *ctor = &cast->node->func_decl;

    return eval_call_to_func(ctor, nullptr, &MIDPAR_EXPRSPAN(cast->info.args),
                             scope, deinit_queue, f_args, failed,
                             recursion_depth, steps);
}

static struct midlit_Value aggr_init_array(const struct midpar_Type *arr,
                                           const struct midpar_ExprSpan *args,
                                           const struct midsema_Scope *scope,
                                           struct midlit_ValueVec *deinit_queue,
                                           const struct FuncArgValVec *f_args,
                                           bool *failed, int recursion_depth,
                                           int32_t *steps)
{
    if (*steps + arr->array->len >=
        (uint64_t)midcmd_get_args()->max_constexpr_steps) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midlit_Value val = {.raw_kind = MIDLIT_VALUE_ARRAY};

    struct midlit_Array *arr_val = &val.raw_v.arr;
    arr_val->len = arr->array->len;
    arr_val->elems = mid_calloc(arr_val->len, sizeof(*arr_val->elems));

    for (mid_isize i = 0; i < (mid_isize)arr_val->len; ++i) {
        if (i < args->len) {
            arr_val->elems[i] =
                eval_expr(args->arr[i], scope, deinit_queue, f_args, failed,
                          recursion_depth, steps);
        } else {
            *failed = !midsema_type_constexpr_value_init(&arr->array->elem,
                                                         &arr_val->elems[i]);
        }

        if (*failed) {
            arr_val->elems[i] = (struct midlit_Value){};
            goto failure;
        }

        handle_refs(&arr_val->elems[i], &arr->array->elem, deinit_queue);
        arr_val->elems[i].raw_info_kind = MIDLIT_VALUE_INFO_ARRAY;
        arr_val->elems[i].raw_info.arr = midlit_get_arr_info(arr_val);
    }

    return val;

failure:
    *failed = true;
    midlit_value_deinit(&val);
    return (struct midlit_Value){};
}

static struct midlit_Value aggr_init_struct(
    const struct midpar_Type *struct_, const struct midpar_ExprSpan *args,
    const struct midsema_Scope *scope, struct midlit_ValueVec *deinit_queue,
    const struct FuncArgValVec *f_args, bool *failed, int recursion_depth,
    int32_t *steps)
{
    struct midlit_Value val = {.raw_kind = MIDLIT_VALUE_STRUCT};

    struct midpar_Class *class_ =
        &midsema_deref_identptr(&struct_->named)->def->class_;
    if (!class_) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(class_);

    struct midsema_StructLit *struct_val = &val.raw_v.struct_;
    *struct_val = midsema_alloc_struct_lit(class_);

    for (mid_isize i = 0; i < struct_val->n_dfields; ++i) {
        if (i < args->len) {
            struct_val->dfields[i] =
                eval_expr(args->arr[i], scope, deinit_queue, f_args, failed,
                          recursion_depth, steps);
        } else {
            *failed = !midsema_type_constexpr_value_init(
                &dfields.arr[i]->type, &struct_val->dfields[i]);
        }

        if (*failed) {
            struct_val->dfields[i] = (struct midlit_Value){};
            goto failure;
        }

        handle_refs(&struct_val->dfields[i], &dfields.arr[i]->type,
                    deinit_queue);
        struct_val->dfields[i].raw_info_kind = MIDLIT_VALUE_INFO_STRUCT;
        struct_val->dfields[i].raw_info.struct_ =
            midlit_get_struct_info(struct_val);
    }

    midgen_dyndeinit(&dfields);
    return val;

failure:
    *failed = true;
    midlit_value_deinit(&val);
    midgen_dyndeinit(&dfields);
    return (struct midlit_Value){};
}

static struct midlit_Value aggr_init_union(const struct midpar_Type *union_,
                                           const struct midpar_ExprSpan *args,
                                           const struct midsema_Scope *scope,
                                           struct midlit_ValueVec *deinit_queue,
                                           const struct FuncArgValVec *f_args,
                                           bool *failed, int recursion_depth,
                                           int32_t *steps)
{
    struct midlit_Value val = {.raw_kind = MIDLIT_VALUE_UNION};

    struct midpar_Class *class_ =
        &midsema_deref_identptr(&union_->named)->def->class_;
    if (!class_) {
        *failed = true;
        return (struct midlit_Value){};
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(class_);

    struct midsema_UnionLit *union_val = &val.raw_v.union_;
    union_val->class_ = class_;

    if (dfields.len == 0) {
        union_val->info.ct.active_field_idx = -1;
    } else {
        // the first field gets initialized
        struct midsema_UnionLitCTInfo *ct = &union_val->info.ct;
        ct->active_field = dfields.arr[0];
        ct->val = mid_calloc(1, sizeof(*ct->val));

        if (args->len == 0) {
            *failed = !midsema_type_constexpr_value_init(
                &ct->active_field->type, ct->val);
        } else {
            *ct->val = eval_expr(args->arr[0], scope, deinit_queue, f_args,
                                 failed, recursion_depth, steps);
        }

        if (*failed) {
            *ct->val = (struct midlit_Value){};
            goto failure;
        }

        handle_refs(ct->val, &ct->active_field->type, deinit_queue);
        ct->val->raw_info_kind = MIDLIT_VALUE_INFO_UNION;
        ct->val->raw_info.union_ = midlit_get_union_info(union_val);
    }

    midgen_dyndeinit(&dfields);
    return val;

failure:
    *failed = true;
    midlit_value_deinit(&val);
    midgen_dyndeinit(&dfields);
    return (struct midlit_Value){};
}

static struct midlit_Value eval_aggr_init(const struct midpar_Type *type,
                                          const struct midpar_ExprSpan *args,
                                          const struct midsema_Scope *scope,
                                          struct midlit_ValueVec *deinit_queue,
                                          const struct FuncArgValVec *f_args,
                                          bool *failed, int recursion_depth,
                                          int32_t *steps)
{
    if (midsema_type_is_struct(type))
        return aggr_init_struct(type, args, scope, deinit_queue, f_args, failed,
                                recursion_depth, steps);
    else if (midsema_type_is_union(type))
        return aggr_init_union(type, args, scope, deinit_queue, f_args, failed,
                               recursion_depth, steps);
    else if (midsema_type_is_array(type))
        return aggr_init_array(type, args, scope, deinit_queue, f_args, failed,
                               recursion_depth, steps);

    *failed = true;
    return (struct midlit_Value){};
}

struct midlit_Value midsema_eval_aggr_init(const struct midpar_Type *type,
                                           const struct midpar_ExprSpan *args,
                                           const struct midsema_Scope *scope,
                                           bool *failed)
{
    *failed = false;

    struct midlit_ValueVec deinit_queue = {};

    int32_t steps = 0;
    struct midlit_Value val = eval_aggr_init(type, args, scope, &deinit_queue,
                                             nullptr, failed, 0, &steps);

    midgen_dyndeinit(&deinit_queue, midlit_value_deinit);
    return val;
}

static struct midlit_Value eval_overloaded_unary_op(
    const struct midpar_Expr *expr, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, const struct FuncArgValVec *f_args,
    bool *failed, int recursion_depth, int32_t *steps)
{
    const struct midpar_FuncDecl *func = &expr->node->func_decl;

    if (midsema_func_is_method(func)) {
        struct midlit_Value this =
            eval_expr(expr->info.child, scope, deinit_queue, f_args, failed,
                      recursion_depth, steps);
        if (*failed)
            return (struct midlit_Value){};

        return eval_call_to_func(func, &this, &(struct midpar_ExprSpan){},
                                 scope, deinit_queue, f_args, failed,
                                 recursion_depth, steps);
    } else {
        return eval_call_to_func(
            func, nullptr,
            &(struct midpar_ExprSpan){.arr = &expr->info.child, .len = 1},
            scope, deinit_queue, f_args, failed, recursion_depth, steps);
    }
}

static struct midlit_Value eval_overloaded_bin_op(
    const struct midpar_Expr *expr, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, const struct FuncArgValVec *f_args,
    bool *failed, int recursion_depth, int32_t *steps)
{
    const struct midpar_FuncDecl *func = &expr->node->func_decl;

    if (midsema_func_is_method(func)) {
        struct midlit_Value this =
            eval_expr(expr->info.bin.lhs, scope, deinit_queue, f_args, failed,
                      recursion_depth, steps);
        if (*failed)
            return (struct midlit_Value){};

        return eval_call_to_func(
            func, &this,
            &(struct midpar_ExprSpan){.arr = &expr->info.bin.rhs, .len = 1},
            scope, deinit_queue, f_args, failed, recursion_depth, steps);
    } else {
        struct midpar_Expr *args[] = {expr->info.bin.lhs, expr->info.bin.rhs};

        return eval_call_to_func(
            func, nullptr,
            &(struct midpar_ExprSpan){.arr = args, .len = MID_ARRLEN(args)},
            scope, deinit_queue, f_args, failed, recursion_depth, steps);
    }
}

static struct midlit_Value eval_overloaded_call_op(
    const struct midpar_Expr *expr, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, const struct FuncArgValVec *f_args,
    bool *failed, int recursion_depth, int32_t *steps)
{
    struct midlit_Value this =
        eval_expr(expr->info.call.callee, scope, deinit_queue, f_args, failed,
                  recursion_depth, steps);
    if (*failed)
        return (struct midlit_Value){};

    const struct midpar_FuncDecl *func = &expr->node->func_decl;

    return eval_call_to_func(
        func, &this, &MIDPAR_EXPRSPAN(expr->info.call.args), scope,
        deinit_queue, f_args, failed, recursion_depth, steps);
}

static struct midlit_Value eval_overloaded_op(
    const struct midpar_Expr *expr, const struct midsema_Scope *scope,
    struct midlit_ValueVec *deinit_queue, const struct FuncArgValVec *f_args,
    bool *failed, int recursion_depth, int32_t *steps)
{
    if (midsema_is_unaryop(expr->type)) {
        return eval_overloaded_unary_op(expr, scope, deinit_queue, f_args,
                                        failed, recursion_depth, steps);
    } else if (midsema_is_binop(expr->type)) {
        return eval_overloaded_bin_op(expr, scope, deinit_queue, f_args, failed,
                                      recursion_depth, steps);
    } else {
        assert(expr->type == MIDPAR_EXPRTYPE_FUNC_CALL);
        return eval_overloaded_call_op(expr, scope, deinit_queue, f_args,
                                       failed, recursion_depth, steps);
    }
}

static struct midlit_Value eval_expr(const struct midpar_Expr *expr,
                                     const struct midsema_Scope *scope,
                                     struct midlit_ValueVec *deinit_queue,
                                     const struct FuncArgValVec *f_args,
                                     bool *failed, int recursion_depth,
                                     int32_t *steps)
{
    if (MIDPAR_GET_ERR(expr)) {
        *failed = true;
        return (struct midlit_Value){};
    }

    if (*steps >= midcmd_get_args()->max_constexpr_steps) {
        *failed = true;
        return (struct midlit_Value){};
    }
    ++*steps;

    assert(expr->typechecked);

    if (expr->type == MIDPAR_EXPRTYPE_CONST_FOLD)
        return midlit_create_weak_ref(&expr->info.val);

    if (expr->overloaded) {
        return eval_overloaded_op(expr, scope, deinit_queue, f_args, failed,
                                  recursion_depth, steps);
    }

    if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL)
        return eval_func_call(expr, scope, deinit_queue, f_args, failed,
                              recursion_depth, steps);
    else if (expr->type == MIDPAR_EXPRTYPE_IMPLICIT_CTOR_CALL)
        return eval_call_to_func(
            &expr->node->func_decl, nullptr, &MIDPAR_EXPRSPAN(expr->info.args),
            scope, deinit_queue, f_args, failed, recursion_depth, steps);
    else if (expr->type == MIDPAR_EXPRTYPE_FUNCTIONAL_CAST)
        return eval_functional_cast(expr, scope, deinit_queue, f_args, failed,
                                    recursion_depth, steps);
    else if (expr->type == MIDPAR_EXPRTYPE_AGGR_INIT)
        return eval_aggr_init(&expr->ret, &MIDPAR_EXPRSPAN(expr->info.args),
                              scope, deinit_queue, f_args, failed,
                              recursion_depth, steps);
    else if (midsema_is_unaryop(expr->type))
        return eval_unaryop(expr, scope, deinit_queue, f_args, failed,
                            recursion_depth, steps);
    else if (midsema_is_binop(expr->type))
        return eval_binop(expr, scope, deinit_queue, f_args, failed,
                          recursion_depth, steps);
    else if (midsema_is_ternaryop(expr->type))
        return eval_ternaryop(expr, scope, deinit_queue, f_args, failed,
                              recursion_depth, steps);
    else if (expr->type != MIDPAR_EXPRTYPE_INVALID)
        return eval_leaf(expr, scope, f_args, failed);

    *failed = true;
    return (struct midlit_Value){};
}

struct midlit_Value midsema_eval_expr_ex(const struct midpar_Expr *expr,
                                         const struct midsema_Scope *scope,
                                         bool *failed, bool return_ref,
                                         bool preserve_ref)
{
    struct midlit_ValueVec deinit_queue = {};

    int32_t steps = 0;
    *failed = false;
    struct midlit_Value res =
        eval_expr(expr, scope, &deinit_queue, nullptr, failed, 0, &steps);

    if (!*failed)
        handle_refs_ex(&res, return_ref, preserve_ref, &deinit_queue);
    else
        res = (struct midlit_Value){};

    midgen_dyndeinit(&deinit_queue, midlit_value_deinit);
    return res;
}

struct midlit_Value midsema_eval_expr_mut_ex(struct midpar_Expr *expr,
                                             const struct midsema_Scope *scope,
                                             bool return_ref, bool preserve_ref)
{
    bool failed;
    struct midlit_Value res =
        midsema_eval_expr_ex(expr, scope, &failed, return_ref, preserve_ref);
    expr->constant = !failed;

    return res;
}

struct midlit_Value midsema_eval_expr(const struct midpar_Expr *expr,
                                      const struct midsema_Scope *scope,
                                      bool *failed, bool return_ref)
{
    return midsema_eval_expr_ex(expr, scope, failed, return_ref, false);
}

struct midlit_Value midsema_eval_expr_mut(struct midpar_Expr *expr,
                                          const struct midsema_Scope *scope,
                                          bool return_ref)
{
    return midsema_eval_expr_mut_ex(expr, scope, return_ref, false);
}

// returns true on success, false on failure
static bool fold_expr(struct midpar_Expr *expr,
                      const struct midsema_Scope *scope)
{
    struct midlit_Value val =
        midsema_eval_expr_mut_ex(expr, scope, false, true);
    if (!expr->constant)
        return false;

    struct midpar_Type ret = midpar_copy_type(&expr->ret);
    enum midpar_ExprValueType valtype = expr->valtype;

    midpar_expr_deinit(expr);

    *expr = (struct midpar_Expr){.info.val = val,
                                 .ret = ret,
                                 .type = MIDPAR_EXPRTYPE_CONST_FOLD,
                                 .valtype = valtype,
                                 .typechecked = true,
                                 .constant = true};
    MIDPAR_GET_IS_IMPLICIT(expr) = true;

    return true;
}

void midsema_const_fold_expr(struct midpar_Expr *expr,
                             const struct midsema_Scope *scope, bool recursive)
{
    assert(expr->typechecked);

    if (fold_expr(expr, scope))
        return;

    if (!recursive)
        return;

    if (midsema_is_unaryop(expr->type)) {
        midsema_const_fold_expr(expr->info.child, scope, true);
    } else if (midsema_is_binop(expr->type)) {
        midsema_const_fold_expr(expr->info.bin.lhs, scope, true);
        midsema_const_fold_expr(expr->info.bin.rhs, scope, true);
    } else if (midsema_expr_uses_args(expr->type)) {
        for (int i = 0; i < expr->info.args.len; ++i) {
            struct midpar_Expr *arg = expr->info.args.arr[i];
            midsema_const_fold_expr(arg, scope, true);
        }
    }
}
