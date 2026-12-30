#include "ast/type.h"
#include "ast/class.h"
#include "ast/expr.h"
#include "sema/type.h"

void midast_type_deinit(struct midast_Type *self)
{
    if (self->spec == MIDAST_TYPESPEC_FPTR) {
        midgen_dyndeinit(&self->fptr->params, midast_type_deinit);
        midast_type_deinit(&self->fptr->ret);
        free(self->fptr);
    } else if (self->spec == MIDAST_TYPESPEC_ARRAY) {
        if (self->array->len_expr)
            midast_expr_deinit(self->array->len_expr);
        midast_type_deinit(&self->array->elem);
        free(self->array);
    }

    midgen_dyndeinit(&self->dquals);
}

struct midast_Type midast_copy_type(const struct midast_Type *type)
{
    struct midast_Type ret = {
        .squals = type->squals,
        .lv_ref = type->lv_ref,
        .rv_ref = type->rv_ref,
    };

    for (mid_isize i = 0; i < type->dquals.len; ++i)
        midgen_dynpush(&ret.dquals, type->dquals.arr[i]);

    midast_copy_type_base(&ret, type);
    return ret;
}

void midast_copy_type_base(struct midast_Type *dest,
                           const struct midast_Type *src)
{
    dest->spec = src->spec;

    if (src->spec == MIDAST_TYPESPEC_FPTR) {
        dest->fptr = mid_malloc(sizeof(*dest->fptr));

        *dest->fptr = midast_copy_fptr_type(src->fptr);
    } else if (src->spec == MIDAST_TYPESPEC_ARRAY) {
        dest->array = mid_malloc(sizeof(*dest->array));

        *dest->array = midast_copy_array_type(src->array);
    } else if (midsema_typespec_is_named(src->spec)) {
        dest->named = src->named;
    } else if (src->spec == MIDAST_TYPESPEC_FUNC) {
        dest->func = src->func;
    }
}

struct midast_TypeFPtr midast_copy_fptr_type(const struct midast_TypeFPtr *fptr)
{
    struct midast_TypeFPtr ret = {.variadic = fptr->variadic};
    ret.ret = midast_copy_type(&fptr->ret);

    for (mid_isize i = 0; i < fptr->params.len; ++i)
        midgen_dynpush(&ret.params, midast_copy_type(&fptr->params.arr[i]));

    return ret;
}

struct midast_TypeArray
midast_copy_array_type(const struct midast_TypeArray *arr)
{
    struct midast_TypeArray ret = {};
    ret.elem = midast_copy_type(&arr->elem);
    ret.len = arr->len;
    if (arr->len_expr) {
        // FIXME: implement copying the len expr
        //        maybe make a separate deep copy function taking an allocator?
        // *ret.len_expr = midpar_copy_expr(arr->len_expr);
    }
    return ret;
}

enum midast_TypeSpec midast_uint_type_of_width(int32_t bytes)
{
    if (midtype_char_size == bytes)
        return MIDAST_TYPESPEC_UCHAR;
    else if (midtype_short_size == bytes)
        return MIDAST_TYPESPEC_USHORT;
    else if (midtype_int_size == bytes)
        return MIDAST_TYPESPEC_UINT;
    else if (midtype_long_size == bytes)
        return MIDAST_TYPESPEC_ULONG;
    else if (midtype_longlong_size == bytes)
        return MIDAST_TYPESPEC_ULONGLONG;
    else
        return MIDAST_TYPESPEC_INVALID;
}

enum midast_TypeSpec midast_sint_type_of_width(int32_t bytes)
{
    if (midtype_char_size == bytes)
        return MIDAST_TYPESPEC_SCHAR;
    else if (midtype_short_size == bytes)
        return MIDAST_TYPESPEC_SHORT;
    else if (midtype_int_size == bytes)
        return MIDAST_TYPESPEC_INT;
    else if (midtype_long_size == bytes)
        return MIDAST_TYPESPEC_LONG;
    else if (midtype_longlong_size == bytes)
        return MIDAST_TYPESPEC_LONGLONG;
    else
        return MIDAST_TYPESPEC_INVALID;
}

struct midast_Type midast_create_func_type(struct midsema_Scope *scope,
                                           const char *name)
{
    struct midast_Type ret = {};
    ret.spec = MIDAST_TYPESPEC_FUNC;
    ret.func.scope = scope;
    ret.func.name = name;

    midgen_dynpush(&ret.dquals, ((struct midast_TypeDataQual){}));

    return ret;
}

struct midast_Type midast_create_named_type(struct midsema_IdentPtr ident,
                                            enum midast_TypeSpec spec)
{
    struct midast_Type ret = {.spec = spec};
    ret.named = ident;

    midgen_dynpush(&ret.dquals, ((struct midast_TypeDataQual){}));

    return ret;
}

struct midast_Type midast_create_class_type(const struct midast_Class *class_)
{
    enum midast_TypeSpec spec = class_->kind == MIDAST_CLASS_UNION
                                    ? MIDAST_TYPESPEC_UNION
                                    : MIDAST_TYPESPEC_STRUCT;

    return midast_create_named_type(class_->ident, spec);
}

struct midast_Type midast_create_templated_type(struct midsema_IdentPtr ident)
{
    return midast_create_named_type(ident, MIDAST_TYPESPEC_TEMPLATED);
}

struct midast_Type midast_create_simple_type(enum midast_TypeSpec spec,
                                             int n_indir)
{
    struct midast_Type ret = {.spec = spec};

    for (int i = 0; i < n_indir + 1; ++i)
        midgen_dynpush(&ret.dquals, ((struct midast_TypeDataQual){}));

    return ret;
}

struct midast_Type midast_create_unknown_type()
{
    return midast_create_simple_type(MIDAST_TYPESPEC_UNKNOWN, 0);
}
