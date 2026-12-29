#include "parser/class.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "macros.h"
#include "parser/allocator.h"
#include "parser/ast.h"
#include "parser/astvec.h"
#include "parser/find_twin.h"
#include "parser/func_decl.h"
#include "parser/scope.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/class.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include "sema/typecheck.h"

void midpar_class_deinit(struct midpar_Class *self)
{
    midgen_dyndeinit(&self->childs);
    midgen_dyndeinit(&self->pub_childs);
    midgen_dyndeinit(&self->priv_childs);
    midgen_dyndeinit(&self->prot_childs);
    midgen_dyndeinit(&self->bases);
    midgen_dyndeinit(&self->virt_bases);
}

// takes an array of ptrs to nodes in old_nodes and transforms each ptr to the
// one at the same idx in new_nodes
static struct midpar_ASTNodePVec
transf_node_ptrs(const struct midpar_ASTNodePVec *ptrs,
                 struct midpar_ASTNode *const *old_nodes,
                 struct midpar_ASTNode *const *new_nodes, mid_isize n_nodes)
{
    struct midpar_ASTNodePVec ret = {};
    midgen_dynreserve(&ret, ptrs->len);

    for (mid_isize p_i = 0; p_i < ptrs->len; ++p_i) {
        mid_isize n_i;
        for (n_i = 0; n_i < n_nodes; ++n_i) {
            if (old_nodes[n_i] == ptrs->arr[p_i])
                break;
        }

        if (n_i == n_nodes)
            MID_CRASH("ptr not in old_nodes");

        midgen_dynpush(&ret, new_nodes[n_i]);
    }

    return ret;
}

void midpar_copy_class(struct midpar_Class *dest,
                       const struct midpar_Class *src,
                       struct midsema_Scope *dest_scope,
                       struct midpar_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
    // TODO: implement copying base classes too

    *dest = *src;

    struct midsema_Ident ident = {
        .name = dest->name,
        .parent = dest_scope,
        .decl = MIDPAR_GET_NODE(dest),
        .def = MIDPAR_GET_NODE(dest),
        .type = MIDSEMA_IDENTTYPE_NAMESPACE,
    };

    struct midsema_Ident *old_ident = midsema_add_ident(dest_scope, &ident);
    if (old_ident)
        dest->ident = midsema_create_identptr(old_ident);
    else
        dest->ident = midsema_identptr_to_last(dest_scope);

    if (dest->childs.len > 0) {
        struct midsema_Scope *child_scope;
        midgen_bumpmalloc(&allocs->scope, &child_scope);
        *child_scope =
            (struct midsema_Scope){.parent = midpar_class_parent(dest),
                                   .node = MIDPAR_GET_NODE(dest),
                                   .type = MIDSEMA_SCOPETYPE_CLASS};
        midsema_deref_identptr(&dest->ident)->class_info.def_scope =
            child_scope;

        dest->childs = midpar_copy_nodepvec(&src->childs, MIDPAR_GET_NODE(dest),
                                            child_scope, allocs, diags);
        dest->pub_childs = transf_node_ptrs(&src->pub_childs, src->childs.arr,
                                            dest->childs.arr, src->childs.len);
        dest->priv_childs = transf_node_ptrs(&src->priv_childs, src->childs.arr,
                                             dest->childs.arr, src->childs.len);
        dest->prot_childs = transf_node_ptrs(&src->prot_childs, src->childs.arr,
                                             dest->childs.arr, src->childs.len);
    }

    dest->decl_list = midpar_copy_var_vec(
        &src->decl_list, MIDPAR_GET_NODE(dest), dest_scope, allocs, diags);
}

struct midsema_Scope *midpar_class_parent(const struct midpar_Class *self)
{
    return self->ident.parent;
}

struct midsema_Scope *midpar_class_scope(const struct midpar_Class *self)
{
    const struct midsema_Ident *ident = midsema_deref_identptr(&self->ident);
    assert(ident->class_info.def_scope);
    return ident->class_info.def_scope;
}

// parses the inheritance part of a class
// class SuperHuman : Human { ... };
//                  ^       ^
//                colon   return
static midlex_TokenIter parse_class_inheritance(struct midpar_Class *self,
                                                midlex_TokenIter colon,
                                                struct mid_DiagVec *diags)
{
    midlex_TokenIter ident = colon + 1;
    if (ident->type != MIDLEX_TOKENTYPE_IDENTIFIER) {
        midgen_dynpush(diags, middiag_expected_token_err("identifier", colon));
        return ident;
    }

    const char *super_name = ident->ident;
    struct midpar_Class *super =
        &midsema_find_ident(midpar_class_parent(self), super_name)->def->class_;

    if (!super) {
        midgen_dynpush(diags, middiag_ident_undeclared_err(super_name, ident));
    } else if (MIDPAR_GET_TYPE(super) != MIDPAR_ASTNODETYPE_CLASS) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, ident,
                                  "'%s' is not a defined class", super_name));
    } else {
        midgen_dynpush(&self->bases, super);
    }

    return ident + 1;
}

static enum midpar_ClassType parse_class_type(midlex_TokenIter start)
{
    if (start->type == MIDLEX_TOKENTYPE_UNION) {
        return MIDPAR_CLASSTYPE_UNION;
    } else if (start->type == MIDLEX_TOKENTYPE_STRUCT) {
        return MIDPAR_CLASSTYPE_STRUCT;
    } else if (start->type == MIDLEX_TOKENTYPE_CLASS) {
        return MIDPAR_CLASSTYPE_CLASS;
    } else {
        MID_CRASH("tried to parse something that isn't a class");
    }
}

static void add_class_to_scope(struct midsema_Scope *scope,
                               struct midpar_Class *self)
{
    self->ident.parent = scope;

    enum midsema_IdentType type =
        midpar_node_is_templated(MIDPAR_GET_NODE(self))
            ? MIDSEMA_IDENTTYPE_TMPLT_CLASS
            : MIDSEMA_IDENTTYPE_CLASS;
    const struct midsema_Ident *old = midsema_add_ident(
        scope, &(struct midsema_Ident){.name = self->name,
                                       .decl = MIDPAR_GET_NODE(self),
                                       .type = type});

    if (old) {
        // if this is false then the class exists across multiple scopes which
        // is bad
        assert(old->parent == self->ident.parent);
        self->ident.idx = midsema_ident_idx(old);
    } else {
        self->ident.idx = scope->idents.len - 1;
    }
}

static midlex_TokenIter parse_class_entry(struct midpar_Class *self,
                                          midlex_TokenIter start,
                                          struct midsema_Scope *parent_scope,
                                          struct mid_DiagVec *diags)
{
    self->type = parse_class_type(start);

    midlex_TokenIter name_start = start + 1;
    midlex_TokenIter end = name_start + 1;

    if (midpar_is_scope_res(name_start)) {
        self->ident = midsema_create_identptr(
            midpar_parse_scope_res(name_start, &end, parent_scope, diags));

        if (!midsema_is_identptr_null(&self->ident))
            self->name = midsema_deref_identptr(&self->ident)->name;
        else
            add_class_to_scope(parent_scope, self);
    } else {
        assert(name_start->type == MIDLEX_TOKENTYPE_IDENTIFIER);

        self->name = name_start->ident;
        add_class_to_scope(parent_scope, self);
    }

    if (end->type == MIDLEX_TOKENTYPE_COLON)
        end = parse_class_inheritance(self, end, diags);

    return end;
}

static void parse_node_def(struct midpar_ASTNode *node,
                           struct midsema_Scope *scope,
                           struct midpar_Allocators *allocs,
                           struct mid_DiagVec *diags)
{
    if (node->type == MIDPAR_ASTNODETYPE_VAR_DECL_INST) {
        midpar_parse_var_decl_inst_def(&node->var_inst, scope, allocs, diags);
    } else if (node->type == MIDPAR_ASTNODETYPE_FUNC_DECL) {
        if (node->is_implicit)
            return;

        struct midpar_FuncDecl *func = &node->func_decl;
        for (mid_isize i = 0; i < func->params.len; ++i) {
            midpar_parse_var_decl_inst_def(func->params.arr[i], scope, allocs,
                                           diags);
        }

        // we need to typecheck here so the typechecker can have full knowledge
        // of the class
        midsema_typecheck_func_decl(&node->func_decl, diags);
        if (node->func_decl.def_start) {
            midpar_parse_func_body(&node->func_decl, node->func_decl.def_start,
                                   allocs, diags);
        }
    } else if (node->type == MIDPAR_ASTNODETYPE_CLASS) {
        midpar_parse_class_def(&node->class_, scope, allocs, diags);
    }
}

static struct midsema_Scope *create_scope(struct midsema_Scope *scope,
                                          struct midpar_ASTNode *node,
                                          struct midpar_Allocators *allocs,
                                          enum midsema_ScopeType type)
{
    struct midsema_Scope *child;
    midgen_bumpmalloc(&allocs->scope, &child);
    *child =
        (struct midsema_Scope){.parent = scope, .node = node, .type = type};
    midgen_dynpush(&scope->childs, child);

    return child;
}

static midlex_TokenIter parse_accessspec(midlex_TokenIter start,
                                         enum midpar_ClassAccess *out_spec,
                                         struct mid_DiagVec *diags)
{
    assert(midlex_is_accessspec(start->type));
    if (out_spec) {
        if (start->type == MIDLEX_TOKENTYPE_PUBLIC)
            *out_spec = MIDPAR_CLASSACCESS_PUBLIC;
        else if (start->type == MIDLEX_TOKENTYPE_PRIVATE)
            *out_spec = MIDPAR_CLASSACCESS_PRIVATE;
        else
            *out_spec = MIDPAR_CLASSACCESS_PROTECTED;
    }

    midlex_TokenIter colon = start + 1;
    if (colon->type != MIDLEX_TOKENTYPE_COLON) {
        midgen_dynpush(diags, middiag_expected_token_err("':'", start));
        return colon;
    }
    return colon + 1;
}

static void add_class_def(struct midpar_Class *self, struct mid_DiagVec *diags)
{
    if (!self->name)
        return;

    auto ident = midsema_deref_identptr(&self->ident);
    if (ident->def) {
        midgen_dynpush(
            diags, middiag_ident_redefined_err(self->name, self->def_start));
        midgen_dynpush(diags, middiag_ident_defined_here_note(
                                  self->name, ident->def->start));
        MIDPAR_GET_ERR(self);
    } else {
        ident->def = MIDPAR_GET_NODE(self);
    }
}

static struct midsema_Scope *setup_def_scope(struct midpar_Class *self,
                                             struct midpar_Allocators *allocs)
{
    auto def = &midsema_deref_identptr(&self->ident)->class_info.def_scope;
    if (*def)
        return *def;

    *def = create_scope(midpar_class_parent(self), MIDPAR_GET_NODE(self),
                        allocs, MIDSEMA_SCOPETYPE_CLASS);

    return *def;
}

static void parse_decls(struct midpar_Class *self, midlex_TokenIter lcurly,
                        midlex_TokenIter rcurly,
                        struct midpar_Allocators *allocs,
                        struct mid_DiagVec *diags)
{
    // class members are private by default,
    // struct and union members are public by default
    enum midpar_ClassAccess mode = self->type == MIDPAR_CLASSTYPE_CLASS
                                       ? MIDPAR_CLASSACCESS_PRIVATE
                                       : MIDPAR_CLASSACCESS_PUBLIC;

    struct midsema_Scope *def_scope =
        midsema_deref_identptr(&self->ident)->class_info.def_scope;

    for (midlex_TokenIter i = lcurly + 1; i < rcurly;) {
        if (midlex_is_accessspec(i->type)) {
            i = parse_accessspec(i, &mode, diags);
        } else {
            mid_isize old_len = self->childs.len;

            midpar_parse_node(&self->childs, i, &i, MIDPAR_GET_NODE(self),
                              def_scope,
                              (struct midpar_ParseNodeFlags){.skip_def = true,
                                                             .is_field = true},
                              allocs, diags);

            for (mid_isize i = old_len; i < self->childs.len; ++i) {
                struct midpar_ASTNode *child = self->childs.arr[i];

                if (mode == MIDPAR_CLASSACCESS_PUBLIC)
                    midgen_dynpush(&self->pub_childs, child);
                else if (mode == MIDPAR_CLASSACCESS_PRIVATE)
                    midgen_dynpush(&self->priv_childs, child);
                else
                    midgen_dynpush(&self->prot_childs, child);
            }
        }
    }
}

static void parse_defs(struct midpar_Class *self,
                       struct midpar_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
    auto def_scope = midsema_deref_identptr(&self->ident)->class_info.def_scope;

    for (mid_isize i = 0; i < self->childs.len; ++i)
        parse_node_def(self->childs.arr[i], def_scope, allocs, diags);
}

static midlex_TokenIter parse_class_body_decls(struct midpar_Class *self,
                                               midlex_TokenIter lcurly,
                                               struct midpar_Allocators *allocs,
                                               struct mid_DiagVec *diags)
{
    add_class_def(self, diags);
    setup_def_scope(self, allocs);

#ifdef MIDPAR_DEBUG_LOG_NODES
    printf("CLASS DECLS PASS\n");
#endif

    midlex_TokenIter rcurly = midpar_find_twin_curly(lcurly, nullptr);
    if (!rcurly) {
        midgen_dynpush(diags, middiag_expected_token_err("'}'", lcurly));
        MIDPAR_GET_ERR(self) = true;
        return lcurly + 1;
    }

    parse_decls(self, lcurly, rcurly, allocs, diags);
    midsema_class_implicitly_decl_special_memb_funcs(self, allocs);

    return rcurly + 1;
}

void midpar_parse_class_def(struct midpar_Class *self,
                            struct midsema_Scope *scope,
                            struct midpar_Allocators *allocs,
                            struct mid_DiagVec *diags)
{
#ifdef MIDPAR_DEBUG_LOG_NODES
    printf("CLASS DEFS PASS\n");
    printf("%" MID_PRIdsz " pub childs, %" MID_PRIdsz
           " priv childs, %" MID_PRIdsz " prot childs\n",
           self->pub_childs.len, self->priv_childs.len, self->prot_childs.len);
#endif

    parse_defs(self, allocs, diags);

    for (mid_isize i = 0; i < self->decl_list.len; ++i) {
        midpar_parse_var_decl_inst_def(self->decl_list.arr[i], scope, allocs,
                                       diags);
    }
}

static midlex_TokenIter parse_class_till_instances(
    struct midpar_Class *self, struct midsema_Scope *parent_scope,
    midlex_TokenIter start, bool skip_def, struct midpar_Allocators *allocs,
    struct mid_DiagVec *diags)
{
    *self = (struct midpar_Class){};
    midlex_TokenIter lcurly =
        parse_class_entry(self, start, parent_scope, diags);

    if (lcurly->type == MIDLEX_TOKENTYPE_SEMICOLON) {
        return lcurly;
    } else if (lcurly->type != MIDLEX_TOKENTYPE_L_CURLY) {
        midgen_dynpush(diags, middiag_expected_token_err("';'", start));
        return lcurly;
    }

    self->has_def = true;
    self->def_start = lcurly;

    midlex_TokenIter end = parse_class_body_decls(self, lcurly, allocs, diags);

    if (!skip_def)
        midpar_parse_class_def(self, parent_scope, allocs, diags);

    return end;
}

static midlex_TokenIter parse_class_instances(
    struct midpar_Class *self, struct midsema_Scope *parent_scope,
    const struct midpar_TypeStorQual *squals,
    const struct midpar_TypeDataQual *dquals, midlex_TokenIter start,
    bool skip_def, struct midpar_Allocators *allocs, struct mid_DiagVec *diags)
{
    struct midpar_Type base = midsema_node_type(MIDPAR_GET_NODE(self));
    base.squals = *squals;
    base.dquals.arr[0] = *dquals;

    midlex_TokenIter i = start;
    do {
        struct midpar_VarDeclInst *inst;
        midgen_bumpmalloc(&allocs->ast, (struct midpar_ASTNode **)&inst);

        MIDPAR_GET_PARENT(inst) = MIDPAR_GET_NODE(self);
        MIDPAR_GET_START(inst) = i;
        MIDPAR_GET_TYPE(inst) = MIDPAR_ASTNODETYPE_VAR_DECL_INST;

        midpar_parse_var_decl_inst(
            inst, i, &i, nullptr, 0, &base, parent_scope,
            (struct midpar_ParseVarDeclFlags){.add_to_scope = true,
                                              .skip_init = skip_def},
            allocs, diags);

        midgen_dynpush(&self->decl_list, inst);

        if (i->type != MIDLEX_TOKENTYPE_COMMA)
            break;
        ++i;
    } while (i->type != MIDLEX_TOKENTYPE_SEMICOLON);

    midpar_type_deinit(&base);
    return i;
}

midlex_TokenIter midpar_parse_class(struct midpar_Class *self,
                                    struct midsema_Scope *parent_scope,
                                    midlex_TokenIter start, bool skip_def,
                                    struct midpar_Allocators *allocs,
                                    struct mid_DiagVec *diags)
{
    // classes are parsed in 2 passes, the first pass gets all the declarations
    // while the second pass gets their definitions
    // this is for annoying stuff like
    // class Example {
    //    int x = y;
    //    int y;
    // };
    // among other stuff

    struct midpar_TypeStorQual squals = {};
    struct midpar_TypeDataQual dquals = {};
    start = midpar_parse_quals(start, &squals, &dquals, diags);

    midlex_TokenIter body_end = parse_class_till_instances(
        self, parent_scope, start, skip_def, allocs, diags);

    if (body_end->type == MIDLEX_TOKENTYPE_SEMICOLON)
        return body_end;

    return parse_class_instances(self, parent_scope, &squals, &dquals, body_end,
                                 skip_def, allocs, diags);
}

const char *midpar_class_type_to_str(enum midpar_ClassType type)
{
    switch (type) {
    case MIDPAR_CLASSTYPE_CLASS:
        return "CLASS";

    case MIDPAR_CLASSTYPE_STRUCT:
        return "STRUCT";

    case MIDPAR_CLASSTYPE_UNION:
        return "UNION";
    }
}

const char *midpar_class_access_to_str(enum midpar_ClassAccess access)
{
    switch (access) {
    case MIDPAR_CLASSACCESS_PUBLIC:
        return "PUBLIC";

    case MIDPAR_CLASSACCESS_PROTECTED:
        return "PROTECTED";

    case MIDPAR_CLASSACCESS_PRIVATE:
        return "PRIVATE";
    }
}
