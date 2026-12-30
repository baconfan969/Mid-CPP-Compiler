#pragma once

#include "generics/dynarray.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midast_Expr;

midgen_dynarray_struct_named(midast_ExprPVec, struct midast_Expr *);

// like a c++ span, provides a view into an array.
// functions taking a "struct midast_ExprSpan *" are allowed to modify the
// exprs within, while those taking a "const struct midast_ExprSpan *"
// arent allowed to modify neither the fields of the span, nor the contents
// of the exprs.
struct midast_ExprSpan {
    struct midast_Expr *const *arr;
    mid_isize len;
};

// turns a midpar_ExprPVec into a midpar_ExprSpan lvalue
#define MIDAST_EXPRSPAN(expr_p_vec)                                            \
    ((struct midast_ExprSpan){.arr = (expr_p_vec).arr, .len = (expr_p_vec).len})

#ifdef __cplusplus
}
#endif
