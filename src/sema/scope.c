#include "sema/scope.h"
#include "ast/ast.h"
#include "ast/class.h"
#include "ast/expr.h"
#include "ast/expr_kind.h"
#include "ast/func_decl.h"
#include "ast/type.h"
#include "ast/var_decl.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "macros.h"
#include "mid_alloc.h"
#include "sema/expr.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/storage_duration.h"
#include "sema/template.h"
#include "sema/type.h"
#include "sema/typecheck.h"
#include "sema/var.h"
#include <string.h>

void midsema_scope_deinit(struct midsema_Scope *self)
{
    midgen_dyndeinit(&self->childs);
    midgen_dyndeinit(&self->idents, midsema_ident_deinit);
}

void midsema_copy_scope(struct midsema_Scope *dest,
                        const struct midsema_Scope *src,
                        struct midsema_Scope *dest_parent,
                        struct midast_Allocators *allocs)
{
    *dest = *src;

    dest->parent = dest_parent;
    dest->idents = (struct midsema_IdentVec){};
    midgen_dynreserve(&dest->idents, src->idents.len);
    dest->childs = (struct midsema_ScopePVec){};
    midgen_dynreserve(&dest->childs, src->childs.len);

    for (mid_isize i = 0; i < src->idents.len; ++i) {
        midgen_dynpush(&dest->idents, midsema_copy_ident(&src->idents.arr[i],
                                                         dest, true, allocs));
    }

    for (mid_isize i = 0; i < src->childs.len; ++i) {
        struct midsema_Scope *cpy_child;
        midgen_bumpmalloc(&allocs->scope, &cpy_child);

        midsema_copy_scope(cpy_child, src->childs.arr[i], dest, allocs);

        midgen_dynpush(&dest->childs, cpy_child);
    }
}

struct midsema_Scope midsema_create_empty_scope(enum midsema_ScopeType type,
                                                struct midsema_Scope *parent,
                                                struct midast_Node *node)
{
    return (struct midsema_Scope){
        .type = type,
        .parent = parent,
        .node = node,
    };
}

struct midsema_Scope *midsema_create_scope(struct midsema_Scope *parent,
                                           struct midast_Node *node,
                                           struct midast_Allocators *allocs,
                                           enum midsema_ScopeType type)
{
    struct midsema_Scope *child;
    midgen_bumpmalloc(&allocs->scope, &child);
    *child =
        (struct midsema_Scope){.parent = parent, .node = node, .type = type};
    midgen_dynpush(&parent->childs, child);

    return child;
}

bool midsema_is_rnce_scope(enum midsema_ScopeType type)
{
    return type == MIDSEMA_SCOPETYPE_ROOT ||
           type == MIDSEMA_SCOPETYPE_NAMESPACE ||
           type == MIDSEMA_SCOPETYPE_CLASS || type == MIDSEMA_SCOPETYPE_ENUM;
}

const struct midsema_Scope *
midsema_closest_rnce_scope_const(const struct midsema_Scope *self)
{
    enum midsema_ScopeType search[] = {
        MIDSEMA_SCOPETYPE_ROOT, MIDSEMA_SCOPETYPE_NAMESPACE,
        MIDSEMA_SCOPETYPE_CLASS, MIDSEMA_SCOPETYPE_ENUM};
    return midsema_closest_scope_of_type_const(self, search,
                                               MID_SARRLEN(search));
}

struct midsema_Scope *midsema_closest_rnce_scope(struct midsema_Scope *self)
{
    return (struct midsema_Scope *)midsema_closest_rnce_scope_const(self);
}

const struct midsema_Scope *
midsema_closest_scope_of_type_const(const struct midsema_Scope *self,
                                    const enum midsema_ScopeType *types,
                                    mid_isize n)
{
    for (mid_isize i = 0; i < n; ++i) {
        if (self->type == types[i])
            return self;
    }

    if (self->parent)
        return midsema_closest_scope_of_type_const(self->parent, types, n);
    else
        return nullptr;
}

struct midsema_Scope *
midsema_closest_scope_of_type(struct midsema_Scope *self,
                              const enum midsema_ScopeType *types, mid_isize n)
{
    return (struct midsema_Scope *)midsema_closest_scope_of_type_const(
        self, types, n);
}

static struct midsema_Ident *
find_ident_in_arr(const char *name, struct midsema_Ident *idents, mid_isize n)
{
    if (!name)
        return nullptr;

    for (mid_isize i = 0; i < n; ++i) {
        auto ident = &idents[i];
        if (!ident->name)
            continue;

        if (!strcmp(ident->name, name)) {
            return ident;
        }
    }

    return nullptr;
}

static struct midsema_Ident *
search_child_tmplt_scopes(const char *name, const struct midsema_Scope *scope)
{
    if (!name)
        return nullptr;

    for (mid_isize i = 0; i < scope->childs.len; ++i) {
        auto child = scope->childs.arr[i];
        if (child->type != MIDSEMA_SCOPETYPE_TEMPLATE)
            continue;

        struct midsema_Ident *ident = midsema_tmplt_ident(&child->node->tmplt);
        if (!ident->name)
            continue;
        if (!strcmp(ident->name, name))
            return ident;
    }

    return NULL;
}

struct midsema_Ident *
midsema_find_local_ident(const struct midsema_Scope *scope, const char *name)
{
    struct midsema_Ident *ident = nullptr;
    if (!ident)
        ident = find_ident_in_arr(name, scope->idents.arr, scope->idents.len);
    if (!ident)
        ident = search_child_tmplt_scopes(name, scope);

    return ident;
}

static struct mid_Diag
this_outside_nonstatic_method_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "can't use 'this' outside of a non-static member function");
}

static struct mid_Diag
implicitly_capture_this_err(const struct midlex_Token *tok)
{
    return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                 "can't implicitly capture 'this'");
}

static struct midast_Class *
get_this_class_from_closure(const struct midast_Class *closure,
                            struct midast_TypeDataQual *out_dquals)
{
    // dont log an error cuz closures are implicitly generated anyway from a
    // lambda anyway, so the error should already have been logged in the
    // lambda
    if (!closure->closure_this_field)
        return nullptr;

    const struct midast_Type *this_type = &closure->closure_this_field->type;

    assert(midsema_n_indir(this_type) == 1);
    if (out_dquals)
        *out_dquals = this_type->dquals.arr[1];

    return &midsema_deref_identptr(&this_type->named)->def->class_;
}

static struct midast_Class *get_this_class_from_func(
    const struct midsema_Scope *func_scope, const struct midlex_Token *tok,
    struct midast_TypeDataQual *out_dquals, struct mid_DiagVec *diags)
{
    const struct midast_FuncDecl *func = &func_scope->node->func_decl;
    for (int i = 0; i < diags->len; ++i)
        middiag_print(&diags->arr[i]);

    if (MIDAST_GET_ERR(func) || !midsema_func_is_method(func) ||
        func->ret.squals.is_static) {
        if (diags)
            midgen_dynpush(diags, this_outside_nonstatic_method_err(tok));
        return nullptr;
    }

    struct midast_Class *class_ = midsema_get_method_class(func);

    if (class_->is_closure)
        return get_this_class_from_closure(class_, out_dquals);

    if (out_dquals) {
        out_dquals->is_const = func->quals.is_const;
        out_dquals->is_volatile = func->quals.is_volatile;
    }
    return class_;
}

static struct midast_Class *
lambda_captured_this_class(struct midast_ExprLambda *lambda,
                           struct midast_TypeDataQual *out_dquals)
{
    if (out_dquals)
        *out_dquals = lambda->this_type.dquals.arr[1];
    return &midsema_deref_identptr(&lambda->this_type.named)->def->class_;
}

static struct midast_Class *
get_this_class_from_lambda(const struct midsema_Scope *lambda_scope,
                           const struct midlex_Token *tok,
                           struct midast_TypeDataQual *out_dquals,
                           struct mid_DiagVec *diags, bool add_implicit_capture)
{
    struct midast_Expr *lambda_expr = &lambda_scope->node->expr;
    assert(lambda_expr->kind == MIDAST_EXPR_LAMBDA);
    struct midast_ExprLambda *lambda = &lambda_expr->info.lambda;

    if (midsema_lambda_captures_this(lambda)) {
        return lambda_captured_this_class(lambda, out_dquals);
    } else if (lambda->cap_default == MIDAST_LAMBDA_CAPTURE_DEFAULT_NONE) {
        if (diags)
            midgen_dynpush(diags, implicitly_capture_this_err(tok));
        return nullptr;
    } else {
        struct midast_TypeDataQual dquals;
        struct midast_Class *class = midsema_get_this_class(
            lambda_scope->parent, tok, &dquals, diags, add_implicit_capture);
        if (out_dquals)
            *out_dquals = dquals;

        if (class && add_implicit_capture) {
            lambda->implicitly_cap_this = true;
            lambda->this_type = midast_create_class_type(class);
            midgen_dynpush(&lambda->this_type.dquals, dquals);
        }
        return class;
    }
}

struct midast_Class *
midsema_get_this_class(const struct midsema_Scope *scope,
                       const struct midlex_Token *tok,
                       struct midast_TypeDataQual *out_dquals,
                       struct mid_DiagVec *diags, bool add_implicit_capture)
{
    enum midsema_ScopeType search[] = {MIDSEMA_SCOPETYPE_FUNC,
                                       MIDSEMA_SCOPETYPE_FUNC_PARAMS,
                                       MIDSEMA_SCOPETYPE_CLASS};
    const struct midsema_Scope *func_scope =
        midsema_closest_scope_of_type_const(scope, search, MID_SARRLEN(search));
    if (!func_scope) {
        return nullptr;
    } else if (func_scope->type != MIDSEMA_SCOPETYPE_FUNC &&
               func_scope->type != MIDSEMA_SCOPETYPE_FUNC_PARAMS) {
        return nullptr;
    }

    if (!func_scope) {
        if (diags)
            midgen_dynpush(diags, this_outside_nonstatic_method_err(tok));
        return nullptr;
    }

    if (func_scope->node->kind == MIDAST_NODE_FUNC_DECL) {
        return get_this_class_from_func(func_scope, tok, out_dquals, diags);
    } else {
        assert(func_scope->node->kind == MIDAST_NODE_EXPR);
        return get_this_class_from_lambda(func_scope, tok, out_dquals, diags,
                                          add_implicit_capture);
    }
}

// is scope a lambda's body or parameter scope
static bool scope_is_lambda(const struct midsema_Scope *scope)
{
    if (scope->node->kind != MIDAST_NODE_EXPR)
        return false;

    const struct midast_Expr *expr = &scope->node->expr;
    return expr->kind == MIDAST_EXPR_LAMBDA;
}

static void mark_as_implicitly_captured(struct midsema_Ident *ident,
                                        struct midast_ExprLambda *lambda)
{
    for (mid_isize i = 0; i < lambda->implicit_caps.len; ++i) {
        const struct midsema_Ident *implicit_cap =
            midsema_deref_identptr(&lambda->implicit_caps.arr[i]);

        // ident has already been marked as implicitly captured
        if (implicit_cap == ident)
            return;
    }

    midgen_dynpush(&lambda->implicit_caps, midsema_create_identptr(ident));
}

static bool can_fetch_field_in_lambda(const struct midast_VarDecl *field,
                                      struct midast_ExprLambda *lambda)
{
    const struct midast_Class *class = midsema_get_field_parent(field);
    if (!class)
        return false;

    struct midast_TypeDataQual this_dquals;
    const struct midast_Class *this =
        midsema_get_this_class(lambda->param_scope, MIDAST_GET_START(lambda),
                               &this_dquals, nullptr, false);
    if (!this)
        return false;

    if (!midsema_are_identptrs_eq(&class->ident, &this->ident))
        return false;

    if (!midsema_lambda_captures_this(lambda) &&
        lambda->cap_default != MIDAST_LAMBDA_CAPTURE_DEFAULT_NONE) {
        lambda->implicitly_cap_this = true;
        lambda->this_type = midast_create_class_type(this);
        midgen_dynpush(&lambda->this_type.dquals, this_dquals);
    }

    return true;
}

static bool can_fetch_outside_ident_in_lambda(struct midsema_Ident *ident,
                                              struct midast_ExprLambda *lambda)
{
    if (MIDAST_GET_ERR(lambda))
        return true;

    if (ident->type != MIDSEMA_IDENTTYPE_VAR)
        return true;

    const struct midast_VarDecl *var = &ident->decl->var_decl;
    if (MIDAST_GET_ERR(var))
        return false;
    if (var->flags.storage != MIDSEMA_STORAGE_DURATION_AUTO)
        return true;

    if (midsema_var_is_class_field(var))
        return can_fetch_field_in_lambda(var, lambda);

    for (mid_isize i = 0; i < lambda->captures.len; ++i) {
        const struct midast_LambdaCapture *cap = lambda->captures.arr[i];
        if (MIDAST_GET_ERR(cap) || cap->is_this)
            continue;

        const struct midsema_Ident *cap_ident =
            midsema_deref_identptr(&cap->ident);
        if (cap_ident == ident)
            return true;
    }

    if (lambda->cap_default != MIDAST_LAMBDA_CAPTURE_DEFAULT_NONE) {
        mark_as_implicitly_captured(ident, lambda);
        return true;
    }

    return false;
}

struct midsema_Ident *midsema_find_ident(const struct midsema_Scope *scope,
                                         const char *name)
{
    struct midsema_Ident *ident = midsema_find_local_ident(scope, name);
    if (ident)
        return ident;

    if (scope->parent) {
        struct midsema_Ident *ident = midsema_find_ident(scope->parent, name);
        if (!ident)
            return nullptr;

        if (scope_is_lambda(scope)) {
            struct midast_Expr *lambda = &scope->node->expr;
            if (!can_fetch_outside_ident_in_lambda(ident, &lambda->info.lambda))
                return nullptr;
        }

        return ident;
    }

    return nullptr;
}

bool midsema_is_type_name(const struct midsema_Scope *scope, const char *name)
{
    auto ident = midsema_find_ident(scope, name);
    if (!ident)
        return false;

    if (ident->decl && midsema_node_creates_new_type(ident->decl))
        return true;
    return false;
}

bool midsema_is_namespace_name(const struct midsema_Scope *scope,
                               const char *name)
{
    auto ident = midsema_find_ident(scope, name);
    if (!ident)
        return false;

    return ident->type == MIDSEMA_IDENTTYPE_NAMESPACE;
}

bool midsema_get_ident_type(const struct midsema_Ident *ident,
                            struct midast_Type *out_type)
{
    if (ident->type == MIDSEMA_IDENTTYPE_NAMESPACE || !ident->decl) {
        return false;
    } else {
        if (out_type)
            *out_type = midsema_node_type(ident->decl);
        return true;
    }
}

bool midsema_get_name_type(struct midsema_Scope *scope, const char *name,
                           struct midast_Type *out_type)
{
    auto ident = midsema_find_ident(scope, name);
    if (!ident)
        return false;

    return midsema_get_ident_type(ident, out_type);
}

static bool are_params_same(const struct midast_FuncDecl *a,
                            const struct midast_FuncDecl *b)
{
    if (a->params.len != b->params.len || a->variadic != b->variadic)
        return false;

    for (mid_isize i = 0; i < a->params.len; ++i) {
        if (!midsema_types_are_same(&a->params.arr[i]->type,
                                    &b->params.arr[i]->type))
            return false;
    }

    return true;
}

static bool are_func_decls_same(const struct midast_FuncDecl *a,
                                const struct midast_FuncDecl *b)
{
    if (a->is_op_overload != b->is_op_overload)
        return false;
    else if (a->is_op_overload && a->op_overload != b->op_overload)
        return false;
    else if (a->is_tor != b->is_tor)
        return false;
    else if (a->is_dtor != b->is_dtor)
        return false;
    else if (a->quals.is_const != b->quals.is_const ||
             a->quals.is_volatile != b->quals.is_volatile ||
             a->quals.lv_ref != b->quals.lv_ref ||
             a->quals.rv_ref != b->quals.rv_ref)
        return false;

    bool check_names = !a->is_op_overload && !a->is_tor;
    if (check_names && strcmp(a->name, b->name))
        return false;

    return are_params_same(a, b);
}

static bool are_idents_equiv(const struct midsema_Ident *a,
                             const struct midsema_Ident *b)
{
    if (a->type == MIDSEMA_IDENTTYPE_FUNC &&
        b->type == MIDSEMA_IDENTTYPE_FUNC) {
        return are_func_decls_same(&a->decl->func_decl, &b->decl->func_decl);
    }

    if (!a->name != !b->name)
        return false;
    else if (a->name && strcmp(a->name, b->name))
        return false;

    if (a->type == MIDSEMA_IDENTTYPE_FUNC &&
        b->type == MIDSEMA_IDENTTYPE_FUNC &&
        !are_func_decls_same(&a->decl->func_decl, &b->decl->func_decl))
        return false;

    return true;
}

static struct midsema_Ident *
find_ident_in_child_tmplt_scopes(const struct midsema_Scope *scope,
                                 const struct midsema_Ident *search)
{
    for (mid_isize i = 0; i < scope->childs.len; ++i) {
        auto child = scope->childs.arr[i];
        if (child->type != MIDSEMA_SCOPETYPE_TEMPLATE)
            continue;

        auto ident = midsema_tmplt_ident(&child->node->tmplt);
        if (are_idents_equiv(ident, search))
            return ident;
    }

    return NULL;
}

// finds an equivalent identifier that could cause a name collision
// only checks the scope itself and not its parents
static struct midsema_Ident *
find_ident_shallow(const struct midsema_Scope *scope,
                   const struct midsema_Ident *search)
{
    for (mid_isize i = 0; i < scope->idents.len; ++i) {
        struct midsema_Ident *ident = &scope->idents.arr[i];
        if (are_idents_equiv(ident, search))
            return ident;
    }

    struct midsema_Ident *tmplt_ident =
        find_ident_in_child_tmplt_scopes(scope, search);
    if (tmplt_ident)
        return tmplt_ident;

    return nullptr;
}

struct midsema_Ident *midsema_add_ident(struct midsema_Scope *scope,
                                        struct midsema_Ident *ident)
{
    auto old_ident = find_ident_shallow(scope, ident);
    if (old_ident)
        return old_ident;

    ident->parent = scope;
    midgen_dynpush(&scope->idents, *ident);
    return NULL;
}

struct midsema_Ident *midsema_add_ident_copy(struct midsema_Scope *scope,
                                             const struct midsema_Ident *ident,
                                             bool copy_ident_scopes,
                                             struct midast_Allocators *allocs)
{
    auto old_ident = find_ident_shallow(scope, ident);
    if (old_ident)
        return old_ident;

    auto cpy = midsema_copy_ident(ident, scope, copy_ident_scopes, allocs);
    cpy.parent = scope;
    midgen_dynpush(&scope->idents, cpy);
    return NULL;
}

int32_t midsema_add_ident_def(struct midsema_Scope *scope, const char *name,
                              struct midast_Node *def)
{
    auto ident = midsema_find_ident(scope, name);
    assert(ident);

    if (ident->def)
        return 1;

    ident->def = def;
    return 0;
}

const char *midsema_scope_name(const struct midsema_Scope *scope)
{
    const char *name =
        scope->type == MIDSEMA_SCOPETYPE_CLASS       ? scope->node->class_.name
        : scope->type == MIDSEMA_SCOPETYPE_ENUM      ? scope->node->enum_.name
        : scope->type == MIDSEMA_SCOPETYPE_NAMESPACE ? scope->node->nmspace.name
                                                     : NULL;

    return name;
}

static void
func_redeclaration_type_mismatch_err(const struct midast_FuncDecl *func,
                                     const struct midast_FuncDecl *old,
                                     struct mid_DiagVec *diags)
{
    const struct midlex_Token *tok = MIDAST_GET_START(func);

    if (midsema_func_is_ctor(func)) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, tok,
                                  "conflicting types for this constructor"));
    } else if (midsema_func_is_dtor(func)) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, tok,
                                  "conflicting types for this destructor"));
    } else if (func->is_op_overload) {
        midgen_dynpush(diags,
                       middiag_create_simple(
                           MIDDIAG_TYPE_ERROR, tok,
                           "conflicting types for this operator overload"));
    } else {
        assert(func->name);
        midgen_dynpush(
            diags, middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                         "conflicting types for function '%s'",
                                         func->name));
    }

    midgen_dynpush(diags, middiag_create_simple(
                              MIDDIAG_TYPE_NOTE, MIDAST_GET_START(old),
                              "the function was previously declared here"));
}

static struct mid_Diag
out_of_line_func_no_previous_declaration(const struct midast_FuncDecl *func)
{
    const struct midlex_Token *tok = MIDAST_GET_START(func);

    if (midsema_func_is_ctor(func)) {
        return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                     "out-of-line constructor declaration "
                                     "doesn't match any previous declarations");
    } else if (midsema_func_is_dtor(func)) {
        return middiag_create_simple(MIDDIAG_TYPE_ERROR, tok,
                                     "out-of-line destructor declaration "
                                     "doesn't match any previous declarations");
    } else if (func->is_op_overload) {
        return middiag_create_simple(
            MIDDIAG_TYPE_ERROR, tok,
            "out-of-line operator overload declaration "
            "doesn't match any previous declarations");
    } else {
        assert(func->name);
        return middiag_create_simple(
            MIDDIAG_TYPE_ERROR, tok,
            "out-of-line declaration of the function '%s' doesn't match nay "
            "previous declarations",
            func->name);
    }
}

void midsema_add_func_to_scope(struct midsema_Scope *scope,
                               struct midast_FuncDecl *func, bool is_definition,
                               struct mid_DiagVec *diags)
{
    bool is_tmplt = midast_node_is_templated(MIDAST_GET_NODE(func));
    enum midsema_IdentType type =
        is_tmplt ? MIDSEMA_IDENTTYPE_TMPLT_FUNC : MIDSEMA_IDENTTYPE_FUNC;

    struct midsema_Ident *old = midsema_add_ident(
        scope, &(struct midsema_Ident){
                   .name = func->name,
                   .decl = MIDAST_GET_NODE(func),
                   .def = is_definition ? MIDAST_GET_NODE(func) : nullptr,
                   .type = type});

    if (old) {
        if (diags &&
            !midsema_funcs_have_same_type(func, &old->decl->func_decl)) {
            func_redeclaration_type_mismatch_err(func, &old->decl->func_decl,
                                                 diags);
        }

        if (is_definition && old->def) {
            if (diags) {
                midgen_dynpush(diags, middiag_ident_redefined_err(
                                          func->name, MIDAST_GET_START(func)));
                midgen_dynpush(diags, middiag_ident_defined_here_note(
                                          func->name, old->def->start));
            }
        } else if (is_definition) {
            old->def = MIDAST_GET_NODE(func);
        }
        // if old isnt in the same scope as func then we're screwed
        assert(old->parent == midast_func_parent(func));
        func->ident_idx = old - scope->idents.arr;
    } else {
        // qualified names have to refer to an existing identifier
        if (func->has_qualified_name && diags) {
            midgen_dynpush(diags,
                           out_of_line_func_no_previous_declaration(func));
        }
        func->ident_idx = scope->idents.len - 1;

        struct midsema_Ident *new = &scope->idents.arr[func->ident_idx];
        new->func_info.default_args =
            mid_calloc(func->params.len, sizeof(*new->func_info.default_args));
    }
}

struct midsema_Ident *midsema_add_var_to_scope(struct midast_VarDecl *var,
                                               struct midsema_Scope *scope)
{
    struct midsema_Ident *old = midsema_add_ident(
        scope, &(struct midsema_Ident){.name = var->name,
                                       .decl = MIDAST_GET_NODE(var),
                                       .def = NULL,
                                       .type = var->type.squals.is_typedef
                                                   ? MIDSEMA_IDENTTYPE_TYPEDEF
                                                   : MIDSEMA_IDENTTYPE_VAR});

    if (!old)
        var->ident =
            midsema_create_identptr(&scope->idents.arr[scope->idents.len - 1]);

    return old;
}

void midsema_add_tmplt_params_to_scope(struct midsema_Scope *scope,
                                       const struct midsema_Scope *tmplt)
{
    for (mid_isize i = 0; i < tmplt->idents.len; ++i) {
        // NOTE: doing a basic data copy should be safe (i hope)
        midgen_dynpush(&scope->idents, tmplt->idents.arr[i]);
    }
}

static void copy_params_to_scope(const struct midsema_Scope *param_scope,
                                 struct midsema_Scope *dest)
{
    for (mid_isize i = 0; i < param_scope->idents.len; ++i) {
        const struct midsema_Ident *ident = &param_scope->idents.arr[i];
        assert(ident->type == MIDSEMA_IDENTTYPE_VAR);

        midgen_dynpush(&dest->idents, midsema_copy_var_ident(ident));
    }
}

struct midsema_Scope *
midsema_setup_func_def_scope(struct midast_FuncDecl *self,
                             struct midast_Allocators *allocs)
{
    struct midsema_Scope **def = &midast_func_ident(self)->func_info.def_scope;
    if (*def)
        return *def;

    *def = midsema_create_scope(midast_func_parent(self), MIDAST_GET_NODE(self),
                                allocs, MIDSEMA_SCOPETYPE_FUNC);
    // necessary to make the function parameters visible in the func body
    copy_params_to_scope(self->param_scope, *def);

    return *def;
}

void midsema_setup_lambda_def_scope(struct midast_ExprLambda *lambda,
                                    struct midsema_Scope *parent,
                                    struct midast_Allocators *allocs)
{
    lambda->body_scope = midsema_create_scope(parent, MIDAST_GET_NODE(lambda),
                                              allocs, MIDSEMA_SCOPETYPE_FUNC);
    // necessary to make the function parameters visible in the func body
    if (lambda->param_scope)
        copy_params_to_scope(lambda->param_scope, lambda->body_scope);
}

static void find_overloads(const struct midsema_Scope *scope, const char *name,
                           struct midsema_IdentPtrVec *idents)
{
    for (mid_isize i = 0; i < scope->idents.len; ++i) {
        struct midsema_Ident *ident = &scope->idents.arr[i];
        if (!ident->name || strcmp(ident->name, name))
            continue;

        if (ident->type == MIDSEMA_IDENTTYPE_FUNC)
            midgen_dynpush(idents, midsema_create_identptr(ident));
    }

    if (scope->parent)
        find_overloads(scope->parent, name, idents);
}

struct midsema_IdentPtrVec
midsema_find_overloads(const struct midsema_Scope *scope, const char *name)
{
    struct midsema_IdentPtrVec idents = {};

    find_overloads(scope, name, &idents);

    return idents;
}
