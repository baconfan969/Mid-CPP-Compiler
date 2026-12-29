#include "sema/class.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "literal.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/astvec.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/func_decl.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/class_lit.h"
#include "sema/expr_eval.h"
#include "sema/func.h"
#include "sema/ident.h"
#include "sema/init_kind.h"
#include "sema/lookup.h"
#include "sema/scope.h"
#include "sema/type.h"
#include "sema/typecheck.h"
#include "sema/var.h"
#include <stddef.h>
#include <string.h>

mid_isize midsema_class_n_nonstatic_dfields(const struct midpar_Class *self)
{
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    mid_isize n = dfields.len;

    midgen_dyndeinit(&dfields);
    return n;
}

bool midsema_class_can_access_field(enum midpar_ClassAccess access,
                                    enum midpar_ClassAccess priviledge)
{
    switch (access) {
    case MIDPAR_CLASSACCESS_PRIVATE:
        return priviledge == MIDPAR_CLASSACCESS_PRIVATE;

    case MIDPAR_CLASSACCESS_PROTECTED:
        return priviledge == MIDPAR_CLASSACCESS_PRIVATE ||
               priviledge == MIDPAR_CLASSACCESS_PROTECTED;

    case MIDPAR_CLASSACCESS_PUBLIC:
        return true;
    }
}

bool midsema_class_inherits_from_base(const struct midpar_Class *self,
                                      const struct midpar_Class *base)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (self->bases.arr[i] == base)
            return true;
        else if (midsema_class_inherits_from_base(self->bases.arr[i], base))
            return true;
    }

    return false;
}

enum midpar_ClassAccess
midsema_class_get_priviledge(const struct midpar_Class *self,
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

        if (midpar_class_scope(self) == scope)
            return MIDPAR_CLASSACCESS_PRIVATE;

        const struct midpar_Class *scope_class = &scope->node->class_;
        if (midsema_class_inherits_from_base(scope_class, self))
            return MIDPAR_CLASSACCESS_PROTECTED;
    }

    return MIDPAR_CLASSACCESS_PUBLIC;
}

const char *midsema_class_nonstatic_dfield_name(const struct midpar_Class *self,
                                                mid_isize idx)
{
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    const char *name = dfields.arr[idx]->name;

    midgen_dyndeinit(&dfields);
    return name;
}

mid_isize midsema_class_nonstatic_dfield_idx(const struct midpar_Class *self,
                                             const char *name)
{
    if (!name)
        return -1;

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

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

static const struct midpar_ASTNode *
get_base_child_const(const struct midpar_Class *parent,
                     const struct midpar_ASTNode *child)
{
    if (child->type == MIDPAR_ASTNODETYPE_VAR_DECL_INST) {
        child = child->parent;
        assert(child->type == MIDPAR_ASTNODETYPE_VAR_DECL);
        assert(child->parent->type == MIDPAR_ASTNODETYPE_CLASS);

        if (child->parent != MIDPAR_GET_NODE(parent)) {
            // child is part of a nested class with a built in var decl like
            // this:
            // class Parent {
            //     class Nested {
            //         ...
            //     } child;
            // };
            child = child->parent;
            assert(child->parent == MIDPAR_GET_NODE(parent));
        }
    }

    return child;
}

bool midsema_class_is_field_pub(const struct midpar_Class *self,
                                const struct midpar_ASTNode *child)
{
    child = get_base_child_const(self, child);

    for (mid_isize i = 0; i < self->pub_childs.len; ++i) {
        if (child == self->pub_childs.arr[i])
            return true;
    }

    return false;
}

bool midsema_class_is_field_priv(const struct midpar_Class *self,
                                 const struct midpar_ASTNode *child)
{
    child = get_base_child_const(self, child);

    for (mid_isize i = 0; i < self->priv_childs.len; ++i) {
        if (child == self->priv_childs.arr[i])
            return true;
    }

    return false;
}

bool midsema_class_is_field_prot(const struct midpar_Class *self,
                                 const struct midpar_ASTNode *child)
{
    child = get_base_child_const(self, child);

    for (mid_isize i = 0; i < self->prot_childs.len; ++i) {
        if (child == self->prot_childs.arr[i])
            return true;
    }

    return false;
}

enum midpar_ClassAccess
midsema_class_field_access(const struct midpar_Class *self,
                           const struct midpar_ASTNode *child)
{
    if (midsema_class_is_field_pub(self, child))
        return MIDPAR_CLASSACCESS_PUBLIC;
    else if (midsema_class_is_field_priv(self, child))
        return MIDPAR_CLASSACCESS_PRIVATE;
    else if (midsema_class_is_field_prot(self, child))
        return MIDPAR_CLASSACCESS_PROTECTED;
    else
        MID_CRASH("child isn't in class");
}

struct midpar_ASTNode *midsema_class_find_field(const struct midpar_Class *self,
                                                const char *name)
{
    if (!name)
        return nullptr;

    for (mid_isize i = 0; i < self->childs.len; ++i) {
        auto child = self->childs.arr[i];

        if (child->type == MIDPAR_ASTNODETYPE_VAR_DECL) {
            struct midpar_VarDeclInst *inst =
                midpar_decl_inst_of_name(&child->var_decl, name);
            if (inst)
                return MIDPAR_GET_NODE(inst);
        } else if (child->type == MIDPAR_ASTNODETYPE_CLASS &&
                   child->class_.var) {
            struct midpar_VarDeclInst *inst =
                midpar_decl_inst_of_name(child->class_.var, name);
            if (inst)
                return MIDPAR_GET_NODE(inst);
        } else if (child->type == MIDPAR_ASTNODETYPE_FUNC_DECL) {
            if (!child->func_decl.name)
                continue;
            if (!strcmp(child->func_decl.name, name))
                return child;
        }
    }

    return nullptr;
}

// skip_variant                 - if true, any variant members are ignored.
// only_variant                 - if true, only variant members are included.
static void
noninherited_nonstatic_dfields(const struct midpar_Class *self,
                               struct midpar_VarDeclInstPVec *dfields,
                               bool skip_variant, bool only_variant)
{
    // both cant be true at the same time
    assert(!skip_variant || !only_variant);

    for (mid_isize i = 0; i < self->childs.len; ++i) {
        struct midpar_ASTNode *field = self->childs.arr[i];

        if (!skip_variant && field->type == MIDPAR_ASTNODETYPE_CLASS &&
            midsema_class_is_anonymous_union(&field->class_)) {
            noninherited_nonstatic_dfields(&field->class_, dfields, false,
                                           false);
            continue;
        }

        if (only_variant && self->type != MIDPAR_CLASSTYPE_UNION)
            continue;

        struct midpar_VarDecl *decl = nullptr;
        if (field->type == MIDPAR_ASTNODETYPE_VAR_DECL)
            decl = &field->var_decl;
        else if (field->type == MIDPAR_ASTNODETYPE_CLASS)
            decl = field->class_.var;

        if (!decl || decl->insts.arr[0]->type.squals.is_static)
            return;

        for (mid_isize i = 0; i < decl->insts.len; ++i)
            midgen_dynpush(dfields, decl->insts.arr[i]);
    }
}

struct midpar_VarDeclInstPVec
midsema_class_noninherited_nonstatic_dfields(const struct midpar_Class *self)
{
    struct midpar_VarDeclInstPVec dfields = {};
    noninherited_nonstatic_dfields(self, &dfields, false, false);
    return dfields;
}

// skip_variant                 - if true, any variant members are ignored.
// only_variant                 - if true, only variant members are included.
static void nonstatic_dfields(const struct midpar_Class *self,
                              struct midpar_VarDeclInstPVec *dfields,
                              bool skip_variant, bool only_variant)
{
    noninherited_nonstatic_dfields(self, dfields, skip_variant, only_variant);

    for (mid_isize i = 0; i < self->bases.len; ++i)
        nonstatic_dfields(self->bases.arr[i], dfields, skip_variant,
                          only_variant);
}

struct midpar_VarDeclInstPVec
midsema_class_nonstatic_dfields(const struct midpar_Class *self)
{
    struct midpar_VarDeclInstPVec dfields = {};

    nonstatic_dfields(self, &dfields, false, false);

    return dfields;
}

struct midpar_VarDeclInstPVec
midsema_class_variant_fields(const struct midpar_Class *self)
{
    struct midpar_VarDeclInstPVec dfields = {};

    nonstatic_dfields(self, &dfields, false, true);

    return dfields;
}

struct midpar_VarDeclInstPVec
midsema_class_nonvariant_nonstatic_dfields(const struct midpar_Class *self)
{
    struct midpar_VarDeclInstPVec dfields = {};

    nonstatic_dfields(self, &dfields, true, false);

    return dfields;
}

// returns NULL if there are multiple
struct midpar_FuncDecl *
midsema_class_noninherited_default_ctor(const struct midpar_Class *self)
{
    struct midpar_FuncDecl *ctor = nullptr;

    for (mid_isize i = 0; i < self->childs.len; ++i) {
        struct midpar_ASTNode *child = self->childs.arr[i];
        if (child->type != MIDPAR_ASTNODETYPE_FUNC_DECL)
            continue;

        struct midpar_FuncDecl *func = &child->func_decl;
        if (midsema_func_is_default_ctor(func)) {
            // the default ctor is ambiguous
            if (ctor && midpar_func_ident(func) != midpar_func_ident(ctor))
                return nullptr;
            // prefer the declaration that holds the definition
            else if (!ctor || !ctor->has_def)
                ctor = func;
        }
    }

    return ctor;
}

struct midpar_FuncDecl *
midsema_class_default_ctor(const struct midpar_Class *self)
{
    // FIXME: doesnt check for inherited default ctors
    return midsema_class_noninherited_default_ctor(self);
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

// only_implicit            - if true, explicit ctors are skipped and only
//                            implicit ones are returned.
// condition                - optional, a function that a ctor needs to pass to
//                            be added.
static struct midpar_FuncDeclPVec
get_class_ctors(const struct midpar_Class *self, bool only_implicit,
                bool condition(const struct midpar_FuncDecl *func))
{
    struct midpar_FuncDeclPVec ctors = {};

    for (mid_isize i = 0; i < self->childs.len; ++i) {
        auto child = self->childs.arr[i];

        if (child->err)
            continue;
        if (child->type != MIDPAR_ASTNODETYPE_FUNC_DECL)
            continue;
        if (!child->func_decl.is_tor || child->func_decl.is_dtor)
            continue;
        if (only_implicit && child->func_decl.quals.is_explicit)
            continue;

        if (condition && !condition(&child->func_decl))
            continue;

        if (!already_found_func(&ctors, &child->func_decl))
            midgen_dynpush(&ctors, &child->func_decl);
    }

    return ctors;
}

struct midpar_FuncDeclPVec midsema_class_ctors(const struct midpar_Class *self)
{
    return get_class_ctors(self, false, nullptr);
}

struct midpar_FuncDeclPVec
midsema_class_implicit_ctors(const struct midpar_Class *self)
{
    return get_class_ctors(self, true, nullptr);
}

struct midpar_FuncDeclPVec
midsema_class_copy_ctors(const struct midpar_Class *self)
{
    return get_class_ctors(self, false, midsema_func_is_copy_ctor);
}

struct midpar_FuncDeclPVec
midsema_class_move_ctors(const struct midpar_Class *self)
{
    return get_class_ctors(self, false, midsema_func_is_move_ctor);
}

struct midpar_FuncDecl *midsema_class_dtor(const struct midpar_Class *self)
{
    for (mid_isize i = 0; i < self->childs.len; ++i) {
        struct midpar_ASTNode *child = self->childs.arr[i];
        if (child->type != MIDPAR_ASTNODETYPE_FUNC_DECL)
            continue;

        struct midpar_FuncDecl *func = &child->func_decl;
        if (func->is_dtor)
            return func;
    }

    return nullptr;
}

bool midsema_class_has_explicit_ctors(const struct midpar_Class *self)
{
    struct midpar_FuncDeclPVec ctors = midsema_class_ctors(self);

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

bool midsema_class_has_user_provided_ctors(const struct midpar_Class *self)
{
    struct midpar_FuncDeclPVec ctors = midsema_class_ctors(self);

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

bool midsema_class_has_user_provided_dtor(const struct midpar_Class *self)
{
    const struct midpar_FuncDecl *dtor = midsema_class_dtor(self);
    if (!dtor)
        return false;
    else
        return midsema_func_is_user_provided(dtor);
}

static bool decl_is_nonstatic(const struct midpar_VarDecl *decl)
{
    return !decl->insts.arr[0]->type.squals.is_static;
}

bool midsema_class_has_trivial_dtor(const struct midpar_Class *self)
{
    const struct midpar_FuncDecl *dtor = midsema_class_dtor(self);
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

    // every non-static data member must have a trivial destructor as well
    for (mid_isize child_i = 0; child_i < self->childs.len; ++child_i) {
        const struct midpar_ASTNode *child = self->childs.arr[child_i];
        if (child->type != MIDPAR_ASTNODETYPE_VAR_DECL)
            continue;
        const struct midpar_VarDecl *decl = &child->var_decl;
        if (decl_is_nonstatic(decl))
            continue;

        for (mid_isize inst_i = 0; inst_i < decl->insts.len; ++inst_i) {
            const struct midpar_VarDeclInst *inst = decl->insts.arr[inst_i];

            if (!midsema_type_has_trivial_dtor(&inst->type))
                return false;
        }
    }

    return true;
}

static bool
all_fields_are_constexpr_in_class_inited(const struct midpar_Class *self)
{
    for (mid_isize i = 0; i < self->childs.len; ++i) {
        const struct midpar_ASTNode *child = self->childs.arr[i];
        if (child->type != MIDPAR_ASTNODETYPE_VAR_DECL)
            continue;
        if (decl_is_nonstatic(&child->var_decl))
            continue;

        const struct midpar_VarDecl *decl = &child->var_decl;
        for (int i = 0; i < decl->insts.len; ++i) {
            if (!midsema_var_inst_is_constexpr_inited(decl->insts.arr[i]))
                return false;
        }
    }

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!all_fields_are_constexpr_in_class_inited(self->bases.arr[i]))
            return false;
    }

    return true;
}

bool midsema_class_is_default_constructible(const struct midpar_Class *self,
                                            enum midpar_ClassAccess priviledge)
{
    struct midpar_FuncDecl *ctor = midsema_class_default_ctor(self);
    if (!ctor || ctor->quals.is_delete)
        return false;

    enum midpar_ClassAccess access =
        midsema_class_field_access(self, MIDPAR_GET_NODE(ctor));
    return midsema_class_can_access_field(access, priviledge);
}

bool midsema_class_is_constexpr_default_constructible(
    const struct midpar_Class *self, enum midpar_ClassAccess priviledge)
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
    const struct midpar_Class *self, enum midpar_ClassAccess priviledge)
{
    if (!midsema_class_has_user_provided_default_ctor(self))
        return true;

    return midsema_class_is_constexpr_default_constructible(self, priviledge);
}

static bool first_variant_memb_is_const_def_ctorible(
    const struct midpar_VarDeclInstPVec *dfields,
    const struct midsema_Scope *scope)
{
    if (dfields->len == 0)
        return false;

    const struct midpar_VarDeclInst *field = dfields->arr[0];
    if (field->init_kind != MIDSEMA_INIT_DEFAULT_INIT)
        return true;

    return midsema_type_is_const_default_constructible(&field->type, scope);
}

bool midsema_class_is_const_default_constructible(
    const struct midpar_Class *self, enum midpar_ClassAccess priviledge)
{
    if (!midsema_class_has_default_ctor(self))
        return false;
    if (midsema_class_has_user_provided_default_ctor(self))
        return midsema_class_is_default_constructible(self, priviledge);

    const struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_noninherited_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midpar_VarDeclInst *field = dfields.arr[i];

        bool has_init = field->init_kind != MIDSEMA_INIT_DEFAULT_INIT &&
                        field->init_kind != MIDSEMA_INIT_ERROR;

        if (has_init)
            continue;
        else if (midsema_type_is_const_default_constructible(&field->type,
                                                             scope))
            continue;

        goto failure;
    }

    if (self->type == MIDPAR_CLASSTYPE_UNION &&
        !first_variant_memb_is_const_def_ctorible(&dfields, scope)) {
        goto failure;
    } else if (self->type != MIDPAR_CLASSTYPE_UNION) {
        for (mid_isize i = 0; i < dfields.len; ++i) {
            const struct midpar_VarDeclInst *field = dfields.arr[i];

            if (!midsema_type_is_union(&field->type))
                continue;

            struct midpar_VarDeclInstPVec union_dfields =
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
    const struct midpar_Class *self, enum midpar_ClassAccess priviledge)
{
    if (!midsema_class_has_user_provided_default_ctor(self))
        return true;

    return midsema_class_is_const_default_constructible(self, priviledge);
}

static bool
union_has_nonvolatile_literal_variant(const struct midpar_Class *self)
{
    assert(self->type == MIDPAR_CLASSTYPE_UNION);

    for (mid_isize child_i = 0; child_i < self->childs.len; ++child_i) {
        const struct midpar_ASTNode *child = self->childs.arr[child_i];
        if (child->type != MIDPAR_ASTNODETYPE_VAR_DECL)
            continue;
        const struct midpar_VarDecl *decl = &child->var_decl;

        for (mid_isize inst_i = 0; inst_i < decl->insts.len; ++inst_i) {
            const struct midpar_VarDeclInst *inst = decl->insts.arr[inst_i];
            if (inst->type.dquals.arr[0].is_volatile)
                continue;

            if (midsema_type_is_literal(&inst->type))
                return true;
        }
    }

    return false;
}

static bool is_literal_nonunion_aggr_case(const struct midpar_Class *self)
{
    // the class is a literal if each of its anonymous union members:
    //    has no variant member
    // or
    //    has at least one variant member of non-volatile literal type

    for (mid_isize i = 0; i < self->childs.len; ++i) {
        const struct midpar_ASTNode *child = self->childs.arr[i];
        if (child->type != MIDPAR_ASTNODETYPE_CLASS)
            continue;
        const struct midpar_Class *union_ = &child->class_;
        if (union_->type != MIDPAR_CLASSTYPE_UNION)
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

static bool is_literal_default_case(const struct midpar_Class *self)
{
    // self must have at least one constexpr ctor that is not a copy or move
    // ctor

    // a constexpr default ctor can be implicitly generated
    if (all_fields_are_constexpr_in_class_inited(self))
        return true;

    struct midpar_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool res = false;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        const struct midpar_FuncDecl *ctor = ctors.arr[i];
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

bool midsema_class_is_literal(const struct midpar_Class *self)
{
    if (self->virt_bases.len > 0)
        return false;
    if (!midsema_class_has_trivial_dtor(self))
        return false;

    bool is_union = self->type == MIDPAR_CLASSTYPE_UNION;

    // every non-static non-variant data member must be of non-volatile
    // literal type
    for (mid_isize child_i = 0; !is_union && child_i < self->childs.len;
         ++child_i) {
        const struct midpar_ASTNode *child = self->childs.arr[child_i];
        if (child->type == MIDPAR_ASTNODETYPE_CLASS) {
            if (!child->class_.var)
                continue;
            child = MIDPAR_GET_NODE(child->class_.var);
        }

        if (child->type != MIDPAR_ASTNODETYPE_VAR_DECL)
            continue;
        const struct midpar_VarDecl *decl = &child->var_decl;

        for (mid_isize inst_i = 0; inst_i < decl->insts.len; ++inst_i) {
            const struct midpar_VarDeclInst *inst = decl->insts.arr[inst_i];
            if (inst->type.dquals.arr[0].is_volatile)
                return false;
            else if (!midsema_type_is_literal(&inst->type))
                return false;
        }
    }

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
has_direct_nonstatic_priv_data_membs(const struct midpar_Class *self)
{
    for (mid_isize child_i = 0; child_i < self->priv_childs.len; ++child_i) {
        const struct midpar_ASTNode *child = self->priv_childs.arr[child_i];
        if (child->type != MIDPAR_ASTNODETYPE_VAR_DECL)
            continue;

        if (decl_is_nonstatic(&child->var_decl))
            return true;
    }

    return false;
}

static bool
has_direct_nonstatic_prot_data_membs(const struct midpar_Class *self)
{
    for (mid_isize child_i = 0; child_i < self->prot_childs.len; ++child_i) {
        const struct midpar_ASTNode *child = self->prot_childs.arr[child_i];
        if (child->type != MIDPAR_ASTNODETYPE_VAR_DECL)
            continue;

        if (decl_is_nonstatic(&child->var_decl))
            return true;
    }

    return false;
}

// ignores static members
static bool has_default_memb_initializers(const struct midpar_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (has_default_memb_initializers(self->bases.arr[i]))
            return true;
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool ret = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midpar_VarDeclInst *field = dfields.arr[i];

        if (field->init_kind != MIDSEMA_INIT_DEFAULT_INIT &&
            field->init_kind != MIDSEMA_INIT_ERROR) {
            ret = true;
            break;
        }
    }

    midgen_dyndeinit(&dfields);
    return ret;
}

bool midsema_class_is_aggregate(const struct midpar_Class *self)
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

bool midsema_class_has_inherited_ctors(const struct midpar_Class *self)
{
    // TODO: implement this when i add inheriting constructors in the first
    //       place
    (void)self;
    return false;
}

bool midsema_class_has_virt_methods(const struct midpar_Class *self)
{
    for (mid_isize i = 0; i < self->childs.len; ++i) {
        const struct midpar_ASTNode *child = self->childs.arr[i];
        if (child->type != MIDPAR_ASTNODETYPE_FUNC_DECL)
            continue;
        const struct midpar_FuncDecl *func = &child->func_decl;

        if (func->quals.is_virtual)
            return true;
    }

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (midsema_class_has_virt_methods(self->bases.arr[i]))
            return true;
    }

    return false;
}

bool midsema_union_has_variant_member(const struct midpar_Class *self)
{
    assert(self->type == MIDPAR_CLASSTYPE_UNION);

    for (mid_isize child_i = 0; child_i < self->childs.len; ++child_i) {
        const struct midpar_ASTNode *child = self->childs.arr[child_i];
        if (child->type != MIDPAR_ASTNODETYPE_VAR_DECL)
            continue;
        const struct midpar_VarDecl *decl = &child->var_decl;
        if (!decl_is_nonstatic(decl))
            return true;
    }

    return false;
}

bool midsema_class_has_default_ctor(const struct midpar_Class *self)
{
    struct midpar_FuncDeclPVec ctors = midsema_class_ctors(self);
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

static bool class_type_has_trivial_default_ctor(const struct midpar_Type *type)
{
    assert(midsema_type_is_class(type));

    const struct midsema_Ident *ident = midsema_deref_identptr(&type->named);
    assert(ident->def);
    assert(ident->def->type == MIDPAR_ASTNODETYPE_CLASS);

    return midsema_class_has_trivial_default_ctor(&ident->def->class_);
}

bool midsema_class_is_trivially_constructible(const struct midpar_Class *self)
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

    if (self->type == MIDPAR_CLASSTYPE_UNION)
        return true;

    // every non-static non-variant data member of self that is of class type or
    // an array thereof must have a trivial default ctor
    for (mid_isize child_i = 0; child_i < self->childs.len; ++child_i) {
        const struct midpar_ASTNode *child = self->childs.arr[child_i];
        if (child->type != MIDPAR_ASTNODETYPE_VAR_DECL)
            continue;
        const struct midpar_VarDecl *decl = &child->var_decl;
        if (!decl_is_nonstatic(decl))
            continue;

        for (mid_isize inst_i = 0; inst_i < self->childs.len; ++inst_i) {
            const struct midpar_VarDeclInst *inst = decl->insts.arr[inst_i];

            if (midsema_type_is_class(&inst->type) &&
                !class_type_has_trivial_default_ctor(&inst->type))
                return false;
            else if (midsema_type_is_array(&inst->type) &&
                     !class_type_has_trivial_default_ctor(
                         &inst->type.array->elem))
                return false;
        }
    }

    return true;
}

bool midsema_class_can_value_init(const struct midpar_Class *self,
                                  enum midpar_ClassAccess priviledge)
{
    return midsema_class_is_default_constructible(self, priviledge);
}

bool midsema_class_has_user_provided_default_ctor(
    const struct midpar_Class *self)
{
    if (!midsema_class_has_default_ctor(self))
        return false;

    const struct midpar_FuncDecl *ctor = midsema_class_default_ctor(self);
    return ctor && midsema_func_is_user_provided(ctor);
}

bool midsema_class_is_ctor_trivial(const struct midpar_FuncDecl *ctor)
{
    assert(midsema_func_is_ctor(ctor));

    if (!ctor->quals.is_default)
        return false;

    const struct midpar_ASTNode *class_node = MIDPAR_GET_PARENT(ctor);
    assert(class_node->type == MIDPAR_ASTNODETYPE_CLASS);

    return midsema_class_is_trivially_constructible(&class_node->class_);
}

bool midsema_class_has_trivial_default_ctor(const struct midpar_Class *self)
{
    if (!midsema_class_has_default_ctor(self))
        return false;

    return midsema_class_is_trivially_constructible(self);
}

static bool default_init_class_inst(const struct midpar_VarDeclInst *inst,
                                    struct midlit_Value *out_val)
{
    struct midpar_Class *inst_class =
        &midsema_deref_identptr(&inst->type.named)->def->class_;

    assert(inst_class->type != MIDPAR_CLASSTYPE_UNION);
    out_val->raw_kind = MIDLIT_VALUE_STRUCT;
    return midsema_constexpr_default_init_struct(inst_class,
                                                 &out_val->raw_v.struct_);
}

static bool get_default_memb_init_value(const struct midpar_Class *self,
                                        const char *name,
                                        struct midlit_Value *out_val)
{
    const struct midpar_ASTNode *field = midsema_class_find_field(self, name);
    assert(field);

    if (field->type != MIDPAR_ASTNODETYPE_VAR_DECL_INST)
        return false;

    const struct midpar_VarDeclInst *inst = &field->var_inst;

    // TODO: add support for calling constructors for a field's default value
    if (inst->uses_init_list) {
        MID_CRASH("calling constructors for a field's default value isn't "
                  "supported yet");
    } else if (inst->init.expr) {
        if (!inst->init.expr->constant)
            return false;
        bool failed;
        *out_val = midsema_eval_expr(inst->init.expr, midpar_class_scope(self),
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
static bool get_default_ctor_init_list_value(const struct midpar_Class *self,
                                             const char *name,
                                             struct midlit_Value *out_val)
{
    const struct midpar_FuncDecl *ctor = midsema_class_default_ctor(self);
    if (!ctor || !ctor->quals.is_constexpr)
        return false;

    const struct midsema_Scope *scope =
        midpar_func_ident(ctor)->func_info.def_scope;
    if (!scope)
        return false;

    for (mid_isize i = 0; i < ctor->memb_inits.len; ++i) {
        const struct midpar_CtorMemberInit *init = ctor->memb_inits.arr[i];

        if (!strcmp(init->name, name)) {
            bool failed;
            *out_val = midsema_eval_ctor_memb_init(init, scope, &failed);
            return !failed;
        }
    }

    return false;
}

bool midsema_class_field_default_value(const struct midpar_Class *self,
                                       const char *name,
                                       struct midlit_Value *out_val)
{
    if (get_default_ctor_init_list_value(self, name, out_val))
        return true;

    return get_default_memb_init_value(self, name, out_val);
}

bool midsema_class_has_constexpr_default_ctor(const struct midpar_Class *self)
{
    const struct midpar_FuncDecl *ctor = midsema_class_default_ctor(self);
    return ctor && !ctor->quals.is_delete && ctor->quals.is_constexpr;
}

bool midsema_class_field_is_nonstatic_data_memb(const struct midpar_Class *self,
                                                const char *name)
{
    const struct midpar_ASTNode *node = midsema_class_find_field(self, name);
    if (!node || node->type != MIDPAR_ASTNODETYPE_VAR_DECL_INST)
        return false;

    return !node->var_inst.type.squals.is_static;
}

static bool type_is_of_class(const struct midpar_Type *type,
                             const struct midpar_Class *class_)
{
    if (!midsema_type_is_class(type))
        return false;

    return midsema_are_identptrs_eq(&type->named, &class_->ident);
}

static bool can_access_field(const struct midpar_Class *self,
                             const struct midpar_ASTNode *field,
                             enum midpar_ClassAccess priviledge)
{
    enum midpar_ClassAccess access = midsema_class_field_access(self, field);
    return midsema_class_can_access_field(access, priviledge);
}

// returns true if the field could be access, false otherwise. automatically
// logs an error on failure if diags is provided.
// tok                      - token to use for diagnostics.
// diags                    - optional.
static bool check_field_access(const struct midpar_Class *self,
                               const struct midpar_ASTNode *field,
                               enum midpar_ClassAccess priviledge,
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
static bool can_convert_from(const struct midpar_Class *self,
                             const struct midpar_Type *src_type,
                             enum midpar_ExprValueType src_val_cat,
                             const struct midlex_Token *src_tok,
                             struct midpar_FuncDecl **out_conversion_func,
                             const struct midsema_Scope *scope,
                             struct mid_DiagVec *diags, bool only_implicit)
{
    if (out_conversion_func)
        *out_conversion_func = nullptr;

    if (type_is_of_class(src_type, self))
        return true;

    struct midpar_FuncDeclPVec ctors =
        get_class_ctors(self, only_implicit, nullptr);

    struct midpar_Expr *arg =
        &(struct midpar_Expr){.ret = *src_type, .valtype = src_val_cat};

    bool ambiguous;
    struct midpar_FuncDecl *best = midsema_best_viable_func(
        &(struct midpar_ExprSpan){.arr = &arg, .len = 1}, scope, &ctors,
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
           check_field_access(self, MIDPAR_GET_NODE(best),
                              midsema_class_get_priviledge(self, scope),
                              src_tok, diags);
}

bool midsema_class_can_implicit_convert_from_ex(
    const struct midpar_Class *self, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    struct midpar_FuncDecl **out_conversion_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    return can_convert_from(self, src_type, src_val_cat, src_tok,
                            out_conversion_func, scope, diags, true);
}

bool midsema_class_can_implicit_convert_from(
    const struct midpar_Class *self, const struct midpar_Expr *src,
    struct midpar_FuncDecl **out_conversion_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    return midsema_class_can_implicit_convert_from_ex(
        self, &src->ret, src->valtype, MIDPAR_GET_START(src),
        out_conversion_func, scope, diags);
}

bool midsema_class_can_explicit_convert_from_ex(
    const struct midpar_Class *self, const struct midpar_Type *src_type,
    enum midpar_ExprValueType src_val_cat, const struct midlex_Token *src_tok,
    struct midpar_FuncDecl **out_conversion_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    return can_convert_from(self, src_type, src_val_cat, src_tok,
                            out_conversion_func, scope, diags, false);
}

bool midsema_class_can_explicit_convert_from(
    const struct midpar_Class *self, const struct midpar_Expr *src,
    struct midpar_FuncDecl **out_conversion_func,
    const struct midsema_Scope *scope, struct mid_DiagVec *diags)
{
    return midsema_class_can_explicit_convert_from_ex(
        self, &src->ret, src->valtype, MIDPAR_GET_START(src),
        out_conversion_func, scope, diags);
}

static bool is_move_or_copy_ctor(const struct midpar_FuncDecl *func)
{
    return midsema_func_is_copy_ctor(func) || midsema_func_is_move_ctor(func);
}

bool midsema_class_can_copy_init_ex(const struct midpar_Class *self,
                                    const struct midpar_Type *src_type,
                                    enum midpar_ExprValueType src_val_cat,
                                    const struct midlex_Token *src_tok,
                                    struct midpar_FuncDecl **out_ctor,
                                    const struct midsema_Scope *scope,
                                    struct mid_DiagVec *diags)
{
    if (out_ctor)
        *out_ctor = nullptr;

    struct midpar_FuncDeclPVec ctors =
        get_class_ctors(self, false, is_move_or_copy_ctor);

    struct midpar_Expr *arg =
        &(struct midpar_Expr){.ret = *src_type, .valtype = src_val_cat};

    bool ambiguous;
    struct midpar_FuncDecl *best = midsema_best_viable_func(
        &(struct midpar_ExprSpan){.arr = &arg, .len = 1}, scope, &ctors,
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
           check_field_access(self, MIDPAR_GET_NODE(best),
                              midsema_class_get_priviledge(self, scope),
                              src_tok, diags);
}

bool midsema_class_can_copy_init(const struct midpar_Class *self,
                                 const struct midpar_Expr *src,
                                 struct midpar_FuncDecl **out_ctor,
                                 const struct midsema_Scope *scope,
                                 struct mid_DiagVec *diags)
{
    return midsema_class_can_copy_init_ex(self, &src->ret, src->valtype,
                                          MIDPAR_GET_START(src), out_ctor,
                                          scope, diags);
}

bool midsema_class_can_copy_assign_ex(const struct midpar_Class *self,
                                      const struct midpar_Type *src_type,
                                      enum midpar_ExprValueType src_val_cat,
                                      const struct midlex_Token *src_tok,
                                      struct midpar_FuncDecl **out_func,
                                      const struct midsema_Scope *scope,
                                      struct mid_DiagVec *diags)
{
    if (out_func)
        *out_func = nullptr;

    struct midpar_Expr *arg =
        &(struct midpar_Expr){.ret = *src_type, .valtype = src_val_cat};

    bool ambiguous = false;
    struct midpar_FuncDecl *best = midsema_find_op_overload(
        MIDPAR_EXPRTYPE_ASSIGN,
        &(struct midpar_ExprSpan){.arr = &arg, .len = 1}, scope, &ambiguous);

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
           check_field_access(self, MIDPAR_GET_NODE(best),
                              midsema_class_get_priviledge(self, scope),
                              src_tok, diags);
}

bool midsema_class_can_copy_assign(const struct midpar_Class *self,
                                   const struct midpar_Expr *src,
                                   struct midpar_FuncDecl **out_ctor,
                                   const struct midsema_Scope *scope,
                                   struct mid_DiagVec *diags)
{
    return midsema_class_can_copy_assign_ex(self, &src->ret, src->valtype,
                                            MIDPAR_GET_START(src), out_ctor,
                                            scope, diags);
}

static struct mid_Diag
can_not_narrow_type_in_list_init_err(const struct midpar_Type *dest,
                                     const struct midpar_Type *src,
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
static void check_for_narrowing_conv(const struct midpar_FuncDecl *ctor,
                                     const struct midpar_ExprSpan *args,
                                     const struct midsema_Scope *scope,
                                     struct mid_DiagVec *diags)
{
    bool err = false;

    for (mid_isize i = 0; i < args->len; ++i) {
        const struct midpar_Type *param =
            &ctor->params.arr[i]->insts.arr[0]->type;
        if (midsema_type_is_ref(param))
            continue;

        if (midsema_is_conv_narrowing(param, args->arr[i], scope)) {
            midgen_dynpush(diags, can_not_narrow_type_in_list_init_err(
                                      param, &args->arr[i]->ret,
                                      MIDPAR_GET_START(args->arr[i])));
            err = true;
        }
    }

    if (err)
        midgen_dynpush(diags, middiag_using_this_func_note(ctor));
}

// is_list                  - true for direct list initialization, false for
//                            direct initialization.
// only_implicit            - if true, only implicit ctors are examined.
static bool can_direct_init(const struct midpar_Class *self,
                            const struct midpar_ExprSpan *args,
                            const struct midlex_Token *start,
                            struct midpar_FuncDecl **out_ctor,
                            const struct midsema_Scope *scope,
                            struct mid_DiagVec *diags, bool is_list,
                            bool only_implicit)
{
    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(self, scope);

    if (args->len == 0) {
        struct midpar_FuncDecl *ctor = midsema_class_default_ctor(self);
        if (out_ctor)
            *out_ctor = ctor;

        if (only_implicit && ctor->quals.is_explicit)
            return false;
        return midsema_class_is_default_constructible(self, priviledge);
    }

    struct midpar_FuncDeclPVec ctors = only_implicit
                                           ? midsema_class_implicit_ctors(self)
                                           : midsema_class_ctors(self);

    bool ambiguous;
    struct midpar_FuncDecl *best = midsema_best_viable_func(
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
           check_field_access(self, MIDPAR_GET_NODE(best), priviledge, start,
                              diags);
}

bool midsema_class_can_direct_init(const struct midpar_Class *self,
                                   const struct midpar_ExprSpan *args,
                                   const struct midlex_Token *start,
                                   struct midpar_FuncDecl **out_ctor,
                                   const struct midsema_Scope *scope,
                                   struct mid_DiagVec *diags)
{
    return can_direct_init(self, args, start, out_ctor, scope, diags, false,
                           false);
}

bool midsema_class_can_implicit_direct_init(const struct midpar_Class *self,
                                            const struct midpar_ExprSpan *args,
                                            const struct midlex_Token *start,
                                            struct midpar_FuncDecl **out_ctor,
                                            const struct midsema_Scope *scope,
                                            struct mid_DiagVec *diags)
{
    return can_direct_init(self, args, start, out_ctor, scope, diags, false,
                           true);
}

bool midsema_class_can_direct_list_init(const struct midpar_Class *self,
                                        const struct midpar_ExprSpan *args,
                                        const struct midlex_Token *start,
                                        struct midpar_FuncDecl **out_ctor,
                                        const struct midsema_Scope *scope,
                                        struct mid_DiagVec *diags)
{
    return can_direct_init(self, args, start, out_ctor, scope, diags, true,
                           false);
}

static bool can_implicitly_decl_default_ctor(const struct midpar_Class *self)
{
    if (self->is_closure || midsema_class_is_anonymous_union(self))
        return false;

    // if there are any user declared ctors then we cant implicitly declare a
    // default ctor

    struct midpar_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool ret = true;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (!MIDPAR_GET_IS_IMPLICIT(ctors.arr[i])) {
            ret = false;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return ret;
}

static bool can_implicitly_decl_copy_ctor(const struct midpar_Class *self)
{
    if (midsema_class_is_anonymous_union(self))
        return false;

    struct midpar_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool ret = true;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (!MIDPAR_GET_IS_IMPLICIT(ctors.arr[i]) &&
            midsema_func_is_copy_ctor(ctors.arr[i])) {
            ret = false;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return ret;
}

static bool can_implicitly_decl_move_ctor(const struct midpar_Class *self)
{
    if (self->is_closure || midsema_class_is_anonymous_union(self))
        return false;

    struct midpar_FuncDeclPVec ctors = midsema_class_ctors(self);

    bool ret = true;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        if (MIDPAR_GET_IS_IMPLICIT(ctors.arr[i]))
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

static bool can_implicitly_decl_dtor(const struct midpar_Class *self)
{
    const struct midpar_FuncDecl *dtor = midsema_class_dtor(self);
    return !dtor || MIDPAR_GET_IS_IMPLICIT(dtor);
}

static struct midpar_FuncDecl *
create_method_node(struct midpar_Class *self, struct midpar_Allocators *allocs)
{
    struct midpar_ASTNode *node;
    midgen_bumpmalloc(&allocs->ast, &node);

    *node = (struct midpar_ASTNode){
        .parent = MIDPAR_GET_NODE(self),
        .start = MIDPAR_GET_START(self),
        .type = MIDPAR_ASTNODETYPE_FUNC_DECL,
        .is_implicit = true,
    };

    midgen_dynpush(&self->childs, node);
    midgen_dynpush(&self->pub_childs, node);

    return &node->func_decl;
}

static bool field_is_variant(const struct midpar_VarDeclInst *field)
{
    if (midsema_is_identptr_null(&field->ident))
        return false;

    const struct midpar_Class *parent =
        &midsema_deref_identptr(&field->ident)->parent->node->class_;
    return parent->type == MIDPAR_CLASSTYPE_UNION;
}

static bool can_default_init_bases(const struct midpar_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        const struct midpar_Class *base = self->bases.arr[i];
        if (!midsema_class_is_default_constructible(
                base, MIDPAR_CLASSACCESS_PROTECTED))
            return false;
    }

    return true;
}

bool midsema_class_implicit_default_ctor_is_deleted(
    const struct midpar_Class *self)
{
    if (!can_default_init_bases(self))
        return true;

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool is_deleted = false;
    bool found_nonconst_variant = false;

    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midpar_VarDeclInst *field = dfields.arr[i];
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
            const struct midpar_Class *subobj =
                &midsema_deref_identptr(&field->type.named)->def->class_;
            enum midpar_ClassAccess priviledge = midsema_class_get_priviledge(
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

static void implicitly_decl_default_ctor(struct midpar_Class *self,
                                         struct midpar_Allocators *allocs)
{
    struct midpar_FuncDecl *ctor = create_method_node(self, allocs);

    struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    *ctor = (struct midpar_FuncDecl){
        .ret = midsema_node_type(MIDPAR_GET_NODE(self)),
        .param_scope =
            midsema_create_scope(scope, MIDPAR_GET_NODE(ctor), allocs,
                                 MIDSEMA_SCOPETYPE_FUNC_PARAMS),
        .def_start = MIDPAR_GET_START(self),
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
static struct midpar_Class *
get_class_from_n_dim_arr(const struct midpar_Type *type)
{
    if (midsema_type_is_class(type))
        return &midsema_deref_identptr(&type->named)->def->class_;

    assert(midsema_type_is_array(type));
    return get_class_from_n_dim_arr(&type->array->elem);
}

bool midsema_class_implicit_dtor_is_deleted(const struct midpar_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!midsema_class_is_destructible(self->bases.arr[i],
                                           MIDPAR_CLASSACCESS_PROTECTED))
            return true;
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool deleted = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        bool variant = field_is_variant(dfields.arr[i]);
        const struct midpar_Type *field = &dfields.arr[i]->type;

        if (!midsema_type_is_class(field) &&
            !midsema_type_is_n_dim_array_of_class(field))
            continue;

        const struct midpar_Class *subobj = get_class_from_n_dim_arr(field);
        assert(subobj);
        if (!subobj) {
            deleted = true;
            break;
        }

        enum midpar_ClassAccess priviledge = midsema_class_get_priviledge(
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

static void implicitly_decl_dtor(struct midpar_Class *self,
                                 struct midpar_Allocators *allocs)
{
    struct midpar_FuncDecl *ctor = create_method_node(self, allocs);

    struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    *ctor = (struct midpar_FuncDecl){
        .ret = midsema_node_type(MIDPAR_GET_NODE(self)),
        .param_scope =
            midsema_create_scope(scope, MIDPAR_GET_NODE(ctor), allocs,
                                 MIDSEMA_SCOPETYPE_FUNC_PARAMS),
        .def_start = MIDPAR_GET_START(self),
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

static bool method_is_direct_member(const struct midpar_Class *self,
                                    const struct midpar_FuncDecl *method)
{
    assert(midsema_func_is_method(method));

    const struct midsema_IdentPtr *parent =
        &midpar_func_parent(method)->node->class_.ident;
    return midsema_are_identptrs_eq(parent, &self->ident);
}

// operation can be one of the following:
//      midsema_class_can_copy_init_ex, midsema_class_can_copy_assign_ex
struct midpar_FuncDecl *get_special_op_func(
    const struct midpar_Class *self, struct midpar_TypeDataQual dqual,
    const struct midsema_Scope *scope, enum midpar_ExprValueType arg_val_cat,
    bool operation(const struct midpar_Class *self,
                   const struct midpar_Type *src_type,
                   enum midpar_ExprValueType src_val_cat,
                   const struct midlex_Token *,
                   struct midpar_FuncDecl **out_ctor,
                   const struct midsema_Scope *, struct mid_DiagVec *))
{
    struct midpar_Type arg = midpar_create_named_type(
        self->ident, self->type == MIDPAR_CLASSTYPE_UNION
                         ? MIDPAR_TYPESPEC_UNION
                         : MIDPAR_TYPESPEC_STRUCT);
    arg.dquals.arr[0] = dqual;

    struct midpar_FuncDecl *ctor;
    bool success =
        operation(self, &arg, arg_val_cat, nullptr, &ctor, scope, nullptr);

    midpar_type_deinit(&arg);
    return success ? ctor : nullptr;
}

static bool default_ctor_is_trivial(const struct midpar_Class *self,
                                    const struct midpar_FuncDecl *ctor)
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
        const struct midpar_FuncDecl *child =
            midsema_class_default_ctor(self->bases.arr[i]);
        if (!child || !default_ctor_is_trivial(self->bases.arr[i], child))
            return false;
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool trivial = true;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midpar_Type *ftype = &dfields.arr[i]->type;
        if (!midsema_type_is_class(ftype) &&
            !midsema_type_is_array_of_class(ftype))
            continue;

        const struct midpar_Class *subobj = get_class_from_n_dim_arr(ftype);
        const struct midpar_FuncDecl *subobj_ctor =
            midsema_class_default_ctor(subobj);
        if (!subobj_ctor || !default_ctor_is_trivial(subobj, subobj_ctor)) {
            trivial = false;
            break;
        }
    }

    return trivial;
}

static bool special_memb_func_is_trivial(const struct midpar_Class *self,
                                         const struct midpar_FuncDecl *func)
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

    struct midpar_TypeDataQual arg_dqual =
        func->params.arr[0]->insts.arr[0]->type.dquals.arr[0];
    enum midpar_ExprValueType val_cat =
        midsema_func_is_copy_ctor(func) || midsema_func_is_copy_assign(func)
            ? MIDPAR_EXPRVALUE_LVALUE
            : MIDPAR_EXPRVALUE_PRVALUE;
    auto operation = midsema_func_is_ctor(func)
                         ? midsema_class_can_copy_init_ex
                         : midsema_class_can_copy_assign_ex;

    for (mid_isize i = 0; i < self->bases.len; ++i) {
        struct midpar_FuncDecl *child = get_special_op_func(
            self->bases.arr[i], arg_dqual, scope, val_cat, operation);

        if (!child || !method_is_direct_member(self->bases.arr[i], child) ||
            !special_memb_func_is_trivial(self->bases.arr[i], child))
            return false;
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool trivial = true;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midpar_Type *ftype = &dfields.arr[i]->type;
        if (!midsema_type_is_class(ftype) &&
            !midsema_type_is_array_of_class(ftype))
            continue;

        const struct midpar_Class *subobj = get_class_from_n_dim_arr(ftype);
        struct midpar_FuncDecl *child =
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
static bool can_copy_with_class_subobj(const struct midpar_Class *self,
                                       const struct midpar_Class *subobj,
                                       struct midpar_TypeDataQual copy_dqual,
                                       bool variant_field)
{
    const struct midsema_Scope *self_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;
    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(subobj, self_scope);

    if (!midsema_class_is_destructible(subobj, priviledge))
        return false;

    struct midpar_FuncDecl *ctor = get_special_op_func(
        subobj, copy_dqual, self_scope, MIDPAR_EXPRVALUE_LVALUE,
        midsema_class_can_copy_init_ex);

    if (!ctor)
        return false;
    return !variant_field || special_memb_func_is_trivial(subobj, ctor);
}

// can the implicit move-ctor move a sub object of the given class.
// move_dqual                   - the data qualifier of the move ctor.
// variant_field                - is the sub object a variant field?
static bool can_move_with_class_subobj(const struct midpar_Class *self,
                                       const struct midpar_Class *subobj,
                                       struct midpar_TypeDataQual move_dqual,
                                       bool variant_field)
{
    const struct midsema_Scope *self_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;
    enum midpar_ClassAccess priviledge =
        midsema_class_get_priviledge(subobj, self_scope);

    if (!midsema_class_is_destructible(subobj, priviledge))
        return false;

    struct midpar_FuncDecl *ctor = get_special_op_func(
        subobj, move_dqual, self_scope, MIDPAR_EXPRVALUE_PRVALUE,
        midsema_class_can_copy_init_ex);

    if (!ctor)
        return false;
    return !variant_field || special_memb_func_is_trivial(subobj, ctor);
}

// can the implicit copy-assign copy a sub object of the given class.
// copy_dqual                   - the data qualifier of the copy assignment.
// variant_field                - is the sub object a variant field?
static bool can_copy_assign_with_class_subobj(
    const struct midpar_Class *self, const struct midpar_Class *subobj,
    struct midpar_TypeDataQual copy_dqual, bool variant_field)
{
    const struct midsema_Scope *self_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    // FIXME: do a qualified operator overload lookup instead of an unqualified
    //        one.
    struct midpar_FuncDecl *func = get_special_op_func(
        subobj, copy_dqual, self_scope, MIDPAR_EXPRVALUE_LVALUE,
        midsema_class_can_copy_assign_ex);

    if (!func)
        return false;
    return !variant_field || special_memb_func_is_trivial(subobj, func);
}

// can the implicit move-assign copy a sub object of the given class.
// copy_dqual                   - the data qualifier of the copy assignment.
// variant_field                - is the sub object a variant field?
static bool can_move_assign_with_class_subobj(
    const struct midpar_Class *self, const struct midpar_Class *subobj,
    struct midpar_TypeDataQual copy_dqual, bool variant_field)
{
    const struct midsema_Scope *self_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    // FIXME: do a qualified operator overload lookup instead of an unqualified
    //        one.
    struct midpar_FuncDecl *func = get_special_op_func(
        subobj, copy_dqual, self_scope, MIDPAR_EXPRVALUE_XVALUE,
        midsema_class_can_copy_assign_ex);

    if (!func)
        return false;
    return !variant_field || special_memb_func_is_trivial(subobj, func);
}

static bool has_user_defined_move(const struct midpar_Class *self)
{
    struct midpar_FuncDeclPVec methods = midsema_class_nonstatic_methods(self);

    bool found_move = false;
    for (mid_isize i = 0; i < methods.len; ++i) {
        if (MIDPAR_GET_IS_IMPLICIT(methods.arr[i]))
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
    const struct midpar_Class *self, struct midpar_TypeDataQual arg_dqual,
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
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midpar_Type *field = &dfields.arr[i]->type;
        bool variant = field_is_variant(dfields.arr[i]);

        if (field->rv_ref) {
            deleted = true;
            break;
        } else if (midsema_type_is_class(field) ||
                   midsema_type_is_n_dim_array_of_class(field)) {
            const struct midpar_Class *subobj = get_class_from_n_dim_arr(field);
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
    const struct midpar_Class *self, struct midpar_TypeDataQual arg_dqual)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!can_move_with_class_subobj(self, self->bases.arr[i], arg_dqual,
                                        false))
            return true;
    }

    bool is_deleted = false;
    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        bool variant = field_is_variant(dfields.arr[i]);
        const struct midpar_Type *field = &dfields.arr[i]->type;

        if (!midsema_type_is_class(field) &&
            !midsema_type_is_n_dim_array_of_class(field))
            continue;

        const struct midpar_Class *subobj = get_class_from_n_dim_arr(field);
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
    const struct midpar_Class *self, struct midpar_TypeDataQual arg_dqual,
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

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool deleted = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        bool variant = field_is_variant(dfields.arr[i]);
        const struct midpar_Type *field = &dfields.arr[i]->type;

        if (midsema_type_is_ref(field)) {
            deleted = true;
            break;
        } else if (midsema_type_is_class(field) ||
                   midsema_type_is_n_dim_array_of_class(field)) {
            const struct midpar_Class *subobj = get_class_from_n_dim_arr(field);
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
    const struct midpar_Class *self, struct midpar_TypeDataQual arg_dqual)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!can_copy_assign_with_class_subobj(self, self->bases.arr[i],
                                               arg_dqual, false))
            return true;
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool deleted = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        bool variant = field_is_variant(dfields.arr[i]);
        const struct midpar_Type *ftype = &dfields.arr[i]->type;

        if (midsema_type_is_ref(ftype)) {
            deleted = true;
            break;
        } else if (midsema_type_is_class(ftype) ||
                   midsema_type_is_n_dim_array_of_class(ftype)) {
            const struct midpar_Class *subobj = get_class_from_n_dim_arr(ftype);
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

static void create_func_param_inst(const struct midpar_Type *type,
                                   const char *name,
                                   struct midpar_VarDecl *vdecl,
                                   struct midsema_Scope *param_scope,
                                   struct midpar_Allocators *allocs)
{
    struct midpar_ASTNode *node;
    midgen_bumpmalloc(&allocs->ast, &node);

    *node = (struct midpar_ASTNode){.parent = MIDPAR_GET_NODE(vdecl),
                                    .start = MIDPAR_GET_START(vdecl),
                                    .type = MIDPAR_ASTNODETYPE_VAR_DECL_INST};

    struct midpar_VarDeclInst *var = &node->var_inst;
    midgen_dynpush(&vdecl->insts, var);

    *var = (struct midpar_VarDeclInst){.type = midpar_copy_type(type),
                                       .name = name};

    midsema_add_var_to_scope(var, param_scope);

    struct mid_DiagVec diags_mask = {};
    midsema_typecheck_var_decl_inst(var, param_scope, allocs, &diags_mask);

    assert(diags_mask.len == 0); // no errors or warnings should have occurred
    midgen_dyndeinit(&diags_mask, middiag_deinit);
}

static void create_func_param(const struct midpar_Type *type, const char *name,
                              struct midpar_FuncDecl *func,
                              struct midpar_Allocators *allocs)
{
    struct midpar_ASTNode *node;
    midgen_bumpmalloc(&allocs->ast, &node);

    *node = (struct midpar_ASTNode){.parent = MIDPAR_GET_NODE(func),
                                    .start = MIDPAR_GET_START(func),
                                    .type = MIDPAR_ASTNODETYPE_VAR_DECL};

    create_func_param_inst(type, name, &node->var_decl, func->param_scope,
                           allocs);

    midgen_dynpush(&func->params, &node->var_decl);
}

static bool has_const_copy_ctor(const struct midpar_Class *self)
{
    struct midpar_FuncDeclPVec ctors = midsema_class_copy_ctors(self);

    bool has_const = false;
    for (mid_isize i = 0; i < ctors.len; ++i) {
        struct midpar_VarDeclInst *param =
            ctors.arr[i]->params.arr[0]->insts.arr[0];
        if (param->type.dquals.arr[0].is_const) {
            has_const = true;
            break;
        }
    }

    midgen_dyndeinit(&ctors);
    return has_const;
}

static bool has_const_copy_assign(const struct midpar_Class *self)
{
    struct midpar_FuncDeclPVec methods = midsema_class_nonstatic_methods(self);

    bool has_const = false;
    for (mid_isize i = 0; i < methods.len; ++i) {
        if (!midsema_func_is_copy_assign(methods.arr[i]))
            continue;

        struct midpar_VarDeclInst *param =
            methods.arr[i]->params.arr[0]->insts.arr[0];
        if (!midsema_type_is_ref(&param->type) ||
            param->type.dquals.arr[0].is_const) {
            has_const = true;
            break;
        }
    }

    midgen_dyndeinit(&methods);
    return has_const;
}

static bool is_implicitly_decl_copy_ctor_const(const struct midpar_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!has_const_copy_ctor(self->bases.arr[i]))
            return false;
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool is_const = true;

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midpar_Type *field = &dfields.arr[i]->type;
        if (!midsema_type_is_class(field) &&
            !midsema_type_is_array_of_class(field))
            continue;

        const struct midpar_Class *class_ =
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
    struct midpar_Class *self, struct midpar_FuncDecl *ctor,
    struct midpar_Allocators *allocs, bool is_copy)
{
    struct midpar_Type param_type = midpar_create_named_type(
        self->ident, self->type == MIDPAR_CLASSTYPE_UNION
                         ? MIDPAR_TYPESPEC_UNION
                         : MIDPAR_TYPESPEC_STRUCT);

    if (is_copy) {
        param_type.lv_ref = true;
        param_type.dquals.arr[0].is_const =
            is_implicitly_decl_copy_ctor_const(self);
    } else {
        param_type.rv_ref = true;
    }

    create_func_param(&param_type, nullptr, ctor, allocs);

    midpar_type_deinit(&param_type);
}

// is_copy              - if true, a copy constructor is generated,
//                        otherwise a move constructor is generated
static void implicitly_decl_copy_ctor(struct midpar_Class *self,
                                      struct midpar_Allocators *allocs,
                                      bool is_copy)
{
    struct midpar_FuncDecl *ctor = create_method_node(self, allocs);

    struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    *ctor = (struct midpar_FuncDecl){
        .ret = midsema_node_type(MIDPAR_GET_NODE(self)),
        .param_scope =
            midsema_create_scope(scope, MIDPAR_GET_NODE(ctor), allocs,
                                 MIDSEMA_SCOPETYPE_FUNC_PARAMS),
        .def_start = MIDPAR_GET_START(self),
        .has_def = true,
        .is_tor = true};

    create_implicitly_decl_copy_ctor_param(self, ctor, allocs, is_copy);

    struct midpar_TypeDataQual arg_dqual =
        ctor->params.arr[0]->insts.arr[0]->type.dquals.arr[0];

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
is_implicitly_decl_copy_assign_const(const struct midpar_Class *self)
{
    for (mid_isize i = 0; i < self->bases.len; ++i) {
        if (!has_const_copy_assign(self->bases.arr[i]))
            return false;
    }

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool is_const = true;

    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midpar_Type *field = &dfields.arr[i]->type;
        if (!midsema_type_is_class(field) &&
            !midsema_type_is_array_of_class(field))
            continue;

        const struct midpar_Class *class_ =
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
    struct midpar_Class *self, struct midpar_FuncDecl *ctor,
    struct midpar_Allocators *allocs, bool is_copy)
{
    struct midpar_Type param_type = midpar_create_named_type(
        self->ident, self->type == MIDPAR_CLASSTYPE_UNION
                         ? MIDPAR_TYPESPEC_UNION
                         : MIDPAR_TYPESPEC_STRUCT);

    if (is_copy) {
        param_type.lv_ref = true;
        param_type.dquals.arr[0].is_const =
            is_implicitly_decl_copy_assign_const(self);
    } else {
        param_type.rv_ref = true;
    }

    create_func_param(&param_type, nullptr, ctor, allocs);

    midpar_type_deinit(&param_type);
}

// is_copy              - if true, a copy-assign overload is generated,
//                        otherwise a move-assign overload is generated
static void implicitly_decl_assign(struct midpar_Class *self,
                                   struct midpar_Allocators *allocs,
                                   bool is_copy)
{
    struct midpar_FuncDecl *func = create_method_node(self, allocs);

    struct midsema_Scope *scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    *func = (struct midpar_FuncDecl){
        .ret = midsema_node_type(MIDPAR_GET_NODE(self)),
        .param_scope =
            midsema_create_scope(scope, MIDPAR_GET_NODE(func), allocs,
                                 MIDSEMA_SCOPETYPE_FUNC_PARAMS),
        .def_start = MIDPAR_GET_START(self),
        .op_overload = MIDPAR_EXPRTYPE_ASSIGN,
        .is_op_overload = true,
        .has_def = true};
    func->ret.lv_ref = true;

    create_implicitly_decl_assign_param(self, func, allocs, is_copy);

    struct midpar_TypeDataQual arg_dqual =
        func->params.arr[0]->insts.arr[0]->type.dquals.arr[0];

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

static bool can_implicitly_decl_copy_assign(const struct midpar_Class *self)
{
    if (midsema_class_is_anonymous_union(self))
        return false;

    struct midpar_FuncDeclPVec methods = midsema_class_nonstatic_methods(self);

    bool can_decl = true;
    for (mid_isize i = 0; i < methods.len; ++i) {
        if (MIDPAR_GET_IS_IMPLICIT(methods.arr[i]))
            continue;

        if (midsema_func_is_copy_assign(methods.arr[i])) {
            can_decl = false;
            break;
        }
    }

    midgen_dyndeinit(&methods);
    return can_decl;
}

static bool can_implicitly_decl_move_assign(const struct midpar_Class *self)
{
    if (self->is_closure || midsema_class_is_anonymous_union(self))
        return false;

    struct midpar_FuncDeclPVec methods = midsema_class_nonstatic_methods(self);

    bool can_decl = true;
    for (mid_isize i = 0; i < methods.len; ++i) {
        if (MIDPAR_GET_IS_IMPLICIT(methods.arr[i]))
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
    struct midpar_Class *self, struct midpar_Allocators *allocs)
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

struct midpar_FuncDeclPVec
midsema_class_nonstatic_methods(const struct midpar_Class *self)
{
    struct midpar_FuncDeclPVec methods = {};

    for (mid_isize i = 0; i < self->childs.len; ++i) {
        struct midpar_ASTNode *child = self->childs.arr[i];
        if (child->err)
            continue;
        if (child->type != MIDPAR_ASTNODETYPE_FUNC_DECL)
            continue;

        if (!already_found_func(&methods, &child->func_decl))
            midgen_dynpush(&methods, &child->func_decl);
    }

    return methods;
}

bool midsema_class_is_union_like(const struct midpar_Class *self)
{
    if (self->type == MIDPAR_CLASSTYPE_UNION)
        return true;

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonstatic_dfields(self);

    bool union_like = false;
    for (mid_isize i = 0; i < dfields.len; ++i) {
        const struct midpar_VarDeclInst *field = dfields.arr[i];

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

bool midsema_class_is_anonymous_union(const struct midpar_Class *self)
{
    return !self->name && !self->var && self->type == MIDPAR_CLASSTYPE_UNION;
}

bool midsema_class_is_destructible(const struct midpar_Class *self,
                                   enum midpar_ClassAccess priviledge)
{
    const struct midpar_FuncDecl *dtor = midsema_class_dtor(self);
    if (!dtor)
        return false;

    return !dtor->quals.is_delete &&
           can_access_field(self, MIDPAR_GET_NODE(dtor), priviledge);
}

static struct midpar_FuncDecl *
get_accessible_method(const struct midpar_Class *self,
                      const struct midpar_FuncDeclPVec *methods,
                      enum midpar_ClassAccess priviledge)
{
    for (mid_isize i = 0; i < methods->len; ++i) {
        if (can_access_field(self, MIDPAR_GET_NODE(methods->arr[i]),
                             priviledge)) {
            return methods->arr[i];
        }
    }

    return nullptr;
}

bool midsema_class_is_copyable(const struct midpar_Class *self,
                               enum midpar_ClassAccess priviledge)
{
    struct midpar_FuncDeclPVec ctors = midsema_class_copy_ctors(self);

    const struct midpar_FuncDecl *ctor =
        get_accessible_method(self, &ctors, priviledge);

    midgen_dyndeinit(&ctors);
    return ctor != nullptr;
}

bool midsema_class_is_movable(const struct midpar_Class *self,
                              enum midpar_ClassAccess priviledge)
{
    struct midpar_FuncDeclPVec ctors = midsema_class_move_ctors(self);

    const struct midpar_FuncDecl *ctor =
        get_accessible_method(self, &ctors, priviledge);

    midgen_dyndeinit(&ctors);
    return ctor != nullptr;
}

// generates a <param_name>.<field> expression
// tok                      - the token the expr will reference.
// is_copy                  - is this a copy or a move function?
static struct midpar_Expr *create_field_expr(struct midpar_ASTNode *parent,
                                             struct midpar_Class *class,
                                             struct midpar_VarDeclInst *field,
                                             const struct midlex_Token *tok,
                                             bool is_copy,
                                             struct midpar_Allocators *allocs)
{
    struct midpar_Expr *expr = midpar_create_expr_node(parent, tok, allocs);
    MIDPAR_GET_IS_IMPLICIT(expr) = true;

    *expr = (struct midpar_Expr){
        .info.extra_node = MIDPAR_GET_NODE(class),
        .node = MIDPAR_GET_NODE(field),
        .type = MIDPAR_EXPRTYPE_SPECIAL_MEMB_FUNC_PARAM_FIELD,
        .ret = midpar_copy_type(&field->type),
        .valtype = is_copy ? MIDPAR_EXPRVALUE_LVALUE : MIDPAR_EXPRVALUE_XVALUE,
        .typechecked = true,
    };

    return expr;
}

static void define_implicit_copy_or_move_ctor(struct midpar_FuncDecl *ctor,
                                              struct midpar_Allocators *allocs)
{
    struct midsema_Scope *scope = midsema_setup_func_def_scope(ctor, allocs);
    midpar_func_ident(ctor)->func_info.def_scope = scope;

    struct midpar_Class *class = midsema_get_method_class(ctor);
    if (class->type == MIDPAR_CLASSTYPE_UNION)
        return;

    bool is_copy = midsema_func_is_copy_ctor(ctor);

    struct midpar_VarDeclInstPVec dfields =
        midsema_class_nonvariant_nonstatic_dfields(class);

    for (mid_isize i = 0; i < dfields.len; ++i) {
        struct midpar_VarDeclInst *field = dfields.arr[i];

        struct midpar_ASTNode *node;
        midgen_bumpmalloc(&allocs->ast, &node);
        *node =
            (struct midpar_ASTNode){.parent = MIDPAR_GET_NODE(ctor),
                                    .start = MIDPAR_GET_START(ctor),
                                    .type = MIDPAR_ASTNODETYPE_CTOR_MEMB_INIT,
                                    .is_implicit = true};

        struct midpar_CtorMemberInit *init = &node->memb_init;
        midgen_dynpush(&ctor->memb_inits, init);

        init->name = field->name;
        midgen_dynpush(&init->args,
                       create_field_expr(MIDPAR_GET_NODE(init), class, field,
                                         MIDPAR_GET_START(ctor), is_copy,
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

void midsema_class_define_implicit_copy_ctor(struct midpar_FuncDecl *ctor,
                                             struct midpar_Allocators *allocs)
{
    if (ctor->default_body_generated)
        return;
    ctor->default_body_generated = true;

    define_implicit_copy_or_move_ctor(ctor, allocs);
}

void midsema_class_define_implicit_move_ctor(struct midpar_FuncDecl *ctor,
                                             struct midpar_Allocators *allocs)
{
    if (ctor->default_body_generated)
        return;
    ctor->default_body_generated = true;

    define_implicit_copy_or_move_ctor(ctor, allocs);
}

void midsema_class_define_implicit_default_ctor(
    struct midpar_FuncDecl *ctor, struct midpar_Allocators *allocs)
{
    if (ctor->default_body_generated)
        return;
    ctor->default_body_generated = true;

    midpar_func_ident(ctor)->func_info.def_scope =
        midsema_setup_func_def_scope(ctor, allocs);
}

void midsema_class_define_implicit_special_memb_func(
    struct midpar_FuncDecl *func, struct midpar_Allocators *allocs)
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

static struct midpar_VarDeclInst *
create_var_decl_inst(const char *name, struct midpar_Class *closure,
                     struct midpar_Allocators *allocs)
{
    struct midsema_Scope *scope =
        midsema_deref_identptr(&closure->ident)->class_info.def_scope;

    struct midpar_ASTNode *decl_node;
    midgen_bumpmalloc(&allocs->ast, &decl_node);
    *decl_node = (struct midpar_ASTNode){
        .parent = MIDPAR_GET_NODE(closure),
        .start = MIDPAR_GET_START(closure),
        .type = MIDPAR_ASTNODETYPE_VAR_DECL,
        .is_implicit = true,
    };
    midgen_dynpush(&closure->childs, decl_node);
    midgen_dynpush(&closure->priv_childs, decl_node);

    struct midpar_ASTNode *var_node;
    midgen_bumpmalloc(&allocs->ast, &var_node);
    *var_node = (struct midpar_ASTNode){
        .parent = decl_node,
        .start = MIDPAR_GET_START(closure),
        .type = MIDPAR_ASTNODETYPE_VAR_DECL_INST,
        .is_implicit = true,
    };
    struct midpar_VarDeclInst *var = &var_node->var_inst;
    midgen_dynpush(&decl_node->var_decl.insts, var);
    var->name = name;

    midgen_dynpush(&scope->idents, ((struct midsema_Ident){
                                       .name = name,
                                       .parent = scope,
                                       .decl = MIDPAR_GET_NODE(var),
                                       .def = MIDPAR_GET_NODE(var),
                                       .type = MIDSEMA_IDENTTYPE_VAR,
                                   }));
    var->ident =
        midsema_create_identptr(&scope->idents.arr[scope->idents.len - 1]);

    return var;
}

static void create_capture_field(const struct midsema_Ident *ident, bool is_ref,
                                 struct midpar_Class *closure,
                                 struct midpar_Allocators *allocs)
{
    struct midpar_VarDeclInst *var =
        create_var_decl_inst(ident->name, closure, allocs);

    assert(ident->decl->type == MIDPAR_ASTNODETYPE_VAR_DECL_INST);
    struct midpar_VarDeclInst *src_var = &ident->decl->var_inst;
    var->init_kind = MIDSEMA_INIT_DEFAULT_INIT;
    var->typechecked = true;

    if (is_ref) {
        var->type = midpar_copy_type(&src_var->type);
        var->type.lv_ref = true;
        var->type.rv_ref = false;
    } else {
        var->type = midsema_cvref_unqualify_type(&src_var->type);
    }
}

static void create_closure_this_field(struct midpar_Class *closure,
                                      const struct midpar_Type *type,
                                      struct midpar_Allocators *allocs)
{
    struct midpar_VarDeclInst *var =
        create_var_decl_inst("__this", closure, allocs);

    var->init_kind = MIDSEMA_INIT_DEFAULT_INIT;
    var->typechecked = true;
    var->type = midpar_copy_type(type);

    // if the closure already has another "this" field something went hella
    // wrong
    assert(!closure->closure_this_field);
    closure->closure_this_field = var;
}

static void create_closure_fields(struct midpar_ExprLambda *lambda,
                                  struct midpar_Allocators *allocs)
{
    for (mid_isize i = 0; i < lambda->captures.len; ++i) {
        const struct midpar_LambdaCapture *cap = lambda->captures.arr[i];
        if (MIDPAR_GET_ERR(cap))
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
        lambda->cap_default == MIDPAR_LAMBDA_CAPTURE_DEFAULT_BY_REF;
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
create_closure_call_op_params(struct midpar_FuncDecl *call_op,
                              struct midpar_Class *closure,
                              const struct midpar_VarDeclPVec *src_params,
                              struct midpar_Allocators *allocs)
{
    midgen_dynreserve(&call_op->params, src_params->len);

    // NOTE: we need to get the parent scope from the closure cuz we can't find
    //       function's parent directly before creating the param scope.
    struct midsema_Scope *closure_scope =
        midsema_deref_identptr(&closure->ident)->class_info.def_scope;

    call_op->param_scope =
        midsema_create_scope(closure_scope, MIDPAR_GET_NODE(call_op), allocs,
                             MIDSEMA_SCOPETYPE_FUNC_PARAMS);
    midgen_dynpush(&closure_scope->childs, call_op->param_scope);

    struct mid_DiagVec diag_mask = {};

    for (mid_isize i = 0; i < src_params->len; ++i) {
        struct midpar_ASTNode *param_node;
        midgen_bumpmalloc(&allocs->ast, &param_node);
        midpar_copy_node(param_node, MIDPAR_GET_NODE(src_params->arr[i]),
                         MIDPAR_GET_NODE(call_op), call_op->param_scope, allocs,
                         &diag_mask);

        assert(param_node->type == MIDPAR_ASTNODETYPE_VAR_DECL);
        midgen_dynpush(&call_op->params, &param_node->var_decl);
    }

    midgen_dyndeinit(&diag_mask, middiag_deinit);
}

static void
create_closure_call_op_body(struct midpar_FuncDecl *call_op,
                            const struct midpar_ASTNodePVec *src_body,
                            struct midpar_Allocators *allocs)
{
    struct midsema_Scope *parent = midpar_func_parent(call_op);
    struct midsema_Scope *body_scope = midsema_create_scope(
        parent, MIDPAR_GET_NODE(call_op), allocs, MIDSEMA_SCOPETYPE_FUNC);
    midgen_dynpush(&parent->childs, body_scope);

    midpar_func_ident(call_op)->func_info.def_scope = body_scope;

    struct mid_DiagVec diag_mask = {};

    call_op->nodes = midpar_copy_nodepvec(src_body, MIDPAR_GET_NODE(call_op),
                                          body_scope, allocs, &diag_mask);

    midgen_dyndeinit(&diag_mask, middiag_deinit);
}

static void create_closure_call_op(struct midpar_ExprLambda *lambda,
                                   struct midpar_Allocators *allocs)
{
    struct midpar_Class *closure = lambda->closure;
    struct midsema_Scope *scope =
        midsema_deref_identptr(&closure->ident)->class_info.def_scope;

    struct midpar_ASTNode *op_node;
    midgen_bumpmalloc(&allocs->ast, &op_node);
    midgen_dynpush(&closure->childs, op_node);
    midgen_dynpush(&closure->pub_childs, op_node);
    *op_node = (struct midpar_ASTNode){.parent = MIDPAR_GET_NODE(closure),
                                       .start = MIDPAR_GET_START(closure),
                                       .type = MIDPAR_ASTNODETYPE_FUNC_DECL,
                                       .is_implicit = true};

    struct midpar_FuncDecl *op = &op_node->func_decl;
    *op = (struct midpar_FuncDecl){
        .ret = midpar_copy_type(&lambda->ret),
        .def_start = MIDPAR_GET_START(closure),
        .ident_idx = scope->idents.len,
        .is_op_overload = true,
        .op_overload = MIDPAR_EXPRTYPE_FUNC_CALL,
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

void midsema_class_create_closure(struct midpar_ExprLambda *lambda,
                                  struct midsema_Scope *scope,
                                  struct midpar_Allocators *allocs)
{
    scope = find_closure_parent_scope(scope);
    assert(scope);

    struct midpar_ASTNode *closure_node;
    midgen_bumpmalloc(&allocs->ast, &closure_node);
    lambda->closure = &closure_node->class_;

    *closure_node = (struct midpar_ASTNode){.parent = MIDPAR_GET_NODE(lambda),
                                            .start = MIDPAR_GET_START(lambda),
                                            .type = MIDPAR_ASTNODETYPE_CLASS,
                                            .is_implicit = true};
    lambda->closure->type = MIDPAR_CLASSTYPE_CLASS;
    lambda->closure->def_start = MIDPAR_GET_START(lambda);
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
