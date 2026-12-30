#include "parser/template.h"
#include "ast/allocator.h"
#include "ast/ast_vec.h"
#include "diag.h"
#include "generics/bumpalloc.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/token_type.h"
#include "macros.h"
#include "mid_alloc.h"
#include "parser/ast.h"
#include "parser/expr.h"
#include "parser/find_twin.h"
#include "parser/type.h"
#include "sema/ident.h"
#include "sema/scope.h"
#include <string.h>

static midlex_TokenIter
parse_tmplt_impl(struct midast_Tmplt *self, struct midsema_Scope *parent_scope,
                 midlex_TokenIter start, struct midast_Allocators *allocs,
                 bool is_param, struct mid_DiagVec *diags);

static void set_ident_idx(struct midast_TmpltParam *param, mid_isize ident_idx)
{
    switch (param->kind) {
    case MIDAST_TMPLTPARAM_NONTYPE:
        param->non_type.ident_idx = ident_idx;
        break;

    case MIDAST_TMPLTPARAM_TYPE:
        param->type.ident_idx = ident_idx;
        break;

    case MIDAST_TMPLTPARAM_TMPLT:
        param->tmplt.ident_idx = ident_idx;
        break;
    }
}

static struct midsema_Ident *add_ident(const char *name,
                                       struct midast_Node *node,
                                       struct midsema_Scope *scope,
                                       enum midsema_IdentType type)
{
    auto old = midsema_add_ident(
        scope, &(struct midsema_Ident){
                   .name = name, .decl = node, .def = NULL, .type = type});

    if (node->kind == MIDAST_NODE_TMPLT_PARAM) {
        if (old)
            set_ident_idx(&node->tmplt_param, midsema_ident_idx(old));
        else
            set_ident_idx(&node->tmplt_param, scope->idents.len - 1);
    }

    return old;
}

static void parse_tmplt_nontype_param(struct midast_TmpltNonTypeParam *self,
                                      struct midsema_Scope *scope,
                                      midlex_TokenIter start,
                                      midlex_TokenIter *out_end,
                                      struct midast_Allocators *allocs,
                                      struct mid_DiagVec *diags)
{
    *self = (struct midast_TmpltNonTypeParam){};

    midlex_TokenIter name_idx;
    midlex_TokenIter type_end;
    self->type = midpar_parse_type(start, &type_end, scope, &name_idx, false,
                                   allocs, diags);

    if (name_idx) {
        self->name = name_idx->ident;
        if (add_ident(self->name, MIDAST_GET_NODE(self), scope,
                      MIDSEMA_IDENTTYPE_VAR)) {
            midgen_dynpush(diags,
                           middiag_ident_redefined_err(self->name, name_idx));
            MIDAST_GET_ERR(self) = true;
        }
    }

    // default argument
    if (type_end->type == MIDLEX_TOKENTYPE_ASSIGN) {
        midlex_TokenIter expr_start = type_end + 1;
        self->def_arg = midpar_parse_assign_expr(
            MIDAST_GET_NODE(self), expr_start, out_end, scope, allocs, diags);
    } else if (out_end) {
        *out_end = type_end;
    }
}

static void parse_tmplt_type_param(struct midast_TmpltTypeParam *self,
                                   struct midsema_Scope *scope,
                                   midlex_TokenIter start,
                                   midlex_TokenIter *out_end,
                                   struct midast_Allocators *allocs,
                                   struct mid_DiagVec *diags)
{
    *self = (struct midast_TmpltTypeParam){};

    midlex_TokenIter name_idx = start + 1;
    midlex_TokenIter assign_idx = name_idx;
    if (name_idx->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
        ++assign_idx;
        self->name = name_idx->ident;
        if (add_ident(self->name, MIDAST_GET_NODE(self), scope,
                      MIDSEMA_IDENTTYPE_TYPEDEF)) {
            midgen_dynpush(diags,
                           middiag_ident_redefined_err(self->name, name_idx));
            MIDAST_GET_ERR(self) = true;
        }
    }

    // default argument
    if (assign_idx->type == MIDLEX_TOKENTYPE_ASSIGN) {
        midlex_TokenIter type_start = assign_idx + 1;
        midlex_TokenIter def_name_idx;
        self->def_arg = mid_malloc(sizeof(*self->def_arg));
        *self->def_arg = midpar_parse_type(type_start, out_end, scope,
                                           &def_name_idx, true, allocs, diags);
    } else if (out_end) {
        *out_end = assign_idx;
    }
}

static void parse_tmplt_tmplt_param(struct midast_TmpltTmpltParam *self,
                                    struct midsema_Scope *scope,
                                    midlex_TokenIter start,
                                    midlex_TokenIter *out_end,
                                    struct midast_Allocators *allocs,
                                    struct mid_DiagVec *diags)
{
    *self = (struct midast_TmpltTmpltParam){};

    midgen_bumpmalloc(&allocs->ast, (void **)&self->tmplt);
    MIDAST_GET_PARENT(self->tmplt) = MIDAST_GET_NODE(self);
    MIDAST_GET_START(self->tmplt) = start;
    MIDAST_GET_KIND(self->tmplt) = MIDAST_NODE_TMPLT;

    midlex_TokenIter name_idx =
        parse_tmplt_impl(self->tmplt, scope, start, allocs, true, diags);

    midlex_TokenIter assign_idx = name_idx;
    if (name_idx->type == MIDLEX_TOKENTYPE_IDENTIFIER) {
        ++assign_idx;
        self->name = name_idx->ident;
        if (add_ident(self->name, MIDAST_GET_NODE(self), scope,
                      MIDSEMA_IDENTTYPE_TMPLT_CLASS)) {
            midgen_dynpush(diags,
                           middiag_ident_redefined_err(self->name, name_idx));
            MIDAST_GET_ERR(self) = true;
        }
    }

    // no default argument
    if (assign_idx->type != MIDLEX_TOKENTYPE_ASSIGN) {
        if (out_end)
            *out_end = assign_idx;
        return;
    }

    MID_CRASH(
        "default argument for template template parameter not yet supported");
}

void parse_tmplt_param(struct midast_TmpltParam *self,
                       struct midsema_Scope *scope, midlex_TokenIter start,
                       midlex_TokenIter *out_end,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
    MIDAST_GET_START(self) = start;
    MIDAST_GET_KIND(self) = MIDAST_NODE_TMPLT_PARAM;

    if (start->type == MIDLEX_TOKENTYPE_TEMPLATE) {
        self->kind = MIDAST_TMPLTPARAM_TMPLT;
        parse_tmplt_tmplt_param(&self->tmplt, scope, start, out_end, allocs,
                                diags);
    } else if (start->type == MIDLEX_TOKENTYPE_CLASS ||
               start->type == MIDLEX_TOKENTYPE_TYPENAME) {
        self->kind = MIDAST_TMPLTPARAM_TYPE;
        parse_tmplt_type_param(&self->type, scope, start, out_end, allocs,
                               diags);
    } else {
        self->kind = MIDAST_TMPLTPARAM_NONTYPE;
        parse_tmplt_nontype_param(&self->non_type, scope, start, out_end,
                                  allocs, diags);
    }
}

static struct midast_TmpltParamPVec
parse_tmplt_param_list(struct midast_Node *parent, struct midsema_Scope *scope,
                       midlex_TokenIter l_angle, midlex_TokenIter *out_r_angle,
                       struct midast_Allocators *allocs,
                       struct mid_DiagVec *diags)
{
    struct midast_TmpltParamPVec params = {};

    midlex_TokenIter r_angle = midpar_find_twin_angle(l_angle, nullptr);
    if (out_r_angle)
        *out_r_angle = !r_angle ? l_angle : r_angle;

    if (!r_angle) {
        midgen_dynpush(diags, middiag_expected_token_err(">", l_angle));
        return params;
    }

    for (midlex_TokenIter i = l_angle + 1; i < r_angle; ++i) {
        struct midast_TmpltParam *param;
        midgen_bumpmalloc(&allocs->ast, (void **)&param);

        MIDAST_GET_PARENT(param) = parent;
        parse_tmplt_param(param, scope, i, &i, allocs, diags);

        midgen_dynpush(&params, param);
    }

    return params;
}

static struct midsema_Scope *create_scope(struct midsema_Scope *parent,
                                          struct midast_Tmplt *self,
                                          struct midast_Allocators *allocs)
{
    struct midsema_Scope *ret;
    midgen_bumpmalloc(&allocs->scope, &ret);
    *ret = (struct midsema_Scope){.parent = parent,
                                  .node = MIDAST_GET_NODE(self),
                                  .type = MIDSEMA_SCOPETYPE_TEMPLATE};
    midgen_dynpush(&parent->childs, ret);

    return ret;
}

// is_param     - is the template a template template parameter? if so the
//                function stops after the type parameter key
static midlex_TokenIter
parse_tmplt_impl(struct midast_Tmplt *self, struct midsema_Scope *parent_scope,
                 midlex_TokenIter start, struct midast_Allocators *allocs,
                 bool is_param, struct mid_DiagVec *diags)
{
    assert(start->type == MIDLEX_TOKENTYPE_TEMPLATE);

    *self = (struct midast_Tmplt){};

    midlex_TokenIter l_angle = start + 1;
    if (l_angle->type != MIDLEX_TTALIAS_L_ANGLE) {
        midgen_dynpush(diags, middiag_expected_token_err("<", start));
        MIDAST_GET_ERR(self) = true;
        return start;
    }

    self->scope = create_scope(parent_scope, self, allocs);

    midlex_TokenIter r_angle;
    self->params = parse_tmplt_param_list(MIDAST_GET_NODE(self), self->scope,
                                          l_angle, &r_angle, allocs, diags);

    if (is_param) {
        if ((r_angle + 1)->type != MIDLEX_TOKENTYPE_CLASS) {
            midgen_dynpush(diags,
                           middiag_expected_token_err("class", r_angle + 1));
            return r_angle + 1;
        } else {
            return r_angle + 2;
        }
    } else {
        return r_angle + 1;
    }
}

static void check_child_valid(struct midast_Tmplt *tmplt,
                              struct mid_DiagVec *diags)
{
    if (tmplt->child->kind != MIDAST_NODE_FUNC_DECL &&
        tmplt->child->kind != MIDAST_NODE_CLASS) {
        midgen_dynpush(diags, middiag_create_simple(
                                  MIDDIAG_TYPE_ERROR, tmplt->child->start,
                                  "statement can not be a template"));
        MIDAST_GET_ERR(tmplt) = true;
    }
}

midlex_TokenIter midpar_parse_tmplt(struct midast_Tmplt *self,
                                    struct midsema_Scope *parent_scope,
                                    midlex_TokenIter start,
                                    struct midast_Allocators *allocs,
                                    struct mid_DiagVec *diags)
{
    midlex_TokenIter child_start =
        parse_tmplt_impl(self, parent_scope, start, allocs, false, diags);

    midlex_TokenIter child_end;
    struct midast_NodePVec nodes = {};

    midpar_parse_node(&nodes, child_start, &child_end, MIDAST_GET_NODE(self),
                      self->scope, (struct midpar_ParseNodeFlags){}, allocs,
                      diags);

    self->child = nodes.arr[0];
    for (mid_isize i = 1; i < nodes.len; ++i)
        midast_node_deinit(nodes.arr[i]);
    free(nodes.arr);

    check_child_valid(self, diags);

    return child_end;
}

static bool is_tmplt_tmplt_arg(const struct midlex_Token *tok,
                               struct midsema_Scope *scope,
                               struct midsema_Ident **out_ident)
{
    if (tok->type != MIDLEX_TOKENTYPE_IDENTIFIER)
        return false;

    auto ident = midsema_find_ident(scope, tok->ident);
    if (out_ident)
        *out_ident = ident;
    if (!ident)
        return false;

    return midsema_ident_is_tmplt(ident->type);
}

static struct midast_TmpltArg parse_tmplt_arg(midlex_TokenIter start,
                                              midlex_TokenIter *out_end,
                                              struct midsema_Scope *scope,
                                              struct midast_Allocators *allocs,
                                              struct mid_DiagVec *diags)
{
    struct midast_TmpltArg arg = {};

    struct midsema_Ident *ident;
    if (is_tmplt_tmplt_arg(start, scope, &ident)) {
        arg.kind = MIDAST_TMPLTARG_TMPLT;
        arg.tmplt = midsema_create_identptr(ident);
    } else if (midpar_valid_type_start(start, scope)) {
        arg.kind = MIDAST_TMPLTARG_TYPE;
        arg.type =
            midpar_parse_type(start, out_end, scope, NULL, true, allocs, diags);
    } else {
        arg.kind = MIDAST_TMPLTARG_NONTYPE;
        // FIXME: implement this
        /*
        arg.non_type =
            midpar_parse_assign_expr(start, out_end, scope, allocs, diags);
            */
    }

    return arg;
}

struct midast_TmpltArgVec
midpar_parse_tmplt_args(midlex_TokenIter l_angle, midlex_TokenIter *out_r_angle,
                        struct midsema_Scope *scope,
                        struct midast_Allocators *allocs,
                        struct mid_DiagVec *diags)
{
    struct midast_TmpltArgVec args = {};

    if (l_angle->type != MIDLEX_TTALIAS_L_ANGLE) {
        midgen_dynpush(diags, middiag_expected_token_err("'<'", l_angle));
        if (out_r_angle)
            *out_r_angle = l_angle;
        return args;
    }

    midlex_TokenIter r_angle = midpar_find_twin_angle(l_angle, nullptr);
    if (!r_angle) {
        midgen_dynpush(diags, middiag_expected_token_err("'<'", l_angle));
        if (out_r_angle)
            *out_r_angle = l_angle;
        return args;
    }

    if (out_r_angle)
        *out_r_angle = r_angle;

    for (midlex_TokenIter i = l_angle + 1; i < r_angle; ++i) {
        auto arg = parse_tmplt_arg(i, &i, scope, allocs, diags);
        if (i < r_angle && i->type != MIDLEX_TOKENTYPE_COMMA)
            midgen_dynpush(diags, middiag_expected_token_err("','", i));

        midgen_dynpush(&args, arg);
    }

    return args;
}
