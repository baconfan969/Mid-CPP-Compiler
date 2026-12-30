#include "sema/class.h"
#include "ast/allocator.h"
#include "ast/ast.h"
#include "ast/ast_vec.h"
#include "ast/class.h"
#include "ast/expr.h"
#include "ast/expr_kind.h"
#include "ast/func_decl.h"
#include "ast/type.h"
#include "ast/var_decl.h"
#include "ast/var_decl_vec.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "literal.h"
#include "macros.h"
#include "mid_alloc.h"
#include "sema/class_lit.h"
#include "sema/expr_eval.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/init_kind.h"
#include "sema/lookup.h"
#include "sema/scope.h"
#include "sema/storage_duration.h"
#include "sema/type.h"
#include "sema/typecheck.h"
#include "sema/var.h"
#include <stddef.h>
#include <string.h>

mid_isize midsema_class_n_nonstatic_dfields(const struct midast_Class *self)
{
    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    mid_isize n = dfields.len;

    midgen_dyndeinit(&dfields);
    return n;
}

bool midsema_class_can_access_field(enum midast_ClassAccess access,
                                    enum midast_ClassAccess priviledge)
{
    switch (access) {
    case MIDAST_CLASSACCESS_PRIVATE:
        return priviledge == MIDAST_CLASSACCESS_PRIVATE;

    case MIDAST_CLASSACCESS_PROTECTED:
        return priviledge == MIDAST_CLASSACCESS_PRIVATE ||
               priviledge == MIDAST_CLASSACCESS_PROTECTED;

    case MIDAST_CLASSACCESS_PUBLIC:
        return true;
    }
}

bool midsema_class_inherits_from_base(const struct midast_Class *self,
                                      const struct midast_Class *base)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (self->bases.arr[i] == base)
            return true;
        else if (midsema_class_inherits_from_base(self->bases.arr[i], base))
            return true;
    }

    return false;
}

enum midast_ClassAccess
midsema_class_get_priviledge(const struct midast_Class *self,
                             const struct midsema_Scope *scope)
{
    scope = midsema_closest_rnce_scope_const(scope);

    for (; scope->parent;
         scope = midsema_closest_rnce_scope_const(scope->parent)) {
        if (scope->type == MIDSEMA_SCOPETYPE_ENUM)
            continue;
        else if (scope->type != MIDSEMA_SCOPETYPE_CLASS)
            break;

        assert(scope->type == MIDSEMA_SCOPETYPE_CLASS);

        if (midast_class_scope(self) == scope)
            return MIDAST_CLASSACCESS_PRIVATE;

        const struct midast_Class *scope_class = &scope->node->class_;
        if (midsema_class_inherits_from_base(scope_class, self))
            return MIDAST_CLASSACCESS_PROTECTED;
    }

    return MIDAST_CLASSACCESS_PUBLIC;
}

const char *midsema_class_nonstatic_dfield_name(const struct midast_Class *self,
                                                mid_isize idx)
{
    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    const char *name = dfields.arr[idx]->name;

    midgen_dyndeinit(&dfields);
    return name;
}

mid_isize midsema_class_nonstatic_dfield_idx(const struct midast_Class *self,
                                             const char *name)
{
    if (!name)
        return -1;

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    mid_isize i;
    for (i = 0; i < dfields.len; ++i) {
        if (dfields.arr[i]->name == name)
            break;
    }
    if (i == dfields.len)
        return -1;

    midgen_dyndeinit(&dfields);
    return i;
}

static const struct midast_Node *
get_base_child_const(const struct midast_Class *parent,
                     const struct midast_Node *child)
{
    if (child->kind == MIDAST_NODE_VAR_DECL) {
        assert(child->parent->kind == MIDAST_NODE_CLASS);

        if (child->parent != MIDAST_GET_NODE(parent)) {
            // child is part of a nested class with a built in var decl like
            // this:
            // class Parent {
            //     class Nested {
            //         ...
            //     } child;
            // };
            child = child->parent;
            assert(child->parent == MIDAST_GET_NODE(parent));
        }
    }

    return child;
}

bool midsema_class_is_field_pub(const struct midast_Class *self,
                                const struct midast_Node *child)
{
    child = get_base_child_const(self, child);

    for (mid_isize i = 0; i < self->pub_childs.len; ++i) {
        if (child == self->pub_childs.arr[i])
            return true;
    }

    return false;
}

bool midsema_class_is_field_priv(const struct midast_Class *self,
                                 const struct midast_Node *child)
{
    child = get_base_child_const(self, child);

    for (mid_isize i = 0; i < self->priv_childs.len; ++i) {
        if (child == self->priv_childs.arr[i])
            return true;
    }

    return false;
}

bool midsema_class_is_field_prot(const struct midast_Class *self,
                                 const struct midast_Node *child)
{
    child = get_base_child_const(self, child);

    for (mid_isize i = 0; i < self->prot_childs.len; ++i) {
        if (child == self->prot_childs.arr[i])
            return true;
    }

    return false;
}

enum midast_ClassAccess
midsema_class_field_access(const struct midast_Class *self,
                           const struct midast_Node *child)
{
    if (midsema_class_is_field_pub(self, child))
        return MIDAST_CLASSACCESS_PUBLIC;
    else if (midsema_class_is_field_priv(self, child))
        return MIDAST_CLASSACCESS_PRIVATE;
    else if (midsema_class_is_field_prot(self, child))
        return MIDAST_CLASSACCESS_PROTECTED;
    else
        MID_CRASH("child isn't in class");
}

static struct midast_VarDecl *
class_decl_of_name(const struct midast_Class *class, const char *name)
{
    for (mid_isize i = 0; i < class->decl_list.len; ++i) {
        struct midast_VarDecl *var = class->decl_list.arr[i];

        if (!strcmp(var->name, name))
            return var;
    }

    return nullptr;
}

struct midast_Node *midsema_class_find_field(const struct midast_Class *self,
                                             const char *name)
{
    // FIXME: check fields of anonymous union children
    //        also use scopes instead of iterating over the raw nodes

    if (!name)
        return nullptr;

    for (mid_isize i = 0; i < self->childs.len; ++i) {
        auto child = self->childs.arr[i];

        if (child->kind == MIDAST_NODE_VAR_DECL) {
            struct midast_VarDecl *inst = &child->var_decl;
            if (inst->name && !strcmp(inst->name, name))
                return MIDAST_GET_NODE(inst);
        } else if (child->kind == MIDAST_NODE_CLASS) {
            struct midast_VarDecl *inst =
                class_decl_of_name(&child->class_, name);
            if (inst)
                return MIDAST_GET_NODE(inst);
        } else if (child->kind == MIDAST_NODE_FUNC_DECL) {
            if (!child->func_decl.name)
                continue;
            if (!strcmp(child->func_decl.name, name))
                return child;
        }
    }

    return nullptr;
}

typedef bool (*VarCondition)(const struct midast_VarDecl *);
typedef bool (*FuncCondition)(const struct midast_FuncDecl *);

// used when searching for fields and deciding whether to skip or include stuff
// like static or variant members.
enum FieldDiscriminator {
    FIELD_DISCRIMINATOR_DONT_CARE,
    FIELD_DISCRIMINATOR_ONLY_TRUE,
    FIELD_DISCRIMINATOR_ONLY_FALSE,
};

static void scope_fields(const struct midsema_IdentVec *idents,
                         struct midast_NodePVec *fields, bool methods,
                         enum FieldDiscriminator static_discrim,
                         VarCondition var_cond, FuncCondition method_cond)
{
    for (mid_isize i = 0; i < idents->len; ++i) {
        const struct midsema_Ident *ident = &idents->arr[i];
        if (!ident->decl)
            continue;

        bool is_static;
        if (ident->type == MIDSEMA_IDENTTYPE_VAR && !methods) {
            struct midast_VarDecl *var = &ident->decl->var_decl;
            if (var_cond && !var_cond(var))
                continue;
            is_static = var->flags.storage == MIDSEMA_STORAGE_DURATION_STATIC;
        } else if (ident->type == MIDSEMA_IDENTTYPE_FUNC && methods) {
            struct midast_FuncDecl *method = &ident->decl->func_decl;
            if (method_cond && !method_cond(method))
                continue;
            is_static = midsema_func_is_static(&ident->decl->func_decl);
        } else {
            continue;
        }

        if (is_static) {
            if (static_discrim == FIELD_DISCRIMINATOR_ONLY_FALSE)
                continue;
        } else {
            if (static_discrim == FIELD_DISCRIMINATOR_ONLY_TRUE)
                continue;
        }

        midgen_dynpush(fields, ident->decl);
    }
}

// fills up fields with either func decls or var decls depending on whether
// methods is true or false respectively.
// static_discrim               - if set to ONLY_FALSE, all static fields are
//                                ignored, if set to ONLY_TRUE, only static
//                                fields are included.
// variant_discrim              - if set to ONLY_FALSE, all variant fields are
//                                ignored, if set to ONLY_TRUE, only variant
//                                fields are included.
// var_cond, func_cond          - optional, conditions the fields have to pass
//                                to be included.
static void noninherited_fields(const struct midast_Class *self,
                                struct midast_NodePVec *fields, bool methods,
                                enum FieldDiscriminator static_discrim,
                                enum FieldDiscriminator variant_discrim,
                                VarCondition var_cond,
                                FuncCondition method_cond)
{
    bool check_local;
    if (self->kind == MIDAST_CLASS_UNION)
        check_local = variant_discrim != FIELD_DISCRIMINATOR_ONLY_FALSE;
    else
        check_local = variant_discrim != FIELD_DISCRIMINATOR_ONLY_TRUE;

    const struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    if (check_local)
        scope_fields(&scope->idents, fields, methods, static_discrim, var_cond,
                     method_cond);

    if (variant_discrim == FIELD_DISCRIMINATOR_ONLY_FALSE)
        return;

    for (mid_isize i = 0; i < scope->idents.len; ++i) {
        const struct midsema_Ident *ident = &scope->idents.arr[i];
        if (ident->type != MIDSEMA_IDENTTYPE_CLASS)
            continue;

        const struct midast_Class *class = &ident->def->class_;
        if (!class)
            continue;
        if (!midsema_class_is_anonymous_union(self))
            continue;

        noninherited_fields(class, fields, methods, static_discrim,
                            variant_discrim, var_cond, method_cond);
    }
}

// static_discrim               - if set to ONLY_FALSE, all static fields are
//                                ignored, if set to ONLY_TRUE, only static
//                                fields are included.
// variant_discrim              - if set to ONLY_FALSE, all variant fields are
//                                ignored, if set to ONLY_TRUE, only variant
//                                fields are included.
// cond                         - optional, a condition the fields have to pass
//                                to be included.
static void noninherited_dfields(const struct midast_Class *self,
                                 struct midast_VarDeclPVec *dfields,
                                 enum FieldDiscriminator static_discrim,
                                 enum FieldDiscriminator variant_discrim,
                                 VarCondition cond)
{
    struct midast_NodePVec nodes = {
        .arr = (struct midast_Node **)dfields->arr,
        .len = dfields->len,
        .cap = dfields->cap,
    };

    noninherited_fields(self, &nodes, false, static_discrim, variant_discrim,
                        cond, nullptr);

    *dfields = (struct midast_VarDeclPVec){
        .arr = (struct midast_VarDecl **)nodes.arr,
        .len = nodes.len,
        .cap = nodes.cap,
    };
}

// static_discrim               - if set to ONLY_FALSE, all static fields are
//                                ignored, if set to ONLY_TRUE, only static
//                                fields are included.
// cond                         - optional, a condition the fields have to pass
//                                to be included.
static void noninherited_methods(const struct midast_Class *self,
                                 struct midast_FuncDeclPVec *methods,
                                 enum FieldDiscriminator static_discrim,
                                 FuncCondition cond)
{
    struct midast_NodePVec nodes = {
        .arr = (struct midast_Node **)methods->arr,
        .len = methods->len,
        .cap = methods->cap,
    };

    noninherited_fields(self, &nodes, false, static_discrim,
                        FIELD_DISCRIMINATOR_DONT_CARE, nullptr, cond);

    *methods = (struct midast_FuncDeclPVec){
        .arr = (struct midast_FuncDecl **)nodes.arr,
        .len = nodes.len,
        .cap = nodes.cap,
    };
}

struct midast_VarDeclPVec
midsema_class_noninherited_nonstatic_dfields(const struct midast_Class *self)
{
    struct midast_VarDeclPVec dfields = {};
    noninherited_dfields(self, &dfields, FIELD_DISCRIMINATOR_ONLY_FALSE,
                         FIELD_DISCRIMINATOR_DONT_CARE, nullptr);
    return dfields;
}

// static_discrim               - if set to ONLY_FALSE, all static fields are
//                                ignored, if set to ONLY_TRUE, only static
//                                fields are included.
// variant_discrim              - if set to ONLY_FALSE, all variant fields are
//                                ignored, if set to ONLY_TRUE, only variant
//                                fields are included.
// cond                         - optional, a condition the fields have to pass
//                                to be included.
static void get_dfields(const struct midast_Class *self,
                        struct midast_VarDeclPVec *dfields,
                        enum FieldDiscriminator static_discrim,
                        enum FieldDiscriminator variant_discrim,
                        VarCondition cond)
{
    noninherited_dfields(self, dfields, static_discrim, variant_discrim, cond);

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        get_dfields(self->bases.arr[i], dfields, static_discrim,
                    variant_discrim, cond);
    }
}

// static_discrim               - if set to ONLY_FALSE, all static fields are
//                                ignored, if set to ONLY_TRUE, only static
//                                fields are included.
// cond                         - optional, a condition the fields have to pass
//                                to be included.
static void get_methods(const struct midast_Class *self,
                        struct midast_FuncDeclPVec *methods,
                        enum FieldDiscriminator static_discrim,
                        FuncCondition cond)
{
    noninherited_methods(self, methods, static_discrim, cond);

    for (mid_isize i = 0; i < self->bases.len; ++i)
        get_methods(self->bases.arr[i], methods, static_discrim, cond);
}

struct midast_VarDeclPVec
midsema_class_nonstatic_dfields(const struct midast_Class *self)
{
    struct midast_VarDeclPVec dfields = {};

    get_dfields(self, &dfields, FIELD_DISCRIMINATOR_ONLY_FALSE,
                FIELD_DISCRIMINATOR_DONT_CARE, nullptr);

    return dfields;
}

struct midast_VarDeclPVec
midsema_class_variant_fields(const struct midast_Class *self)
{
    struct midast_VarDeclPVec dfields = {};

    get_dfields(self, &dfields, FIELD_DISCRIMINATOR_ONLY_FALSE,
                FIELD_DISCRIMINATOR_ONLY_TRUE, nullptr);

    return dfields;
}

struct midast_VarDeclPVec
midsema_class_nonvariant_nonstatic_dfields(const struct midast_Class *self)
{
    struct midast_VarDeclPVec dfields = {};

    get_dfields(self, &dfields, FIELD_DISCRIMINATOR_ONLY_FALSE,
                FIELD_DISCRIMINATOR_ONLY_FALSE, nullptr);

    return dfields;
}

// returns NULL if there are multiple
struct midast_FuncDecl *
midsema_class_default_ctor(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = {};

    noninherited_methods(self, &ctors, FIELD_DISCRIMINATOR_ONLY_FALSE,
                         midsema_func_is_default_ctor);

    struct midast_FuncDecl *ret;
    if (ctors.len == 1)
        ret = ctors.arr[0];
    else
        ret = nullptr; // either there are no default ctors or there are several

    midgen_dyndeinit(&ctors);

    return ret;
}

struct midast_FuncDeclPVec midsema_class_ctors(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = {};

    get_methods(self, &ctors, FIELD_DISCRIMINATOR_ONLY_FALSE,
                midsema_func_is_ctor);

    return ctors;
}

static bool is_implicit_ctor(const struct midast_FuncDecl *func)
{
    return !func->quals.is_explicit && midsema_func_is_ctor(func);
}

struct midast_FuncDeclPVec
midsema_class_implicit_ctors(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = {};

    get_methods(self, &ctors, FIELD_DISCRIMINATOR_ONLY_FALSE, is_implicit_ctor);

    return ctors;
}

struct midast_FuncDeclPVec
midsema_class_copy_ctors(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = {};

    noninherited_methods(self, &ctors, FIELD_DISCRIMINATOR_ONLY_FALSE,
                         midsema_func_is_copy_ctor);

    return ctors;
}

struct midast_FuncDeclPVec
midsema_class_move_ctors(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = {};

    noninherited_methods(self, &ctors, FIELD_DISCRIMINATOR_ONLY_FALSE,
                         midsema_func_is_move_ctor);

    return ctors;
}

static bool is_move_or_copy_ctor(const struct midast_FuncDecl *func)
{
    return midsema_func_is_move_ctor(func) || midsema_func_is_copy_ctor(func);
}

struct midast_FuncDeclPVec
midsema_class_move_and_copy_ctors(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = {};

    noninherited_methods(self, &ctors, FIELD_DISCRIMINATOR_ONLY_FALSE,
                         is_move_or_copy_ctor);

    return ctors;
}

struct midast_FuncDecl *midsema_class_dtor(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec dtors = {};

    noninherited_methods(self, &dtors, FIELD_DISCRIMINATOR_ONLY_FALSE,
                         midsema_func_is_dtor);

    // there may be multiple due to whatever wonky stuff the user's tried to do
    struct midast_FuncDecl *ret = dtors.len > 0 ? dtors.arr[0] : nullptr;

    midgen_dyndeinit(&dtors);
    return ret;
}

bool midsema_class_has_explicit_ctors(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool ret = false;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (ctors.arr[i]->quals.is_explicit) {
            ret = true;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return ret;
}

bool midsema_class_has_user_provided_ctors(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool ret = false;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (midsema_func_is_user_provided(ctors.arr[i])) {
            ret = true;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return ret;
}

bool midsema_class_has_user_provided_dtor(const struct midast_Class *self)
{
    const struct midast_FuncDecl *dtor = midsema_class_dtor(self);
    if (!dtor)
        return false;
    else
        return midsema_func_is_user_provided(dtor);
}

bool midsema_class_has_trivial_dtor(const struct midast_Class *self)
{
    const struct midast_FuncDecl *dtor = midsema_class_dtor(self);
    if (!dtor)
        return true;

    if (midsema_func_is_user_provided(dtor))
        return false;
    if (dtor->quals.is_virtual)
        return false;

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!midsema_class_has_trivial_dtor(self->bases.arr[i]))
            return false;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_VarDecl *field = dfields.arr[i];
        if (!midsema_type_has_trivial_dtor(&field->type)) {
            midgen_dyndeinit(&dfields);
            return false;
        }
    }

    midgen_dyndeinit(&dfields);
    return true;
}

static bool
all_fields_are_constexpr_in_class_inited(const struct midast_Class *self)
{
    bool ret = true;
    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midast_VarDecl *field = dfields.arr[i];
        if (!midsema_var_is_constexpr_inited(field)) {
            ret = false;
            goto end;
        }
    }

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!all_fields_are_constexpr_in_class_inited(self->bases.arr[i])) {
            ret = false;
            goto end;
        }
    }

end:
    midgen_dyndeinit(&dfields);
    return ret;
}

bool midsema_class_is_default_constructible(const struct midast_Class *self,
                                            enum midast_ClassAccess priviledge)
{
    struct midast_FuncDecl *ctor = midsema_class_default_ctor(self);
    if (!ctor || ctor->quals.is_delete)
        return false;

    enum midast_ClassAccess access =
        midsema_class_field_access(self, MIDAST_GET_NODE(ctor));
    return midsema_class_can_access_field(access, priviledge);
}

bool midsema_class_is_constexpr_default_constructible(
    const struct midast_Class *self, enum midast_ClassAccess priviledge)
{
    if (midsema_class_has_constexpr_default_ctor(self))
        return midsema_class_is_default_constructible(self, priviledge);

    if (!midsema_class_is_literal(self))
        return false;

    if (!all_fields_are_constexpr_in_class_inited(self))
        return false;

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!midsema_class_is_constexpr_default_constructible(
                self->bases.arr[i], priviledge))
            return false;
    }

    return true;
}

bool midsema_class_is_constexpr_value_constructible(
    const struct midast_Class *self, enum midast_ClassAccess priviledge)
{
    if (!midsema_class_has_user_provided_default_ctor(self))
        return true;

    return midsema_class_is_constexpr_default_constructible(self, priviledge);
}

static bool first_variant_memb_is_const_def_ctorible(
    const struct midast_VarDeclPVec *dfields, const struct midsema_Scope *scope)
{
    if (dfields->len == 0)
        return false;

    const struct midast_VarDecl *field = dfields->arr[0];
    if (field->init_kind != MIDSEMA_INIT_DEFAULT_INIT)
        return true;

    return midsema_type_is_const_default_constructible(&field->type, scope);
}

bool midsema_class_is_const_default_constructible(
    const struct midast_Class *self, enum midast_ClassAccess priviledge)
{
    if (!midsema_class_has_default_ctor(self))
        return false;
    if (midsema_class_has_user_provided_default_ctor(self))
        return midsema_class_is_default_constructible(self, priviledge);

    const struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    struct midast_VarDeclPVec dfields =
        midsema_class_noninherited_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_VarDecl *field = dfields.arr[i];

        bool has_init = field->init_kind != MIDSEMA_INIT_DEFAULT_INIT &&
                        field->init_kind != MIDSEMA_INIT_ERROR;

        if (has_init)
            continue;
        else if (midsema_type_is_const_default_constructible(&field->type,
                                                             scope))
            continue;

        goto failure;
    }

    if (self->kind == MIDAST_CLASS_UNION &&
        !first_variant_memb_is_const_def_ctorible(&dfields, scope)) {
        goto failure;
    } else if (self->kind != MIDAST_CLASS_UNION) {
        for (mid_isize i = 0; i < dfields.len; ++i) {
            const struct midast_VarDecl *field = dfields.arr[i];

            if (!midsema_type_is_union(&field->type))
                continue;

            struct midast_VarDeclPVec union_dfields =
                midsema_class_noninherited_nonstatic_dfields(self);

            bool failed = !first_variant_memb_is_const_def_ctorible(
                &union_dfields, scope);

            midgen_dyndeinit(&union_dfields);
            if (failed)
                goto failure;
        }

        for (mid_isize i = 0; i < self->bases.len; ++i) {
            if (!midsema_class_is_const_default_constructible(
                    self->bases.arr[i], priviledge))
                goto failure;
        }
    }

    midgen_dyndeinit(&dfields);
    return true;

failure:
    midgen_dyndeinit(&dfields);
    return false;
}

bool midsema_class_is_const_value_constructible(
    const struct midast_Class *self, enum midast_ClassAccess priviledge)
{
    if (!midsema_class_has_user_provided_default_ctor(self))
        return true;

    return midsema_class_is_const_default_constructible(self, priviledge);
}

static bool
union_has_nonvolatile_literal_variant(const struct midast_Class *self)
{
    assert(self->kind == MIDAST_CLASS_UNION);

    bool ret = false;

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_VarDecl *field = dfields.arr[i];

        if (field->type.dquals.arr[0].is_volatile)
            continue;

        if (midsema_type_is_literal(&field->type)) {
            ret = true;
            goto end;
        }
    }

end:
    midgen_dyndeinit(&dfields);
    return ret;
}

static bool is_literal_nonunion_aggr_case(const struct midast_Class *self)
{
    // the class is a literal if each of its anonymous union members:
    //    has no variant member
    // or
    //    has at least one variant member of non-volatile literal type

    for (mid_isize i = 0; i < self->childs.len; ++i) {
        const struct midast_Node *child = self->childs.arr[i];
        if (child->kind != MIDAST_NODE_CLASS)
            continue;
        const struct midast_Class *union_ = &child->class_;
        if (union_->kind != MIDAST_CLASS_UNION)
            continue;

        if (union_->name)
            continue;

        if (midsema_union_has_variant_member(union_))
            return false;
        if (!union_has_nonvolatile_literal_variant(union_))
            return false;
    }

    return true;
}

static bool is_literal_default_case(const struct midast_Class *self)
{
    // self must have at least one constexpr ctor that is not a copy or move
    // ctor

    // a constexpr default ctor can be implicitly generated
    if (all_fields_are_constexpr_in_class_inited(self))
        return true;

    struct midast_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool res = false;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        const struct midast_FuncDecl *ctor = ctors.arr[i];
        if (!ctor->quals.is_constexpr)
            continue;

        if (!midsema_func_is_copy_ctor(ctor) &&
            !midsema_func_is_move_ctor(ctor)) {
            res = true;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return res;
}

static bool all_nonstatic_nonvariant_fields_are_nonvolatile_literal(
    const struct midast_Class *self)
{
    bool ret = true;
    struct midast_VarDeclPVec dfields =
        midsema_class_nonvariant_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_VarDecl *field = dfields.arr[i];

        if (field->type.dquals.arr[0].is_volatile ||
            !midsema_type_is_literal(&field->type)) {
            ret = false;
            goto end;
        }
    }

end:
    midgen_dyndeinit(&dfields);
    return ret;
}

bool midsema_class_is_literal(const struct midast_Class *self)
{
    if (self->virt_bases.len > 0)
        return false;
    if (!midsema_class_has_trivial_dtor(self))
        return false;

    bool is_union = self->kind == MIDAST_CLASS_UNION;

    if (!all_nonstatic_nonvariant_fields_are_nonvolatile_literal(self))
        return false;

    // every base class also has to be a literal type
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!midsema_class_is_literal(self->bases.arr[i]))
            return false;
    }

    bool is_aggr = midsema_class_is_aggregate(self);

    if (is_union && is_aggr)
        return midsema_union_has_variant_member(self) ||
               union_has_nonvolatile_literal_variant(self);
    else if (is_aggr)
        return is_literal_nonunion_aggr_case(self);
    else
        return is_literal_default_case(self);
}

static bool
has_direct_nonstatic_data_membs_of_access(const struct midast_Class *self,
                                          enum midast_ClassAccess search_access)
{
    bool ret = false;
    struct midast_VarDeclPVec dfields =
        midsema_class_noninherited_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midast_VarDecl *field = dfields.arr[i];

        if (field->flags.storage == MIDSEMA_STORAGE_DURATION_STATIC)
            continue;

        enum midast_ClassAccess access =
            midsema_class_field_access(self, MIDAST_GET_NODE(field));
        if (access == search_access) {
            ret = true;
            goto end;
        }
    }

end:
    midgen_dyndeinit(&dfields);
    return ret;
}

static bool
has_direct_nonstatic_priv_data_membs(const struct midast_Class *self)
{
    return has_direct_nonstatic_data_membs_of_access(
        self, MIDAST_CLASSACCESS_PRIVATE);
}

static bool
has_direct_nonstatic_prot_data_membs(const struct midast_Class *self)
{
    return has_direct_nonstatic_data_membs_of_access(
        self, MIDAST_CLASSACCESS_PROTECTED);
}

// ignores static members
static bool has_default_memb_initializers(const struct midast_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (has_default_memb_initializers(self->bases.arr[i]))
            return true;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool ret = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_VarDecl *field = dfields.arr[i];

        if (field->init_kind != MIDSEMA_INIT_DEFAULT_INIT &&
            field->init_kind != MIDSEMA_INIT_ERROR) {
            ret = true;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return ret;
}

bool midsema_class_is_aggregate(const struct midast_Class *self)
{
    if (midsema_class_has_user_provided_ctors(self))
        return false;
    if (midsema_class_has_inherited_ctors(self))
        return false;
    if (midsema_class_has_explicit_ctors(self))
        return false;

    if (self->bases.len > 0)
        return false;

    if (has_direct_nonstatic_priv_data_membs(self))
        return false;
    if (has_direct_nonstatic_prot_data_membs(self))
        return false;

    if (midsema_class_has_virt_methods(self))
        return false;

    if (has_default_memb_initializers(self))
        return false;

    return true;
}

bool midsema_class_has_inherited_ctors(const struct midast_Class *self)
{
    // TODO: implement this when i add inheriting constructors in the first
    //       place
    (void)self;
    return false;
}

bool midsema_class_has_virt_methods(const struct midast_Class *self)
{
    for (mid_isize i = 0; i < self->childs.len; ++i) {
        const struct midast_Node *child = self->childs.arr[i];
        if (child->kind != MIDAST_NODE_FUNC_DECL)
            continue;
        const struct midast_FuncDecl *func = &child->func_decl;

        if (func->quals.is_virtual)
            return true;
    }

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (midsema_class_has_virt_methods(self->bases.arr[i]))
            return true;
    }

    return false;
}

bool midsema_union_has_variant_member(const struct midast_Class *self)
{
    assert(self->kind == MIDAST_CLASS_UNION);

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool has_field = dfields.len > 0;

    midgen_dyndeinit(&dfields);

    return has_field;
}

bool midsema_class_has_default_ctor(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = midsema_class_ctors(self);
    // FIXME: check if class is implicitly default constructible
    if (ctors.len == 0)
        return true;

    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (midsema_func_is_default_ctor(ctors.arr[i]))
            return !ctors.arr[i]->quals.is_delete;
        else if (midsema_func_is_user_provided(ctors.arr[i]))
            break;
    }

    return false;
}

static bool class_type_has_trivial_default_ctor(const struct midast_Type *type)
{
    assert(midsema_type_is_class(type));

    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->kind == MIDAST_NODE_CLASS);

    return midsema_class_has_trivial_default_ctor(&ident->def->class_);
}

bool midsema_class_is_trivially_constructible(const struct midast_Class *self)
{
    // TODO: make sure there are no virtual base classes once i add those

    if (midsema_class_has_virt_methods(self))
        return false;
    if (has_default_memb_initializers(self))
        return false;

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!midsema_class_has_trivial_default_ctor(self->bases.arr[i]))
            return false;
    }

    if (self->kind == MIDAST_CLASS_UNION)
        return true;

    struct midast_VarDeclPVec dfields =
        midsema_class_nonvariant_nonstatic_dfields(self);

    bool ret = true;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midast_VarDecl *field = dfields.arr[i];

        if (midsema_type_is_class(&field->type) &&
            !class_type_has_trivial_default_ctor(&field->type)) {
            ret = false;
            goto end;
        } else if (midsema_type_is_array(&field->type) &&
                   !class_type_has_trivial_default_ctor(
                       &field->type.array->elem)) {
            return false;
            goto end;
        }
    }

end:
    midgen_dyndeinit(&dfields);
    return ret;
}

bool midsema_class_can_value_init(const struct midast_Class *self,
                                  enum midast_ClassAccess priviledge)
{
    return midsema_class_is_default_constructible(self, priviledge);
}

bool midsema_class_has_user_provided_default_ctor(
    const struct midast_Class *self)
{
    if (!midsema_class_has_default_ctor(self))
        return false;

    const struct midast_FuncDecl *ctor = midsema_class_default_ctor(self);
    return ctor && midsema_func_is_user_provided(ctor);
}

bool midsema_class_is_ctor_trivial(const struct midast_FuncDecl *ctor)
{
    assert(midsema_func_is_ctor(ctor));

    if (!ctor->quals.is_default)
        return false;

    const struct midast_Node *class_node = MIDAST_GET_PARENT(ctor);
    assert(class_node->kind == MIDAST_NODE_CLASS);

    return midsema_class_is_trivially_constructible(&class_node->class_);
}

bool midsema_class_has_trivial_default_ctor(const struct midast_Class *self)
{
    if (!midsema_class_has_default_ctor(self))
        return false;

    return midsema_class_is_trivially_constructible(self);
}

static bool default_init_class_inst(const struct midast_VarDecl *inst,
                                    struct midlit_Value *out_val)
{
    struct midast_Class *inst_class =
        &midsema_deref_identptr(&inst->type.named)->def->class_;

    assert(inst_class->kind != MIDAST_CLASS_UNION);
    out_val->raw_kind = MIDLIT_VALUE_STRUCT;
    return midsema_constexpr_default_init_struct(inst_class,
                                                 &out_val->raw_v.struct_);
}

static bool get_default_memb_init_value(const struct midast_Class *self,
                                        const char *name,
                                        struct midlit_Value *out_val)
{
    const struct midast_Node *field = midsema_class_find_field(self, name);
    assert(field);

    if (field->kind != MIDAST_NODE_VAR_DECL)
        return false;

    const struct midast_VarDecl *inst = &field->var_decl;

    // TODO: add support for calling constructors for a field's default value
    if (inst->uses_init_list) {
        MID_CRASH("calling constructors for a field's default value isn't "
                  "supported yet");
    } else if (inst->init.expr) {
        if (!inst->init.expr->constant)
            return false;
        bool failed;
        *out_val = midsema_eval_expr(inst->init.expr, midast_class_scope(self),
                                     &failed, midsema_type_is_ref(&inst->type));
        assert(!failed);
    } else {
        // primitive types without an explicit initalizer are undefined
        if (!midsema_type_is_class(&inst->type))
            return false;

        return default_init_class_inst(inst, out_val);
    }

    return true;
}

// returns whether or not the function succeeded.
// out_val              - required
static bool get_default_ctor_init_list_value(const struct midast_Class *self,
                                             const char *name,
                                             struct midlit_Value *out_val)
{
    const struct midast_FuncDecl *ctor = midsema_class_default_ctor(self);
    if (!ctor || !ctor->quals.is_constexpr)
        return false;

    const struct midsema_Scope *scope =
        midsema_deref_identptr(&ctor->ident)->func_info.def_scope;
    if (!scope)
        return false;

    for (mid_isize i = 0; i < ctor->memb_inits.len; ++i) {
        const struct midast_CtorMemberInit *init = ctor->memb_inits.arr[i];

        if (!strcmp(init->name, name)) {
            bool failed;
            *out_val = midsema_eval_ctor_memb_init(init, scope, &failed);
            return !failed;
        }
    }

    return false;
}

bool midsema_class_field_default_value(const struct midast_Class *self,
                                       const char *name,
                                       struct midlit_Value *out_val)
{
    if (get_default_ctor_init_list_value(self, name, out_val))
        return true;

    return get_default_memb_init_value(self, name, out_val);
}

bool midsema_class_has_constexpr_default_ctor(const struct midast_Class *self)
{
    const struct midast_FuncDecl *ctor = midsema_class_default_ctor(self);
    return ctor && !ctor->quals.is_delete && ctor->quals.is_constexpr;
}

bool midsema_class_field_is_nonstatic_data_memb(const struct midast_Class *self,
                                                const char *name)
{
    const struct midast_Node *node = midsema_class_find_field(self, name);
    if (!node || node->kind != MIDAST_NODE_VAR_DECL)
        return false;

    return !node->var_decl.type.squals.is_static;
}

static bool type_is_of_class(const struct midast_Type *type,
                             const struct midast_Class *class_)
{
    if (!midsema_type_is_class(type))
        return false;

    return midsema_are_identptrs_eq(&type->named, &class_->ident);
}

static bool can_access_field(const struct midast_Class *self,
                             const struct midast_Node *field,
                             enum midast_ClassAccess priviledge)
{
    enum midast_ClassAccess access = midsema_class_field_access(self, field);
    return midsema_class_can_access_field(access, priviledge);
}

// returns true if the field could be access, false otherwise. automatically
// logs an error on failure if diags is provided.
// tok                      - token to use for diagnostics.
// diags                    - optional.
static bool check_field_access(const struct midast_Class *self,
                               const struct midast_Node *field,
                               enum midast_ClassAccess priviledge,
                               const struct midlex_Token *tok,
                               struct mid_DiagVec *diags)
{
    if (!can_access_field(self, field, priviledge)) {
        if (diags) {
            midgen_dynpush(diags,
                           middiag_field_not_visible_err(
                               midsema_class_field_access(self, field), tok));
            midgen_dynpush(diags,
                           middiag_field_declared_here_note(field->start));
        }
        return false;
    } else {
        return true;
    }
}

// src_tok              - only used if diags is provided.
// diags                - optional.
static bool can_convert_from(const struct midast_Class *self,
                             const struct midast_Type *src_type,
                             enum midast_ExprValueCat src_val_cat,
                             const struct midlex_Token *src_tok,
                             struct midast_FuncDecl **out_conversion_func,
                             const struct midsema_Scope *scope,
                             struct mid_DiagVec *diags, bool only_implicit)
{
    if (out_conversion_func)
        *out_conversion_func = nullptr;

    if (type_is_of_class(src_type, self))
        return true;

    struct midast_FuncDeclPVec ctors = only_implicit
                                           ? midsema_class_implicit_ctors(self)
                                           : midsema_class_ctors(self);

    struct midast_Expr *arg =
        &(struct midast_Expr){.ret = *src_type, .val_cat = src_val_cat};

    bool ambiguous;
    struct midast_FuncDecl *best = midsema_best_viable_func(
        &(struct midast_ExprSpan){.arr = &arg, .len = 1}, scope, &ctors,
        nullptr, false, &ambiguous);

    midgen_dyndeinit(&ctors);

    if (ambiguous && diags) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, src_tok,
                                  "ambiguous converting constructor call"));
    }

    if (!best)
        return false;

    if (out_conversion_func)
        *out_conversion_func = best;
    return !best->quals.is_delete &&
           check_field_access(self, MIDAST_GET_NODE(best),
                              midsema_class_get_priviledge(self, scope),
                              src_tok, diags);
}

bool midsema_class_can_implicit_convert_from_ex(
    const struct midast_Class *self, const struct midast_Type *src_type,
    enum midast_ExprValueCat src_val_cat, const struct midlex_Token *src_tok,
    struct midast_FuncDecl **out_conversion_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    return can_convert_from(self, src_type, src_val_cat, src_tok,
                            out_conversion_func, scope, diags, true);
}

bool midsema_class_can_implicit_convert_from(
    const struct midast_Class *self, const struct midast_Expr *src,
    struct midast_FuncDecl **out_conversion_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    return midsema_class_can_implicit_convert_from_ex(
        self, &src->ret, src->val_cat, MIDAST_GET_START(src),
        out_conversion_func, scope, diags);
}

bool midsema_class_can_explicit_convert_from_ex(
    const struct midast_Class *self, const struct midast_Type *src_type,
    enum midast_ExprValueCat src_val_cat, const struct midlex_Token *src_tok,
    struct midast_FuncDecl **out_conversion_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    return can_convert_from(self, src_type, src_val_cat, src_tok,
                            out_conversion_func, scope, diags, false);
}

bool midsema_class_can_explicit_convert_from(
    const struct midast_Class *self, const struct midast_Expr *src,
    struct midast_FuncDecl **out_conversion_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    return midsema_class_can_explicit_convert_from_ex(
        self, &src->ret, src->val_cat, MIDAST_GET_START(src),
        out_conversion_func, scope, diags);
}

bool midsema_class_can_copy_init_ex(const struct midast_Class *self,
                                    const struct midast_Type *src_type,
                                    enum midast_ExprValueCat src_val_cat,
                                    const struct midlex_Token *src_tok,
                                    struct midast_FuncDecl **out_ctor,
                                    const struct midsema_Scope *scope,
                                    struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    struct midast_FuncDeclPVec ctors = midsema_class_move_and_copy_ctors(self);

    struct midast_Expr *arg =
        &(struct midast_Expr){.ret = *src_type, .val_cat = src_val_cat};

    bool ambiguous;
    struct midast_FuncDecl *best = midsema_best_viable_func(
        &(struct midast_ExprSpan){.arr = &arg, .len = 1}, scope, &ctors,
        nullptr, false, &ambiguous);

    midgen_dyndeinit(&ctors);

    if (ambiguous && diags) {
        midgen_dynpush(
            diags, middiag_create_simple(MIDDIAG_TYPE_ERROR, src_tok,
                                         "ambiguous copy constructor call"));
    }

    if (!best)
        return false;

    if (out_ctor)
        *out_ctor = best;
    return !best->quals.is_delete &&
           check_field_access(self, MIDAST_GET_NODE(best),
                              midsema_class_get_priviledge(self, scope),
                              src_tok, diags);
}

bool midsema_class_can_copy_init(const struct midast_Class *self,
                                 const struct midast_Expr *src,
                                 struct midast_FuncDecl **out_ctor,
                                 const struct midsema_Scope *scope,
                                 struct mid_DiagVec *diags)
{
    return midsema_class_can_copy_init_ex(self, &src->ret, src->val_cat,
                                          MIDAST_GET_START(src), out_ctor,
                                          scope, diags);
}

bool midsema_class_can_copy_assign_ex(const struct midast_Class *self,
                                      const struct midast_Type *src_type,
                                      enum midast_ExprValueCat src_val_cat,
                                      const struct midlex_Token *src_tok,
                                      struct midast_FuncDecl **out_func,
                                      const struct midsema_Scope *scope,
                                      struct mid_DiagVec *diags)
{
    if (out_func)
        *out_func = nullptr;

    struct midast_Expr *arg =
        &(struct midast_Expr){.ret = *src_type, .val_cat = src_val_cat};

    bool ambiguous = false;
    struct midast_FuncDecl *best = midsema_find_op_overload(
        MIDAST_EXPR_ASSIGN, &(struct midast_ExprSpan){.arr = &arg, .len = 1},
        scope, &ambiguous);

    if (ambiguous && diags) {
        midgen_dynpush(diags,
                       middiag_create_simple(MIDDIAG_TYPE_ERROR, src_tok,
                                             "ambiguous copy assignment call"));
    }

    if (!best)
        return false;

    if (out_func)
        *out_func = best;
    return !best->quals.is_delete &&
           check_field_access(self, MIDAST_GET_NODE(best),
                              midsema_class_get_priviledge(self, scope),
                              src_tok, diags);
}

bool midsema_class_can_copy_assign(const struct midast_Class *self,
                                   const struct midast_Expr *src,
                                   struct midast_FuncDecl **out_ctor,
                                   const struct midsema_Scope *scope,
                                   struct mid_DiagVec *diags)
{
    return midsema_class_can_copy_assign_ex(self, &src->ret, src->val_cat,
                                            MIDAST_GET_START(src), out_ctor,
                                            scope, diags);
}

static struct mid_Diag
can_not_narrow_type_in_list_init_err(const struct midast_Type *dest,
                                     const struct midast_Type *src,
                                     const struct midlex_Token *tok)
{
    char *dest_str = midsema_type_to_str(dest, nullptr);
    char *src_str = midsema_type_to_str(src, nullptr);

    struct mid_Diag ret = middiag_create_simple(
        MIDDIAG_TYPE_ERROR, tok,
        "can't narrow type '%s' to '%s' in an initializer list", src_str,
        dest_str);

    free(src_str);
    free(dest_str);
    return ret;
}

// checks for narrowing conversions in an initializer list
static void check_for_narrowing_conv(const struct midast_FuncDecl *ctor,
                                     const struct midast_ExprSpan *args,
                                     const struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    bool err = false;

    for (mid_isize i = 0; i < args->len; ++i) {
        const struct midast_Type *param = &ctor->params.arr[i]->type;
        if (midsema_type_is_ref(param))
            continue;

        if (midsema_is_conv_narrowing(param, args->arr[i], scope)) {
            midgen_dynpush(diags, can_not_narrow_type_in_list_init_err(
                                      param, &args->arr[i]->ret,
                                      MIDAST_GET_START(args->arr[i])));
            err = true;
        }
    }

    if (err)
        midgen_dynpush(diags, middiag_using_this_func_note(ctor));
}

// is_list                  - true for direct list initialization, false for
//                            direct initialization.
// only_implicit            - if true, only implicit ctors are examined.
static bool can_direct_init(const struct midast_Class *self,
                            const struct midast_ExprSpan *args,
                            const struct midlex_Token *start,
                            struct midast_FuncDecl **out_ctor,
                            const struct midsema_Scope *scope,
                            struct mid_DiagVec *diags, bool is_list,
                            bool only_implicit)
{
    enum midast_ClassAccess priviledge =
        midsema_class_get_priviledge(self, scope);

    if (args->len == 0) {
        struct midast_FuncDecl *ctor = midsema_class_default_ctor(self);
        if (out_ctor)
            *out_ctor = ctor;

        if (only_implicit && ctor->quals.is_explicit)
            return false;
        return midsema_class_is_default_constructible(self, priviledge);
    }

    struct midast_FuncDeclPVec ctors = only_implicit
                                           ? midsema_class_implicit_ctors(self)
                                           : midsema_class_ctors(self);

    bool ambiguous;
    struct midast_FuncDecl *best = midsema_best_viable_func(
        args, scope, &ctors, nullptr, true, &ambiguous);

    midgen_dyndeinit(&ctors);

    if (ambiguous && diags) {
        midgen_dynpush(
            diags, middiag_create_simple(MIDDIAG_TYPE_ERROR, start,
                                         "ambiguous direct constructor call"));
    }

    if (!best)
        return false;

    if (is_list)
        check_for_narrowing_conv(best, args, scope, diags);

    if (out_ctor)
        *out_ctor = best;

    return !best->quals.is_delete &&
           check_field_access(self, MIDAST_GET_NODE(best), priviledge, start,
                              diags);
}

bool midsema_class_can_direct_init(const struct midast_Class *self,
                                   const struct midast_ExprSpan *args,
                                   const struct midlex_Token *start,
                                   struct midast_FuncDecl **out_ctor,
                                   const struct midsema_Scope *scope,
                                   struct mid_DiagVec *diags)
{
    return can_direct_init(self, args, start, out_ctor, scope, diags, false,
                           false);
}

bool midsema_class_can_implicit_direct_init(const struct midast_Class *self,
                                            const struct midast_ExprSpan *args,
                                            const struct midlex_Token *start,
                                            struct midast_FuncDecl **out_ctor,
                                            const struct midsema_Scope *scope,
                                            struct mid_DiagVec *diags)
{
    return can_direct_init(self, args, start, out_ctor, scope, diags, false,
                           true);
}

bool midsema_class_can_direct_list_init(const struct midast_Class *self,
                                        const struct midast_ExprSpan *args,
                                        const struct midlex_Token *start,
                                        struct midast_FuncDecl **out_ctor,
                                        const struct midsema_Scope *scope,
                                        struct mid_DiagVec *diags)
{
    return can_direct_init(self, args, start, out_ctor, scope, diags, true,
                           false);
}

static bool can_implicitly_decl_default_ctor(const struct midast_Class *self)
{
    if (self->is_closure || midsema_class_is_anonymous_union(self))
        return false;

    // if there are any user declared ctors then we cant implicitly declare a
    // default ctor

    struct midast_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool ret = true;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (!MIDAST_GET_IS_IMPLICIT(ctors.arr[i])) {
            ret = false;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return ret;
}

static bool can_implicitly_decl_copy_ctor(const struct midast_Class *self)
{
    if (midsema_class_is_anonymous_union(self))
        return false;

    struct midast_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool ret = true;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (!MIDAST_GET_IS_IMPLICIT(ctors.arr[i]) &&
            midsema_func_is_copy_ctor(ctors.arr[i])) {
            ret = false;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return ret;
}

static bool can_implicitly_decl_move_ctor(const struct midast_Class *self)
{
    if (self->is_closure || midsema_class_is_anonymous_union(self))
        return false;

    struct midast_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool ret = true;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (MIDAST_GET_IS_IMPLICIT(ctors.arr[i]))
            continue;

        if (midsema_func_is_copy_ctor(ctors.arr[i]) ||
            midsema_func_is_move_ctor(ctors.arr[i]) ||
            midsema_func_is_copy_assign(ctors.arr[i]) ||
            midsema_func_is_move_assign(ctors.arr[i]) ||
            midsema_func_is_dtor(ctors.arr[i])) {
            ret = false;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return ret;
}

static bool can_implicitly_decl_dtor(const struct midast_Class *self)
{
    const struct midast_FuncDecl *dtor = midsema_class_dtor(self);
    return !dtor || MIDAST_GET_IS_IMPLICIT(dtor);
}

static struct midast_FuncDecl *
create_method_node(struct midast_Class *self, struct midast_Allocators *allocs)
{
    struct midast_Node *node;
    midgen_bumpmalloc(&allocs->ast, &node);

    *node = (struct midast_Node){
        .parent = MIDAST_GET_NODE(self),
        .start = MIDAST_GET_START(self),
        .kind = MIDAST_NODE_FUNC_DECL,
        .is_implicit = true,
    };

    midgen_dynpush(&self->childs, node);
    midgen_dynpush(&self->pub_childs, node);

    return &node->func_decl;
}

static bool field_is_variant(const struct midast_VarDecl *field)
{
    if (midsema_is_identptr_null(&field->ident))
        return false;

    const struct midast_Class *parent =
        &midsema_deref_identptr(&field->ident)->parent->node->class_;
    return parent->kind == MIDAST_CLASS_UNION;
}

static bool can_default_init_bases(const struct midast_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        const struct midast_Class *base = self->bases.arr[i];
        if (!midsema_class_is_default_constructible(
                base, MIDAST_CLASSACCESS_PROTECTED))
            return false;
    }

    return true;
}

bool midsema_class_implicit_default_ctor_is_deleted(
    const struct midast_Class *self)
{
    if (!can_default_init_bases(self))
        return true;

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool is_deleted = false;
    bool found_nonconst_variant = false;

    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midast_VarDecl *field = dfields.arr[i];
        bool is_variant = field_is_variant(field);

        if (is_variant && !midsema_var_is_const(field))
            found_nonconst_variant = true;

        bool brace_or_eq = midsema_var_has_brace_or_equal_init(field);

        if (is_variant &&
            !midsema_type_has_trivial_default_ctor(&field->type)) {
            is_deleted = true;
            break;
        } else if (!brace_or_eq && midsema_type_is_ref(&field->type)) {
            is_deleted = true;
            break;
        } else if (!brace_or_eq && midsema_type_is_class(&field->type)) {
            const struct midast_Class *subobj =
                &midsema_deref_identptr(&field->type.named)->def->class_;
            enum midast_ClassAccess priviledge = midsema_class_get_priviledge(
                subobj,
                midsema_deref_identptr(&self->ident)->class_info.def_scope);
            if (!subobj || !midsema_class_is_destructible(subobj, priviledge) ||
                !midsema_class_is_default_constructible(subobj, priviledge)) {
                is_deleted = true;
                break;
            }
        } else if (!is_variant && midsema_var_is_const(field) &&
                   !midsema_var_has_brace_or_equal_init(field) &&
                   !midsema_type_has_user_provided_default_ctor(&field->type)) {
            is_deleted = true;
            break;
        }
    }

    // if all variant members are const then the implicitly declared default
    // ctor is deleted
    if (midsema_class_is_union_like(self) && !found_nonconst_variant)
        is_deleted = true;

    midgen_dyndeinit(&dfields);
    return is_deleted;
}

static void implicitly_decl_default_ctor(struct midast_Class *self,
                                         struct midast_Allocators *allocs)
{
    struct midast_FuncDecl *ctor = create_method_node(self, allocs);

    struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    *ctor = (struct midast_FuncDecl){
        .ret = midsema_node_type(MIDAST_GET_NODE(self)),
        .param_scope =
            midsema_create_scope(scope, MIDAST_GET_NODE(ctor), allocs,
                                 MIDSEMA_SCOPETYPE_FUNC_PARAMS),
        .def_start = MIDAST_GET_START(self),
        .has_def = true,
        .is_tor = true};

    if (midsema_class_implicit_default_ctor_is_deleted(self))
        ctor->quals.is_delete = true;
    else
        ctor->quals.is_default = true;

    struct mid_DiagVec diags_mask = {};
    midsema_add_func_to_scope(scope, ctor, true, &diags_mask);
    midsema_typecheck_func_decl(ctor, &diags_mask);
    midsema_typecheck_func_body(ctor, allocs, &diags_mask);

    if (midsema_func_decl_constexpr_suitability(ctor) ==
        MIDSEMA_FUNC_CONSTEXPR_SUITABLE)
        ctor->quals.is_constexpr = true;

    assert(diags_mask.len == 0); // no errors or warnings should have occurred
    midgen_dyndeinit(&diags_mask, middiag_deinit);
}

// returns the definition of the class referenced by either a class type or a
// (possibly multi-dimensional) array of class type.
static struct midast_Class *
get_class_from_n_dim_arr(const struct midast_Type *type)
{
    if (midsema_type_is_class(type))
        return &midsema_deref_identptr(&type->named)->def->class_;

    assert(midsema_type_is_array(type));
    return get_class_from_n_dim_arr(&type->array->elem);
}

bool midsema_class_implicit_dtor_is_deleted(const struct midast_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!midsema_class_is_destructible(self->bases.arr[i],
                                           MIDAST_CLASSACCESS_PROTECTED))
            return true;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool deleted = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        bool variant = field_is_variant(dfields.arr[i]);
        const struct midast_Type *field = &dfields.arr[i]->type;

        if (!midsema_type_is_class(field) &&
            !midsema_type_is_n_dim_array_of_class(field))
            continue;

        const struct midast_Class *subobj = get_class_from_n_dim_arr(field);
        assert(subobj);
        if (!subobj) {
            deleted = true;
            break;
        }

        enum midast_ClassAccess priviledge = midsema_class_get_priviledge(
            subobj, midsema_deref_identptr(&self->ident)->class_info.def_scope);

        if (!midsema_class_is_destructible(subobj, priviledge)) {
            deleted = true;
            break;
        } else if (variant && !midsema_class_has_trivial_default_ctor(subobj)) {
            deleted = true;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return deleted;
}

static void implicitly_decl_dtor(struct midast_Class *self,
                                 struct midast_Allocators *allocs)
{
    struct midast_FuncDecl *ctor = create_method_node(self, allocs);

    struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    *ctor = (struct midast_FuncDecl){
        .ret = midsema_node_type(MIDAST_GET_NODE(self)),
        .param_scope =
            midsema_create_scope(scope, MIDAST_GET_NODE(ctor), allocs,
                                 MIDSEMA_SCOPETYPE_FUNC_PARAMS),
        .def_start = MIDAST_GET_START(self),
        .has_def = true,
        .is_tor = true,
        .is_dtor = true};

    if (midsema_class_implicit_dtor_is_deleted(self))
        ctor->quals.is_delete = true;
    else
        ctor->quals.is_default = true;

    struct mid_DiagVec diags_mask = {};
    midsema_add_func_to_scope(scope, ctor, true, &diags_mask);
    midsema_typecheck_func_decl(ctor, &diags_mask);
    midsema_typecheck_func_body(ctor, allocs, &diags_mask);

    if (midsema_func_decl_constexpr_suitability(ctor) ==
        MIDSEMA_FUNC_CONSTEXPR_SUITABLE)
        ctor->quals.is_constexpr = true;

    assert(diags_mask.len == 0); // no errors or warnings should have occurred
    midgen_dyndeinit(&diags_mask, middiag_deinit);
}

static bool method_is_direct_member(const struct midast_Class *self,
                                    const struct midast_FuncDecl *method)
{
    assert(midsema_func_is_method(method));

    const struct midsema_IdentPtr *parent =
        &midast_func_parent(method)->node->class_.ident;
    return midsema_are_identptrs_eq(parent, &self->ident);
}

// operation can be one of the following:
//      midsema_class_can_copy_init_ex, midsema_class_can_copy_assign_ex
struct midast_FuncDecl *get_special_op_func(
    const struct midast_Class *self, struct midast_TypeDataQual dqual,
    const struct midsema_Scope *scope, enum midast_ExprValueCat arg_val_cat,
    bool operation(const struct midast_Class *self,
                   const struct midast_Type *src_type,
                   enum midast_ExprValueCat src_val_cat,
                   const struct midlex_Token *,
                   struct midast_FuncDecl **out_ctor,
                   const struct midsema_Scope *, struct mid_DiagVec *))
{
    struct midast_Type arg = midast_create_named_type(
        self->ident, self->kind == MIDAST_CLASS_UNION ? MIDAST_TYPESPEC_UNION
                                                      : MIDAST_TYPESPEC_STRUCT);
    arg.dquals.arr[0] = dqual;

    struct midast_FuncDecl *ctor;
    bool success =
        operation(self, &arg, arg_val_cat, nullptr, &ctor, scope, nullptr);

    midast_type_deinit(&arg);
    return success ? ctor : nullptr;
}

static bool default_ctor_is_trivial(const struct midast_Class *self,
                                    const struct midast_FuncDecl *ctor)
{
    if (self->virt_bases.len > 0)
        return false;
    if (midsema_func_is_user_provided(ctor))
        return false;
    if (midsema_class_has_virt_methods(self))
        return false;
    if (has_default_memb_initializers(self))
        return false;

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        const struct midast_FuncDecl *child =
            midsema_class_default_ctor(self->bases.arr[i]);
        if (!child || !default_ctor_is_trivial(self->bases.arr[i], child))
            return false;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool trivial = true;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_Type *ftype = &dfields.arr[i]->type;
        if (!midsema_type_is_class(ftype) &&
            !midsema_type_is_array_of_class(ftype))
            continue;

        const struct midast_Class *subobj = get_class_from_n_dim_arr(ftype);
        const struct midast_FuncDecl *subobj_ctor =
            midsema_class_default_ctor(subobj);
        if (!subobj_ctor || !default_ctor_is_trivial(subobj, subobj_ctor)) {
            trivial = false;
            break;
        }
    }

    return trivial;
}

static bool special_memb_func_is_trivial(const struct midast_Class *self,
                                         const struct midast_FuncDecl *func)
{
    if (midsema_func_is_default_ctor(func))
        return default_ctor_is_trivial(self, func);

    if (self->virt_bases.len > 0)
        return false;
    if (midsema_func_is_user_provided(func))
        return false;
    if (midsema_class_has_virt_methods(self))
        return false;

    const struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    struct midast_TypeDataQual arg_dqual =
        func->params.arr[0]->type.dquals.arr[0];
    enum midast_ExprValueCat val_cat =
        midsema_func_is_copy_ctor(func) || midsema_func_is_copy_assign(func)
            ? MIDAST_EXPRVALUE_LVALUE
            : MIDAST_EXPRVALUE_PRVALUE;
    auto operation = midsema_func_is_ctor(func)
                         ? midsema_class_can_copy_init_ex
                         : midsema_class_can_copy_assign_ex;

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        struct midast_FuncDecl *child = get_special_op_func(
            self->bases.arr[i], arg_dqual, scope, val_cat, operation);

        if (!child || !method_is_direct_member(self->bases.arr[i], child) ||
            !special_memb_func_is_trivial(self->bases.arr[i], child))
            return false;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool trivial = true;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_Type *ftype = &dfields.arr[i]->type;
        if (!midsema_type_is_class(ftype) &&
            !midsema_type_is_array_of_class(ftype))
            continue;

        const struct midast_Class *subobj = get_class_from_n_dim_arr(ftype);
        struct midast_FuncDecl *child =
            get_special_op_func(subobj, arg_dqual, scope, val_cat, operation);

        if (!child || !special_memb_func_is_trivial(subobj, child)) {
            trivial = false;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return trivial;
}

// can the implicit copy-ctor copy a sub object of the given class.
// copy_dqual                   - the data qualifier of the copy ctor.
// variant_field                - is the sub object a variant field?
static bool can_copy_with_class_subobj(const struct midast_Class *self,
                                       const struct midast_Class *subobj,
                                       struct midast_TypeDataQual copy_dqual,
                                       bool variant_field)
{
    const struct midsema_Scope *self_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;
    enum midast_ClassAccess priviledge =
        midsema_class_get_priviledge(subobj, self_scope);

    if (!midsema_class_is_destructible(subobj, priviledge))
        return false;

    struct midast_FuncDecl *ctor = get_special_op_func(
        subobj, copy_dqual, self_scope, MIDAST_EXPRVALUE_LVALUE,
        midsema_class_can_copy_init_ex);

    if (!ctor)
        return false;
    return !variant_field || special_memb_func_is_trivial(subobj, ctor);
}

// can the implicit move-ctor move a sub object of the given class.
// move_dqual                   - the data qualifier of the move ctor.
// variant_field                - is the sub object a variant field?
static bool can_move_with_class_subobj(const struct midast_Class *self,
                                       const struct midast_Class *subobj,
                                       struct midast_TypeDataQual move_dqual,
                                       bool variant_field)
{
    const struct midsema_Scope *self_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;
    enum midast_ClassAccess priviledge =
        midsema_class_get_priviledge(subobj, self_scope);

    if (!midsema_class_is_destructible(subobj, priviledge))
        return false;

    struct midast_FuncDecl *ctor = get_special_op_func(
        subobj, move_dqual, self_scope, MIDAST_EXPRVALUE_PRVALUE,
        midsema_class_can_copy_init_ex);

    if (!ctor)
        return false;
    return !variant_field || special_memb_func_is_trivial(subobj, ctor);
}

// can the implicit copy-assign copy a sub object of the given class.
// copy_dqual                   - the data qualifier of the copy assignment.
// variant_field                - is the sub object a variant field?
static bool can_copy_assign_with_class_subobj(
    const struct midast_Class *self, const struct midast_Class *subobj,
    struct midast_TypeDataQual copy_dqual, bool variant_field)
{
    const struct midsema_Scope *self_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    // FIXME: do a qualified operator overload lookup instead of an unqualified
    //        one.
    struct midast_FuncDecl *func = get_special_op_func(
        subobj, copy_dqual, self_scope, MIDAST_EXPRVALUE_LVALUE,
        midsema_class_can_copy_assign_ex);

    if (!func)
        return false;
    return !variant_field || special_memb_func_is_trivial(subobj, func);
}

// can the implicit move-assign copy a sub object of the given class.
// copy_dqual                   - the data qualifier of the copy assignment.
// variant_field                - is the sub object a variant field?
static bool can_move_assign_with_class_subobj(
    const struct midast_Class *self, const struct midast_Class *subobj,
    struct midast_TypeDataQual copy_dqual, bool variant_field)
{
    const struct midsema_Scope *self_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    // FIXME: do a qualified operator overload lookup instead of an unqualified
    //        one.
    struct midast_FuncDecl *func = get_special_op_func(
        subobj, copy_dqual, self_scope, MIDAST_EXPRVALUE_XVALUE,
        midsema_class_can_copy_assign_ex);

    if (!func)
        return false;
    return !variant_field || special_memb_func_is_trivial(subobj, func);
}

static bool has_user_defined_move(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec methods = midsema_class_nonstatic_methods(self);

    bool found_move = false;
    for (mid_isize i = 0; i < methods.len; ++i) {
        if (MIDAST_GET_IS_IMPLICIT(methods.arr[i]))
            continue;

        if (midsema_func_is_move_ctor(methods.arr[i]) ||
            midsema_func_is_move_assign(methods.arr[i])) {
            found_move = true;
            break;
        }
    }

    midgen_dyndeinit(&methods);
    return found_move;
}

bool midsema_class_implicit_copy_ctor_is_deleted(
    const struct midast_Class *self, struct midast_TypeDataQual arg_dqual,
    bool implicitly_declared)
{
    if (implicitly_declared && has_user_defined_move(self))
        return true;

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!can_copy_with_class_subobj(self, self->bases.arr[i], arg_dqual,
                                        false)) {
            return true;
        }
    }

    bool deleted = false;
    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_Type *field = &dfields.arr[i]->type;
        bool variant = field_is_variant(dfields.arr[i]);

        if (field->rv_ref) {
            deleted = true;
            break;
        } else if (midsema_type_is_class(field) ||
                   midsema_type_is_n_dim_array_of_class(field)) {
            const struct midast_Class *subobj = get_class_from_n_dim_arr(field);
            if (!subobj ||
                !can_copy_with_class_subobj(self, subobj, arg_dqual, variant)) {
                deleted = true;
                break;
            }
        }
    }

    midgen_dyndeinit(&dfields);
    return deleted;
}

bool midsema_class_implicit_move_ctor_is_deleted(
    const struct midast_Class *self, struct midast_TypeDataQual arg_dqual)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!can_move_with_class_subobj(self, self->bases.arr[i], arg_dqual,
                                        false))
            return true;
    }

    bool is_deleted = false;
    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        bool variant = field_is_variant(dfields.arr[i]);
        const struct midast_Type *field = &dfields.arr[i]->type;

        if (!midsema_type_is_class(field) &&
            !midsema_type_is_n_dim_array_of_class(field))
            continue;

        const struct midast_Class *subobj = get_class_from_n_dim_arr(field);
        if (!subobj ||
            !can_move_with_class_subobj(self, subobj, arg_dqual, variant)) {
            is_deleted = true;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return is_deleted;
}

bool midsema_class_implicit_copy_assign_is_deleted(
    const struct midast_Class *self, struct midast_TypeDataQual arg_dqual,
    bool implicitly_declared)
{
    if (self->is_closure)
        return true;
    if (implicitly_declared && has_user_defined_move(self))
        return true;

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!can_copy_assign_with_class_subobj(self, self->bases.arr[i],
                                               arg_dqual, false))
            return true;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool deleted = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        bool variant = field_is_variant(dfields.arr[i]);
        const struct midast_Type *field = &dfields.arr[i]->type;

        if (midsema_type_is_ref(field)) {
            deleted = true;
            break;
        } else if (midsema_type_is_class(field) ||
                   midsema_type_is_n_dim_array_of_class(field)) {
            const struct midast_Class *subobj = get_class_from_n_dim_arr(field);
            if (!subobj || !can_copy_assign_with_class_subobj(
                               self, subobj, arg_dqual, variant)) {
                deleted = true;
                break;
            }
        } else if (field->dquals.arr[0].is_const) {
            deleted = true;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return deleted;
}

bool midsema_class_implicit_move_assign_is_deleted(
    const struct midast_Class *self, struct midast_TypeDataQual arg_dqual)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!can_copy_assign_with_class_subobj(self, self->bases.arr[i],
                                               arg_dqual, false))
            return true;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool deleted = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        bool variant = field_is_variant(dfields.arr[i]);
        const struct midast_Type *ftype = &dfields.arr[i]->type;

        if (midsema_type_is_ref(ftype)) {
            deleted = true;
            break;
        } else if (midsema_type_is_class(ftype) ||
                   midsema_type_is_n_dim_array_of_class(ftype)) {
            const struct midast_Class *subobj = get_class_from_n_dim_arr(ftype);
            if (!subobj || !can_move_assign_with_class_subobj(
                               self, subobj, arg_dqual, variant)) {
                deleted = true;
                break;
            }
        } else if (ftype->dquals.arr[0].is_const) {
            deleted = true;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return deleted;
}

static void create_func_param(const struct midast_Type *type, const char *name,
                              struct midast_FuncDecl *func,
                              struct midast_Allocators *allocs)
{
    struct midast_Node *node;
    midgen_bumpmalloc(&allocs->ast, &node);
    *node = (struct midast_Node){.parent = MIDAST_GET_NODE(func),
                                 .start = MIDAST_GET_START(func),
                                 .kind = MIDAST_NODE_VAR_DECL};

    struct midast_VarDecl *var = &node->var_decl;
    *var =
        (struct midast_VarDecl){.type = midast_copy_type(type), .name = name};

    midsema_add_var_to_scope(var, func->param_scope);

    struct mid_DiagVec diags_mask = {};
    midsema_typecheck_var_decl(var, func->param_scope, allocs, &diags_mask);

    assert(diags_mask.len == 0); // no errors or warnings should have occurred
    midgen_dyndeinit(&diags_mask, middiag_deinit);

    midgen_dynpush(&func->params, var);
}

static bool has_const_copy_ctor(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec ctors = midsema_class_copy_ctors(self);

    bool has_const = false;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        struct midast_VarDecl *param = ctors.arr[i]->params.arr[0];
        if (param->type.dquals.arr[0].is_const) {
            has_const = true;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return has_const;
}

static bool has_const_copy_assign(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec methods = midsema_class_nonstatic_methods(self);

    bool has_const = false;
    for (mid_isize i = 0; i < methods.len; ++i) {
        if (!midsema_func_is_copy_assign(methods.arr[i]))
            continue;

        struct midast_VarDecl *param = methods.arr[i]->params.arr[0];

        if (!midsema_type_is_ref(&param->type) ||
            param->type.dquals.arr[0].is_const) {
            has_const = true;
            break;
        }
    }

    midgen_dyndeinit(&methods);
    return has_const;
}

static bool is_implicitly_decl_copy_ctor_const(const struct midast_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!has_const_copy_ctor(self->bases.arr[i]))
            return false;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool is_const = true;

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_Type *field = &dfields.arr[i]->type;
        if (!midsema_type_is_class(field) &&
            !midsema_type_is_array_of_class(field))
            continue;

        const struct midast_Class *class_ =
            &midsema_deref_identptr(midsema_type_is_array(field)
                                        ? &field->array->elem.named
                                        : &field->named)
                 ->def->class_;
        if (!class_ || !has_const_copy_ctor(class_)) {
            is_const = false;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return is_const;
}

// is_copy                      - is this a copy or a move ctor
static void create_implicitly_decl_copy_ctor_param(
    struct midast_Class *self, struct midast_FuncDecl *ctor,
    struct midast_Allocators *allocs, bool is_copy)
{
    struct midast_Type param_type = midast_create_named_type(
        self->ident, self->kind == MIDAST_CLASS_UNION ? MIDAST_TYPESPEC_UNION
                                                      : MIDAST_TYPESPEC_STRUCT);

    if (is_copy) {
        param_type.lv_ref = true;
        param_type.dquals.arr[0].is_const =
            is_implicitly_decl_copy_ctor_const(self);
    } else {
        param_type.rv_ref = true;
    }

    create_func_param(&param_type, nullptr, ctor, allocs);

    midast_type_deinit(&param_type);
}

// is_copy              - if true, a copy constructor is generated,
//                        otherwise a move constructor is generated
static void implicitly_decl_copy_ctor(struct midast_Class *self,
                                      struct midast_Allocators *allocs,
                                      bool is_copy)
{
    struct midast_FuncDecl *ctor = create_method_node(self, allocs);

    struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    *ctor = (struct midast_FuncDecl){
        .ret = midsema_node_type(MIDAST_GET_NODE(self)),
        .param_scope =
            midsema_create_scope(scope, MIDAST_GET_NODE(ctor), allocs,
                                 MIDSEMA_SCOPETYPE_FUNC_PARAMS),
        .def_start = MIDAST_GET_START(self),
        .has_def = true,
        .is_tor = true};

    create_implicitly_decl_copy_ctor_param(self, ctor, allocs, is_copy);

    struct midast_TypeDataQual arg_dqual =
        ctor->params.arr[0]->type.dquals.arr[0];

    bool deleted =
        is_copy
            ? midsema_class_implicit_copy_ctor_is_deleted(self, arg_dqual, true)
            : midsema_class_implicit_move_ctor_is_deleted(self, arg_dqual);
    if (deleted)
        ctor->quals.is_delete = true;
    else
        ctor->quals.is_default = true;

    struct mid_DiagVec diags_mask = {};
    midsema_add_func_to_scope(scope, ctor, true, &diags_mask);

    midsema_typecheck_func_decl(ctor, &diags_mask);
    midsema_typecheck_func_body(ctor, allocs, &diags_mask);

    if (midsema_func_decl_constexpr_suitability(ctor) ==
        MIDSEMA_FUNC_CONSTEXPR_SUITABLE)
        ctor->quals.is_constexpr = true;

    assert(diags_mask.len == 0); // no errors or warnings should have occurred
    midgen_dyndeinit(&diags_mask, middiag_deinit);
}

static bool
is_implicitly_decl_copy_assign_const(const struct midast_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!has_const_copy_assign(self->bases.arr[i]))
            return false;
    }

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool is_const = true;

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_Type *field = &dfields.arr[i]->type;
        if (!midsema_type_is_class(field) &&
            !midsema_type_is_array_of_class(field))
            continue;

        const struct midast_Class *class_ =
            &midsema_deref_identptr(midsema_type_is_array(field)
                                        ? &field->array->elem.named
                                        : &field->named)
                 ->def->class_;
        if (!class_ || !has_const_copy_assign(class_)) {
            is_const = false;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return is_const;
}

// is_copy              - is this a copy or move assignment overload
static void create_implicitly_decl_assign_param(
    struct midast_Class *self, struct midast_FuncDecl *ctor,
    struct midast_Allocators *allocs, bool is_copy)
{
    struct midast_Type param_type = midast_create_named_type(
        self->ident, self->kind == MIDAST_CLASS_UNION ? MIDAST_TYPESPEC_UNION
                                                      : MIDAST_TYPESPEC_STRUCT);

    if (is_copy) {
        param_type.lv_ref = true;
        param_type.dquals.arr[0].is_const =
            is_implicitly_decl_copy_assign_const(self);
    } else {
        param_type.rv_ref = true;
    }

    create_func_param(&param_type, nullptr, ctor, allocs);

    midast_type_deinit(&param_type);
}

// is_copy              - if true, a copy-assign overload is generated,
//                        otherwise a move-assign overload is generated
static void implicitly_decl_assign(struct midast_Class *self,
                                   struct midast_Allocators *allocs,
                                   bool is_copy)
{
    struct midast_FuncDecl *func = create_method_node(self, allocs);

    struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    *func = (struct midast_FuncDecl){
        .ret = midsema_node_type(MIDAST_GET_NODE(self)),
        .param_scope =
            midsema_create_scope(scope, MIDAST_GET_NODE(func), allocs,
                                 MIDSEMA_SCOPETYPE_FUNC_PARAMS),
        .def_start = MIDAST_GET_START(self),
        .op_overload = MIDAST_EXPR_ASSIGN,
        .is_op_overload = true,
        .has_def = true};
    func->ret.lv_ref = true;

    create_implicitly_decl_assign_param(self, func, allocs, is_copy);

    struct midast_TypeDataQual arg_dqual =
        func->params.arr[0]->type.dquals.arr[0];

    bool is_deleted =
        is_copy
            ? midsema_class_implicit_copy_assign_is_deleted(self, arg_dqual,
                                                            true)
            : midsema_class_implicit_move_assign_is_deleted(self, arg_dqual);
    if (is_deleted)
        func->quals.is_delete = true;
    else
        func->quals.is_default = true;

    struct mid_DiagVec diags_mask = {};
    midsema_add_func_to_scope(scope, func, true, &diags_mask);
    midsema_typecheck_func_decl(func, &diags_mask);
    midsema_typecheck_func_body(func, allocs, &diags_mask);

    assert(diags_mask.len == 0); // no errors or warnings should have occurred
    midgen_dyndeinit(&diags_mask, middiag_deinit);
}

static bool can_implicitly_decl_copy_assign(const struct midast_Class *self)
{
    if (midsema_class_is_anonymous_union(self))
        return false;

    struct midast_FuncDeclPVec methods = midsema_class_nonstatic_methods(self);

    bool can_decl = true;
    for (mid_isize i = 0; i < methods.len; ++i) {
        if (MIDAST_GET_IS_IMPLICIT(methods.arr[i]))
            continue;

        if (midsema_func_is_copy_assign(methods.arr[i])) {
            can_decl = false;
            break;
        }
    }

    midgen_dyndeinit(&methods);
    return can_decl;
}

static bool can_implicitly_decl_move_assign(const struct midast_Class *self)
{
    if (self->is_closure || midsema_class_is_anonymous_union(self))
        return false;

    struct midast_FuncDeclPVec methods = midsema_class_nonstatic_methods(self);

    bool can_decl = true;
    for (mid_isize i = 0; i < methods.len; ++i) {
        if (MIDAST_GET_IS_IMPLICIT(methods.arr[i]))
            continue;

        if (midsema_func_is_dtor(methods.arr[i]) ||
            midsema_func_is_copy_assign(methods.arr[i]) ||
            midsema_func_is_copy_ctor(methods.arr[i]) ||
            midsema_func_is_move_ctor(methods.arr[i])) {
            can_decl = false;
            break;
        }
    }

    midgen_dyndeinit(&methods);
    return can_decl;
}

void midsema_class_implicitly_decl_special_memb_funcs(
    struct midast_Class *self, struct midast_Allocators *allocs)
{
    if (can_implicitly_decl_dtor(self))
        implicitly_decl_dtor(self, allocs);
    if (can_implicitly_decl_default_ctor(self))
        implicitly_decl_default_ctor(self, allocs);
    if (can_implicitly_decl_copy_ctor(self))
        implicitly_decl_copy_ctor(self, allocs, true);
    if (can_implicitly_decl_move_ctor(self))
        implicitly_decl_copy_ctor(self, allocs, false);
    if (can_implicitly_decl_copy_assign(self))
        implicitly_decl_assign(self, allocs, true);
    if (can_implicitly_decl_move_assign(self))
        implicitly_decl_assign(self, allocs, false);
}

struct midast_FuncDeclPVec
midsema_class_nonstatic_methods(const struct midast_Class *self)
{
    struct midast_FuncDeclPVec methods = {};

    get_methods(self, &methods, FIELD_DISCRIMINATOR_ONLY_FALSE, nullptr);

    return methods;
}

bool midsema_class_is_union_like(const struct midast_Class *self)
{
    if (self->kind == MIDAST_CLASS_UNION)
        return true;

    struct midast_VarDeclPVec dfields = midsema_class_nonstatic_dfields(self);

    bool union_like = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midast_VarDecl *field = dfields.arr[i];

        if (!midsema_type_is_union(&field->type))
            continue;

        bool anonymous = !midsema_deref_identptr(&field->ident)->name;
        if (anonymous) {
            union_like = true;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return union_like;
}

bool midsema_class_is_anonymous_union(const struct midast_Class *self)
{
    return !self->name && self->decl_list.len == 0 &&
           self->kind == MIDAST_CLASS_UNION;
}

bool midsema_class_is_destructible(const struct midast_Class *self,
                                   enum midast_ClassAccess priviledge)
{
    const struct midast_FuncDecl *dtor = midsema_class_dtor(self);
    if (!dtor)
        return false;

    return !dtor->quals.is_delete &&
           can_access_field(self, MIDAST_GET_NODE(dtor), priviledge);
}

static struct midast_FuncDecl *
get_accessible_method(const struct midast_Class *self,
                      const struct midast_FuncDeclPVec *methods,
                      enum midast_ClassAccess priviledge)
{
    for (mid_isize i = 0; i < methods->len; ++i) {
        if (can_access_field(self, MIDAST_GET_NODE(methods->arr[i]),
                             priviledge)) {
            return methods->arr[i];
        }
    }

    return nullptr;
}

bool midsema_class_is_copyable(const struct midast_Class *self,
                               enum midast_ClassAccess priviledge)
{
    struct midast_FuncDeclPVec ctors = midsema_class_copy_ctors(self);

    const struct midast_FuncDecl *ctor =
        get_accessible_method(self, &ctors, priviledge);

    midgen_dyndeinit(&ctors);
    return ctor != nullptr;
}

bool midsema_class_is_movable(const struct midast_Class *self,
                              enum midast_ClassAccess priviledge)
{
    struct midast_FuncDeclPVec ctors = midsema_class_move_ctors(self);

    const struct midast_FuncDecl *ctor =
        get_accessible_method(self, &ctors, priviledge);

    midgen_dyndeinit(&ctors);
    return ctor != nullptr;
}

// generates a <param_name>.<field> expression
// tok                      - the token the expr will reference.
// is_copy                  - is this a copy or a move function?
static struct midast_Expr *
create_field_expr(struct midast_Node *parent, struct midast_Class *class,
                  struct midast_VarDecl *field, const struct midlex_Token *tok,
                  bool is_copy, struct midast_Allocators *allocs)
{
    struct midast_Expr *expr = midast_create_expr_node(parent, tok, allocs);
    MIDAST_GET_IS_IMPLICIT(expr) = true;

    *expr = (struct midast_Expr){
        .info.extra_node = MIDAST_GET_NODE(class),
        .node = MIDAST_GET_NODE(field),
        .kind = MIDAST_EXPR_SPECIAL_MEMB_FUNC_PARAM_FIELD,
        .ret = midast_copy_type(&field->type),
        .val_cat = is_copy ? MIDAST_EXPRVALUE_LVALUE : MIDAST_EXPRVALUE_XVALUE,
        .typechecked = true,
    };

    return expr;
}

static void define_implicit_copy_or_move_ctor(struct midast_FuncDecl *ctor,
                                              struct midast_Allocators *allocs)
{
    struct midsema_Scope *scope = midsema_setup_func_def_scope(ctor, allocs);
    midsema_deref_identptr(&ctor->ident)->func_info.def_scope = scope;

    struct midast_Class *class = midsema_get_method_class(ctor);
    if (class->kind == MIDAST_CLASS_UNION)
        return;

    bool is_copy = midsema_func_is_copy_ctor(ctor);

    struct midast_VarDeclPVec dfields =
        midsema_class_nonvariant_nonstatic_dfields(class);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midast_VarDecl *field = dfields.arr[i];

        struct midast_Node *node;
        midgen_bumpmalloc(&allocs->ast, &node);
        *node = (struct midast_Node){.parent = MIDAST_GET_NODE(ctor),
                                     .start = MIDAST_GET_START(ctor),
                                     .kind = MIDAST_NODE_CTOR_MEMB_INIT,
                                     .is_implicit = true};

        struct midast_CtorMemberInit *init = &node->memb_init;
        midgen_dynpush(&ctor->memb_inits, init);

        init->name = field->name;
        midgen_dynpush(&init->args,
                       create_field_expr(MIDAST_GET_NODE(init), class, field,
                                         MIDAST_GET_START(ctor), is_copy,
                                         allocs));
        if (midsema_type_is_array(&field->type))
            init->init_kind = MIDSEMA_INIT_ARRAY_INIT;
    }

    struct mid_DiagVec diags_mask = {};
    midsema_typecheck_ctor_memb_init_list(ctor, allocs, &diags_mask);

    for (int i = 0; i < diags_mask.len; ++i)
        middiag_print(&diags_mask.arr[i]);
    assert(diags_mask.len == 0);

    midgen_dyndeinit(&diags_mask, middiag_deinit);
    midgen_dyndeinit(&dfields);
}

void midsema_class_define_implicit_copy_ctor(struct midast_FuncDecl *ctor,
                                             struct midast_Allocators *allocs)
{
    if (ctor->default_body_generated)
        return;
    ctor->default_body_generated = true;

    define_implicit_copy_or_move_ctor(ctor, allocs);
}

void midsema_class_define_implicit_move_ctor(struct midast_FuncDecl *ctor,
                                             struct midast_Allocators *allocs)
{
    if (ctor->default_body_generated)
        return;
    ctor->default_body_generated = true;

    define_implicit_copy_or_move_ctor(ctor, allocs);
}

void midsema_class_define_implicit_default_ctor(
    struct midast_FuncDecl *ctor, struct midast_Allocators *allocs)
{
    if (ctor->default_body_generated)
        return;
    ctor->default_body_generated = true;

    midsema_deref_identptr(&ctor->ident)->func_info.def_scope =
        midsema_setup_func_def_scope(ctor, allocs);
}

void midsema_class_define_implicit_special_memb_func(
    struct midast_FuncDecl *func, struct midast_Allocators *allocs)
{
    if (midsema_func_is_default_ctor(func))
        midsema_class_define_implicit_default_ctor(func, allocs);
    else if (midsema_func_is_copy_ctor(func))
        midsema_class_define_implicit_copy_ctor(func, allocs);
    else if (midsema_func_is_move_ctor(func))
        midsema_class_define_implicit_move_ctor(func, allocs);
}

static struct midsema_Scope *
find_closure_parent_scope(struct midsema_Scope *scope)
{
    enum midsema_ScopeType search[] = {
        MIDSEMA_SCOPETYPE_ROOT, MIDSEMA_SCOPETYPE_BLOCK,
        MIDSEMA_SCOPETYPE_NAMESPACE, MIDSEMA_SCOPETYPE_CLASS};
    return midsema_closest_scope_of_type(scope, search, MID_SARRLEN(search));
}

static struct midast_VarDecl *
create_var_decl_inst(const char *name, struct midast_Class *closure,
                     struct midast_Allocators *allocs)
{
    struct midsema_Scope *scope =
        midsema_deref_identptr(&closure->ident)->class_info.def_scope;

    struct midast_Node *var_node;
    midgen_bumpmalloc(&allocs->ast, &var_node);
    *var_node = (struct midast_Node){
        .parent = MIDAST_GET_NODE(closure),
        .start = MIDAST_GET_START(closure),
        .kind = MIDAST_NODE_VAR_DECL,
        .is_implicit = true,
    };
    midgen_dynpush(&closure->childs, var_node);
    midgen_dynpush(&closure->priv_childs, var_node);

    struct midast_VarDecl *var = &var_node->var_decl;
    var->name = name;

    midgen_dynpush(&scope->idents, ((struct midsema_Ident){
                                       .name = name,
                                       .parent = scope,
                                       .decl = MIDAST_GET_NODE(var),
                                       .def = MIDAST_GET_NODE(var),
                                       .type = MIDSEMA_IDENTTYPE_VAR,
                                   }));
    var->ident =
        midsema_create_identptr(&scope->idents.arr[scope->idents.len - 1]);

    return var;
}

static void create_capture_field(const struct midsema_Ident *ident, bool is_ref,
                                 struct midast_Class *closure,
                                 struct midast_Allocators *allocs)
{
    struct midast_VarDecl *var =
        create_var_decl_inst(ident->name, closure, allocs);

    assert(ident->decl->kind == MIDAST_NODE_VAR_DECL);
    struct midast_VarDecl *src_var = &ident->decl->var_decl;
    var->init_kind = MIDSEMA_INIT_DEFAULT_INIT;
    var->typechecked = true;

    if (is_ref) {
        var->type = midast_copy_type(&src_var->type);
        var->type.lv_ref = true;
        var->type.rv_ref = false;
    } else {
        var->type = midsema_cvref_unqualify_type(&src_var->type);
    }
}

static void create_closure_this_field(struct midast_Class *closure,
                                      const struct midast_Type *type,
                                      struct midast_Allocators *allocs)
{
    struct midast_VarDecl *var =
        create_var_decl_inst("__this", closure, allocs);

    var->init_kind = MIDSEMA_INIT_DEFAULT_INIT;
    var->typechecked = true;
    var->type = midast_copy_type(type);

    // if the closure already has another "this" field something went hella
    // wrong
    assert(!closure->closure_this_field);
    closure->closure_this_field = var;
}

static void create_closure_fields(struct midast_ExprLambda *lambda,
                                  struct midast_Allocators *allocs)
{
    for (mid_isize i = 0; i < lambda->captures.len; ++i) {
        const struct midast_LambdaCapture *cap = lambda->captures.arr[i];
        if (MIDAST_GET_ERR(cap))
            return;

        if (cap->is_this) {
            create_closure_this_field(lambda->closure, &lambda->this_type,
                                      allocs);
        } else {
            create_capture_field(midsema_deref_identptr(&cap->ident),
                                 cap->by_ref, lambda->closure, allocs);
        }
    }

    bool default_cap_by_ref =
        lambda->cap_default == MIDAST_LAMBDA_CAPTURE_DEFAULT_BY_REF;
    for (mid_isize i = 0; i < lambda->implicit_caps.len; ++i) {
        create_capture_field(
            midsema_deref_identptr(&lambda->implicit_caps.arr[i]),
            default_cap_by_ref, lambda->closure, allocs);
    }

    if (lambda->implicitly_cap_this) {
        create_closure_this_field(lambda->closure, &lambda->this_type, allocs);
    }
}

static void
create_closure_call_op_params(struct midast_FuncDecl *call_op,
                              struct midast_Class *closure,
                              const struct midast_VarDeclPVec *src_params,
                              struct midast_Allocators *allocs)
{
    midgen_dynreserve(&call_op->params, src_params->len);

    // NOTE: we need to get the parent scope from the closure cuz we can't find
    //       function's parent directly before creating the param scope.
    struct midsema_Scope *closure_scope =
        midsema_deref_identptr(&closure->ident)->class_info.def_scope;

    call_op->param_scope =
        midsema_create_scope(closure_scope, MIDAST_GET_NODE(call_op), allocs,
                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);
    midgen_dynpush(&closure_scope->childs, call_op->param_scope);

    struct mid_DiagVec diag_mask = {};

    for (mid_isize i = 0; i < src_params->len; ++i) {
        struct midast_Node *param_node;
        midgen_bumpmalloc(&allocs->ast, &param_node);
        midast_copy_node(param_node, MIDAST_GET_NODE(src_params->arr[i]),
                         MIDAST_GET_NODE(call_op), call_op->param_scope, allocs,
                         &diag_mask);

        assert(param_node->kind == MIDAST_NODE_VAR_DECL);
        midgen_dynpush(&call_op->params, &param_node->var_decl);
    }

    midgen_dyndeinit(&diag_mask, middiag_deinit);
}

static void create_closure_call_op_body(struct midast_FuncDecl *call_op,
                                        const struct midast_NodePVec *src_body,
                                        struct midast_Allocators *allocs)
{
    struct midsema_Scope *parent = midast_func_parent(call_op);
    struct midsema_Scope *body_scope = midsema_create_scope(
        parent, MIDAST_GET_NODE(call_op), allocs, MIDSEMA_SCOPETYPE_FUNC);
    midgen_dynpush(&parent->childs, body_scope);

    midsema_deref_identptr(&call_op->ident)->func_info.def_scope = body_scope;

    struct mid_DiagVec diag_mask = {};

    call_op->nodes = midast_copy_node_vec(src_body, MIDAST_GET_NODE(call_op),
                                          body_scope, allocs, &diag_mask);

    midgen_dyndeinit(&diag_mask, middiag_deinit);
}

static void create_closure_call_op(struct midast_ExprLambda *lambda,
                                   struct midast_Allocators *allocs)
{
    struct midast_Class *closure = lambda->closure;
    struct midsema_Scope *scope =
        midsema_deref_identptr(&closure->ident)->class_info.def_scope;

    struct midast_Node *op_node;
    midgen_bumpmalloc(&allocs->ast, &op_node);
    midgen_dynpush(&closure->childs, op_node);
    midgen_dynpush(&closure->pub_childs, op_node);
    *op_node = (struct midast_Node){.parent = MIDAST_GET_NODE(closure),
                                    .start = MIDAST_GET_START(closure),
                                    .kind = MIDAST_NODE_FUNC_DECL,
                                    .is_implicit = true};

    struct midast_FuncDecl *op = &op_node->func_decl;
    *op = (struct midast_FuncDecl){
        .ret = midast_copy_type(&lambda->ret),
        .def_start = MIDAST_GET_START(closure),
        // we dont subtract one from the nr of idents cuz we're about to add
        // another one to the scope.
        .ident = {.parent = scope, .idx = scope->idents.len},
        .is_op_overload = true,
        .op_overload = MIDAST_EXPR_FUNC_CALL,
        .has_def = true,
        .variadic = lambda->variadic,
    };

    struct midsema_Ident ident = {
        .parent = scope,
        .decl = op_node,
        .def = op_node,
        .type = MIDSEMA_IDENTTYPE_FUNC,
    };
    ident.func_info.default_args =
        mid_calloc(lambda->params.len, sizeof(*ident.func_info.default_args));

    midgen_dynpush(&scope->idents, ident);

    create_closure_call_op_params(op, closure, &lambda->params, allocs);
    create_closure_call_op_body(op, &lambda->body, allocs);
}

void midsema_class_create_closure(struct midast_ExprLambda *lambda,
                                  struct midsema_Scope *scope,
                                  struct midast_Allocators *allocs)
{
    scope = find_closure_parent_scope(scope);
    assert(scope);

    struct midast_Node *closure_node;
    midgen_bumpmalloc(&allocs->ast, &closure_node);
    lambda->closure = &closure_node->class_;

    *closure_node = (struct midast_Node){.parent = MIDAST_GET_NODE(lambda),
                                         .start = MIDAST_GET_START(lambda),
                                         .kind = MIDAST_NODE_CLASS,
                                         .is_implicit = true};
    lambda->closure->kind = MIDAST_CLASS_CLASS;
    lambda->closure->def_start = MIDAST_GET_START(lambda);
    lambda->closure->has_def = true;
    lambda->closure->is_closure = true;

    struct midsema_Scope *def_scope;
    midgen_bumpmalloc(&allocs->scope, &def_scope);
    midgen_dynpush(&scope->childs, def_scope);
    *def_scope = (struct midsema_Scope){
        .parent = scope,
        .node = closure_node,
        .type = MIDSEMA_SCOPETYPE_CLASS,
    };

    midgen_dynpush(&scope->idents, ((struct midsema_Ident){
                                       .type = MIDSEMA_IDENTTYPE_CLASS,
                                       .parent = scope,
                                       .decl = closure_node,
                                       .def = closure_node,
                                       .class_info.def_scope = def_scope,
                                   }));
    lambda->closure->ident =
        midsema_create_identptr(&scope->idents.arr[scope->idents.len - 1]);

    create_closure_fields(lambda, allocs);
    midsema_class_implicitly_decl_special_memb_funcs(lambda->closure, allocs);
    create_closure_call_op(lambda, allocs);
}
