#include "sema/dump_json.h"
#include "ints.h"
#include "lexer/token_type.h"
#include "macros.h"
#include "parser/ast.h"
#include "parser/astvec.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/func_decl.h"
#include "parser/namespace.h"
#include "parser/return.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "sema/expr.h"
#include "sema/ident.h"
#include "sema/init_kind.h"
#include "sema/type.h"
#include "sema/type_conv.h"
#include <stdarg.h>
#include <stdio.h>

static void dump_indent(int indent, FILE *out)
{
    for (int i = 0; i < indent; ++i)
        fputs("  ", out);
}

static void dump_type(const struct midpar_Type *type, FILE *out)
{
    if (type->spec == MIDPAR_TYPESPEC_INVALID) {
        fputs("(INVALID)", out);
        return;
    }

    char *str = midsema_type_to_str(type, nullptr);

    fputs(str, out);

    free(str);
}

static const char *bool_to_str(bool x)
{
    return x ? "true" : "false";
}

[[gnu::format(printf, 4, 5)]]
static void dump_str_obj(FILE *out, int indent, bool last,
                         const char *restrict fmt, ...)
{
    dump_indent(indent, out);
    fprintf(out, "\"");

    va_list args;
    va_start(args);

    vfprintf(out, fmt, args);

    if (last)
        fprintf(out, "\"\n");
    else
        fprintf(out, "\",\n");

    va_end(args);
}

[[gnu::format(printf, 5, 6)]]
static void dump_str_field(FILE *out, int indent, bool last, const char *field,
                           const char *restrict fmt, ...)
{
    dump_indent(indent, out);
    fprintf(out, "\"%s\": \"", field);

    va_list args;
    va_start(args);

    vfprintf(out, fmt, args);

    if (last)
        fprintf(out, "\"\n");
    else
        fprintf(out, "\",\n");

    va_end(args);
}

static void dump_bool_field(FILE *out, int indent, bool last, const char *field,
                            bool val)
{
    dump_indent(indent, out);
    fprintf(out, "\"%s\": %s", field, bool_to_str(val));
    if (last)
        fprintf(out, "\n");
    else
        fprintf(out, ",\n");
}

static void dump_type_field(FILE *out, int indent, bool last, const char *field,
                            const struct midpar_Type *type)
{
    dump_indent(indent, out);
    fprintf(out, "\"%s\": \"", field);
    dump_type(type, out);
    if (last)
        fprintf(out, "\"\n");
    else
        fprintf(out, "\",\n");
}

static void dump_array_field_start(FILE *out, int indent, const char *field)
{
    dump_indent(indent, out);
    fprintf(out, "\"%s\": [\n", field);
}

static void dump_array_end(FILE *out, int indent, bool last)
{
    dump_indent(indent, out);
    if (last)
        fprintf(out, "]\n");
    else
        fprintf(out, "],\n");
}

static void dump_signed_int_field(FILE *out, int indent, bool last,
                                  const char *field, long long val)
{
    dump_indent(indent, out);
    fprintf(out, "\"%s\": %lld", field, val);

    if (last)
        fprintf(out, "\n");
    else
        fprintf(out, ",\n");
}

static void dump_obj_field_start(FILE *out, int indent, const char *field)
{
    dump_indent(indent, out);
    fprintf(out, "\"%s\": {\n", field);
}

static void dump_obj_start(FILE *out, int indent)
{
    dump_indent(indent, out);
    fprintf(out, "{\n");
}

static void dump_obj_end(FILE *out, int indent, bool last)
{
    dump_indent(indent, out);
    if (last)
        fprintf(out, "}\n");
    else
        fprintf(out, "},\n");
}

static void dump_pos_field(FILE *out, int indent, bool last, const char *field,
                           const struct mid_Position *pos)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;
    dump_str_field(out, n_indent, false, "file", "%s", pos->file);
    dump_signed_int_field(out, n_indent, false, "line", pos->line);
    dump_signed_int_field(out, n_indent, true, "column", pos->column);

    dump_obj_end(out, indent, last);
}

static void dump_tok_field(FILE *out, int indent, bool last, const char *field,
                           const struct midlex_Token *tok)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;

    dump_str_field(out, n_indent, false, "type", "%s",
                   midlex_tok_type_to_str(tok->type));
    if (tok->type == MIDLEX_TOKENTYPE_IDENTIFIER)
        dump_str_field(out, n_indent, false, "ident", "%s", tok->ident);
    dump_pos_field(out, n_indent, true, "pos", &tok->pos);

    dump_obj_end(out, indent, last);
}

static void dump_node_ref(FILE *out, int indent,
                          const struct midpar_ASTNode *node)
{
    dump_str_field(out, indent, false, "type", "%s",
                   midpar_ast_node_type_to_str(node->type));
    if (node->start)
        dump_pos_field(out, indent, true, "pos", &node->start->pos);
}

static void dump_node_ref_obj(FILE *out, int indent, bool last,
                              const struct midpar_ASTNode *node)
{
    dump_obj_start(out, indent);

    dump_node_ref(out, indent + 1, node);

    dump_obj_end(out, indent, last);
}

static void dump_node_ref_field(FILE *out, int indent, bool last,
                                const char *field,
                                const struct midpar_ASTNode *node)
{
    dump_obj_field_start(out, indent, field);

    dump_node_ref(out, indent + 1, node);

    dump_obj_end(out, indent, last);
}

static void dump_node(const struct midpar_ASTNode *node, int indent, FILE *out);

static void dump_node_obj(const struct midpar_ASTNode *node, int indent,
                          FILE *out, bool last)
{
    dump_obj_start(out, indent);

    dump_node(node, indent + 1, out);

    dump_obj_end(out, indent, last);
}

static void dump_node_field(FILE *out, int indent, bool last, const char *field,
                            const struct midpar_ASTNode *node)
{
    dump_obj_field_start(out, indent, field);

    dump_node(node, indent + 1, out);

    dump_obj_end(out, indent, last);
}

static void dump_expr_unary_field(FILE *out, int indent, bool last,
                                  const char *field,
                                  const struct midpar_Expr *child)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;
    dump_node_field(out, n_indent, false, "child", MIDPAR_GET_NODE(child));

    dump_obj_end(out, indent, last);
}

static void dump_expr_binary_field(FILE *out, int indent, bool last,
                                   const char *field,
                                   const struct midpar_ExprBinary *bin)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;
    dump_node_field(out, n_indent, false, "lhs", MIDPAR_GET_NODE(bin->lhs));
    dump_node_field(out, n_indent, true, "rhs", MIDPAR_GET_NODE(bin->rhs));

    dump_obj_end(out, indent, last);
}

static void dump_expr_ternary_field(FILE *out, int indent, bool last,
                                    const char *field,
                                    const struct midpar_ExprTernary *tri)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;
    dump_node_field(out, n_indent, false, "e1", MIDPAR_GET_NODE(tri->args[0]));
    dump_node_field(out, n_indent, false, "e2", MIDPAR_GET_NODE(tri->args[1]));
    dump_node_field(out, n_indent, true, "e3", MIDPAR_GET_NODE(tri->args[2]));

    dump_obj_end(out, indent, last);
}

static void dump_expr_call_field(FILE *out, int indent, bool last,
                                 const char *field,
                                 const struct midpar_ExprCall *call)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;

    dump_node_field(out, n_indent, false, "callee",
                    MIDPAR_GET_NODE(call->callee));

    dump_array_field_start(out, n_indent, "args");

    for (mid_isize i = 0; i < call->args.len; ++i) {
        bool last = i == call->args.len - 1;
        dump_node_obj(MIDPAR_GET_NODE(call->args.arr[i]), n_indent + 1, out,
                      last);
    }

    dump_array_end(out, n_indent, true);

    dump_obj_end(out, indent, last);
}

static void dump_expr_args_field(FILE *out, int indent, bool last,
                                 const char *field,
                                 const struct midpar_ExprPVec *args)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;

    dump_array_field_start(out, n_indent, "args");

    for (mid_isize i = 0; i < args->len; ++i) {
        bool last = i == args->len - 1;
        dump_node_obj(MIDPAR_GET_NODE(args->arr[i]), n_indent + 1, out, last);
    }

    dump_array_end(out, n_indent, true);

    dump_obj_end(out, indent, last);
}

static void dump_expr_lambda_field(FILE *out, int indent, bool last,
                                   const char *field,
                                   const struct midpar_ExprLambda *lambda)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;

    dump_bool_field(out, n_indent, false, "explicit_ret_type",
                    lambda->explicit_ret_type);
    dump_type_field(out, n_indent, false, "ret", &lambda->ret);
    dump_bool_field(out, n_indent, false, "variadic", lambda->variadic);

    dump_str_field(out, n_indent, false, "cap_default", "%s",
                   midpar_lambda_capture_default_to_str(lambda->cap_default));
    dump_bool_field(out, n_indent, false, "implicitly_cap_this",
                    lambda->implicitly_cap_this);
    dump_type_field(out, n_indent, false, "this_type", &lambda->this_type);
    dump_array_field_start(out, n_indent, "captures");
    for (mid_isize i = 0; i < lambda->captures.len; ++i) {
        bool last = i == lambda->captures.len - 1;
        dump_node_obj(MIDPAR_GET_NODE(lambda->captures.arr[i]), n_indent + 1,
                      out, last);
    }
    dump_array_end(out, n_indent, false);

    dump_array_field_start(out, n_indent, "implicit_caps");
    for (mid_isize i = 0; i < lambda->implicit_caps.len; ++i) {
        bool last = i == lambda->implicit_caps.len - 1;
        dump_str_obj(
            out, n_indent + 1, last, "%s",
            midsema_deref_identptr(&lambda->implicit_caps.arr[i])->name);
    }
    dump_array_end(out, n_indent, false);

    dump_array_field_start(out, n_indent, "params");
    for (mid_isize i = 0; i < lambda->params.len; ++i) {
        bool last = i == lambda->params.len - 1;
        dump_node_obj(MIDPAR_GET_NODE(lambda->params.arr[i]), n_indent + 1, out,
                      last);
    }
    dump_array_end(out, n_indent, false);

    dump_array_field_start(out, n_indent, "body");
    for (mid_isize i = 0; i < lambda->body.len; ++i) {
        bool last = i == lambda->body.len - 1;
        dump_node_obj(lambda->body.arr[i], n_indent + 1, out, last);
    }
    dump_array_end(out, n_indent, false);

    dump_node_field(out, n_indent, true, "closure",
                    MIDPAR_GET_NODE(lambda->closure));

    dump_obj_end(out, indent, last);
}

static void dump_expr(const struct midpar_Expr *expr, int indent, FILE *out)
{
    dump_str_field(out, indent, false, "type", "%s",
                   midpar_exprtype_name(expr->type));
    dump_type_field(out, indent, false, "ret", &expr->ret);
    dump_str_field(out, indent, false, "valtype", "%s",
                   midpar_expr_value_type_to_str(expr->valtype));

    if (midsema_is_cast(expr->type)) {
        dump_str_field(out, indent, false, "conv_rank", "%s",
                       midsema_type_conv_rank_to_str(expr->conv_rank));
    }

    if (expr->type == MIDPAR_EXPRTYPE_FUNCTIONAL_CAST) {
        dump_bool_field(out, indent, false, "uses_list_init",
                        expr->uses_list_init);
    }

    if (expr->node)
        dump_node_ref_field(out, indent, false, "node", expr->node);

    if (midsema_expr_uses_extra_node(expr->type) && expr->info.extra_node) {
        dump_node_ref_field(out, indent, false, "extra_node",
                            expr->info.extra_node);
    }

    dump_bool_field(out, indent, false, "overloaded", expr->overloaded);
    dump_bool_field(out, indent, false, "typechecked", expr->typechecked);
    dump_bool_field(out, indent, false, "constant", expr->constant);

    if (midsema_is_unaryop(expr->type)) {
        dump_expr_unary_field(out, indent, true, "info", expr->info.child);
    } else if (midsema_is_binop(expr->type)) {
        dump_expr_binary_field(out, indent, true, "info", &expr->info.bin);
    } else if (midsema_is_ternaryop(expr->type)) {
        dump_expr_ternary_field(out, indent, true, "info", &expr->info.tri);
    } else if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL) {
        dump_expr_call_field(out, indent, true, "info", &expr->info.call);
    } else if (midsema_expr_uses_args(expr->type)) {
        dump_expr_args_field(out, indent, true, "info", &expr->info.args);
    } else if (expr->type == MIDPAR_EXPRTYPE_LAMBDA) {
        dump_expr_lambda_field(out, indent, true, "info", &expr->info.lambda);
    } else if (expr->type == MIDPAR_EXPRTYPE_IDENTIFIER) {
        dump_obj_field_start(out, indent, "info");
        dump_str_field(out, indent + 1, true, "ident", "%s", expr->info.ident);
        dump_obj_end(out, indent, true);
    } else {
        dump_obj_field_start(out, indent, "info");
        dump_obj_end(out, indent, true);
    }
}

static void dump_expr_stmt(const struct midpar_ExprStmt *stmt, int indent,
                           FILE *out)
{
    if (stmt->expr_tree) {
        dump_node_field(out, indent, true, "expr_tree",
                        MIDPAR_GET_NODE(stmt->expr_tree));
    }
}

static void dump_var_decl(const struct midpar_VarDecl *decl, int indent,
                          FILE *out)
{
    dump_array_field_start(out, indent, "insts");

    for (mid_isize i = 0; i < decl->insts.len; ++i) {
        bool last = i == decl->insts.len - 1;
        dump_node_obj(MIDPAR_GET_NODE(decl->insts.arr[i]), indent + 1, out,
                      last);
    }

    dump_array_end(out, indent, true);
}

static void dump_var_decl_inst(const struct midpar_VarDeclInst *var, int indent,
                               FILE *out)
{
    dump_type_field(out, indent, false, "type", &var->type);
    if (var->name)
        dump_str_field(out, indent, false, "name", "%s", var->name);

    if (var->ctor) {
        dump_node_ref_field(out, indent, false, "ctor",
                            MIDPAR_GET_NODE(var->ctor));
    }

    dump_str_field(out, indent, false, "init_kind", "%s",
                   midsema_init_kind_to_str(var->init_kind));

    dump_bool_field(out, indent, false, "uses_init_list", var->uses_init_list);
    dump_bool_field(out, indent, false, "typechecked", var->typechecked);

    int n_indent = indent + 1;
    if (var->uses_init_list) {
        dump_obj_field_start(out, indent, "init_list");
        dump_bool_field(out, n_indent, false, "braced", var->init_list.braced);

        dump_array_field_start(out, indent, "args");

        for (mid_isize i = 0; i < var->init_list.args.len; ++i) {
            bool last = i == var->init_list.args.len - 1;
            dump_node_obj(MIDPAR_GET_NODE(var->init_list.args.arr[i]),
                          n_indent + 1, out, last);
        }

        dump_array_end(out, indent, true);

        dump_obj_end(out, indent, true);
    } else {
        dump_obj_field_start(out, indent, "init");

        if (var->init.start) {
            dump_tok_field(out, n_indent, !var->init.expr, "start",
                           var->init.start);
        }

        if (var->init.expr) {
            dump_node_field(out, n_indent, true, "expr",
                            MIDPAR_GET_NODE(var->init.expr));
        }

        dump_obj_end(out, indent, true);
    }
}

static void dump_ctor_memb_init(const struct midpar_CtorMemberInit *self,
                                int indent, FILE *out)
{
    if (self->name)
        dump_str_field(out, indent, false, "name", "%s", self->name);

    if (self->field) {
        dump_node_ref_field(out, indent, false, "field",
                            MIDPAR_GET_NODE(self->field));
    }

    dump_bool_field(out, indent, false, "uses_curlies", self->uses_curlies);
    dump_str_field(out, indent, false, "init_kind", "%s",
                   midsema_init_kind_to_str(self->init_kind));
    if (self->ctor) {
        dump_node_ref_field(out, indent, false, "ctor",
                            MIDPAR_GET_NODE(self->ctor));
    }

    dump_array_field_start(out, indent, "args");
    int n_indent = indent + 1;
    for (mid_isize i = 0; i < self->args.len; ++i) {
        bool last = i == self->args.len - 1;
        dump_node_obj(MIDPAR_GET_NODE(self->args.arr[i]), n_indent, out, last);
    }
    dump_array_end(out, indent, true);
}

static void dump_func_quals_field(FILE *out, int indent, bool last,
                                  const char *field,
                                  const struct midpar_FuncQuals *quals)
{
    dump_obj_field_start(out, indent, field);

    int n_indent = indent + 1;
    dump_bool_field(out, n_indent, false, "is_const", quals->is_const);
    dump_bool_field(out, n_indent, false, "is_volatile", quals->is_volatile);
    dump_bool_field(out, n_indent, false, "lv_ref", quals->lv_ref);
    dump_bool_field(out, n_indent, false, "rv_ref", quals->rv_ref);
    dump_bool_field(out, n_indent, false, "is_final", quals->is_final);
    dump_bool_field(out, n_indent, false, "is_virtual", quals->is_virtual);
    dump_bool_field(out, n_indent, false, "is_override", quals->is_override);
    dump_bool_field(out, n_indent, false, "is_explicit", quals->is_explicit);
    dump_bool_field(out, n_indent, false, "is_constexpr", quals->is_constexpr);
    dump_bool_field(out, n_indent, false, "is_delete", quals->is_delete);
    dump_bool_field(out, n_indent, true, "is_default", quals->is_default);

    dump_obj_end(out, indent, last);
}

static void dump_func_decl(const struct midpar_FuncDecl *func, int indent,
                           FILE *out)
{
    if (func->name)
        dump_str_field(out, indent, false, "name", "%s", func->name);
    dump_bool_field(out, indent, false, "has_qualified_name",
                    func->has_qualified_name);

    dump_bool_field(out, indent, false, "is_op_overload", func->is_op_overload);
    if (func->is_op_overload) {
        dump_str_field(out, indent, false, "op_overload", "%s",
                       midpar_exprtype_name(func->op_overload));
    }

    dump_bool_field(out, indent, false, "is_tor", func->is_tor);
    dump_bool_field(out, indent, false, "is_dtor", func->is_dtor);

    dump_type_field(out, indent, false, "ret", &func->ret);
    dump_func_quals_field(out, indent, false, "quals", &func->quals);

    dump_bool_field(out, indent, false, "variadic", func->variadic);

    dump_array_field_start(out, indent, "params");

    int n_indent = indent + 1;
    for (mid_isize i = 0; i < func->params.len; ++i) {
        bool last = i == func->params.len - 1;
        dump_node_obj(MIDPAR_GET_NODE(func->params.arr[i]), n_indent, out,
                      last);
    }

    dump_array_end(out, indent, false);

    if (func->def_start)
        dump_tok_field(out, indent, false, "def_start", func->def_start);

    dump_array_field_start(out, indent, "memb_inits");

    for (mid_isize i = 0; i < func->memb_inits.len; ++i) {
        bool last = i == func->memb_inits.len - 1;
        dump_node_obj(MIDPAR_GET_NODE(func->memb_inits.arr[i]), n_indent, out,
                      last);
    }

    dump_array_end(out, indent, false);

    dump_array_field_start(out, indent, "nodes");

    for (mid_isize i = 0; i < func->nodes.len; ++i) {
        bool last = i == func->nodes.len - 1;
        dump_node_obj(func->nodes.arr[i], n_indent, out, last);
    }

    dump_array_end(out, indent, true);
}

static void dump_class_children_refs(const struct midpar_ASTNodePVec *childs,
                                     int indent, FILE *out)
{
    for (mid_isize i = 0; i < childs->len; ++i) {
        bool last = i == childs->len - 1;
        dump_node_ref_obj(out, indent, last, childs->arr[i]);
    }
}

static void dump_class(const struct midpar_Class *class, int indent, FILE *out)
{
    if (class->name)
        dump_str_field(out, indent, false, "name", "%s", class->name);
    dump_str_field(out, indent, false, "type", "%s",
                   midpar_class_type_to_str(class->type));

    dump_bool_field(out, indent, false, "has_def", class->has_def);
    if (class->def_start)
        dump_tok_field(out, indent, false, "def_start", class->def_start);

    dump_bool_field(out, indent, false, "is_closure", class->is_closure);
    if (class->closure_this_field) {
        dump_node_ref_field(out, indent, false, "closure_this_field",
                            MIDPAR_GET_NODE(class->closure_this_field));
    }

    dump_array_field_start(out, indent, "bases");
    int n_indent = indent + 1;
    for (mid_isize i = 0; i < class->bases.len; ++i) {
        bool last = i == class->bases.len - 1;
        dump_node_ref_obj(out, n_indent, last,
                          MIDPAR_GET_NODE(class->bases.arr[i]));
    }
    dump_array_end(out, indent, false);

    dump_array_field_start(out, indent, "virt_bases");
    for (mid_isize i = 0; i < class->virt_bases.len; ++i) {
        bool last = i == class->virt_bases.len - 1;
        dump_node_ref_obj(out, n_indent, last,
                          MIDPAR_GET_NODE(class->virt_bases.arr[i]));
    }
    dump_array_end(out, indent, false);

    dump_array_field_start(out, indent, "childs");
    for (mid_isize i = 0; i < class->childs.len; ++i) {
        bool last = i == class->childs.len - 1;
        dump_node_obj(class->childs.arr[i], n_indent, out, last);
    }
    dump_array_end(out, indent, false);

    dump_array_field_start(out, indent, "pub_childs");
    dump_class_children_refs(&class->pub_childs, n_indent, out);
    dump_array_end(out, indent, false);

    dump_array_field_start(out, indent, "prot_childs");
    dump_class_children_refs(&class->prot_childs, n_indent, out);
    dump_array_end(out, indent, false);

    dump_array_field_start(out, indent, "priv_childs");
    dump_class_children_refs(&class->priv_childs, n_indent, out);
    dump_array_end(out, indent, true);
}

static void dump_nmspace(const struct midpar_Namespace *nmspace, int indent,
                         FILE *out)
{
    if (nmspace->name)
        dump_str_field(out, indent, false, "name", "%s", nmspace->name);

    dump_array_field_start(out, indent, "childs");
    for (mid_isize i = 0; i < nmspace->childs.len; ++i) {
        bool last = i == nmspace->childs.len - 1;
        dump_node_obj(nmspace->childs.arr[i], indent + 1, out, last);
    }
    dump_array_end(out, indent, true);
}

static void dump_return(const struct midpar_Return *self, int indent, FILE *out)
{
    if (self->expr) {
        dump_node_field(out, indent, true, "expr", MIDPAR_GET_NODE(self->expr));
    }
}

static void dump_lambda_capture(const struct midpar_LambdaCapture *self,
                                int indent, FILE *out)
{
    if (self->name)
        dump_str_field(out, indent, false, "ident", "%s", self->name);
    dump_bool_field(out, indent, false, "is_this", self->is_this);
    dump_bool_field(out, indent, true, "by_ref", self->by_ref);
}

static void dump_node(const struct midpar_ASTNode *node, int indent, FILE *out)
{
    dump_str_field(out, indent, false, "type", "%s",
                   midpar_ast_node_type_to_str(node->type));
    if (node->start)
        dump_tok_field(out, indent, false, "start", node->start);
    if (node->parent)
        dump_node_ref_field(out, indent, false, "parent", node->parent);
    dump_bool_field(out, indent, false, "err", node->err);
    dump_bool_field(out, indent, false, "is_implicit", node->is_implicit);

    int n_indent = indent + 1;

    switch (node->type) {
    case MIDPAR_ASTNODETYPE_ROOT:
        dump_array_field_start(out, indent, "root");

        for (mid_isize i = 0; i < node->root.len; ++i) {
            bool last = i == node->root.len - 1;
            dump_node_obj(node->root.arr[i], n_indent, out, last);
        }

        dump_array_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_EXPR:
        dump_obj_field_start(out, indent, "expr");
        dump_expr(&node->expr, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_EXPR_STMT:
        dump_obj_field_start(out, indent, "expr_stmt");
        dump_expr_stmt(&node->expr_stmt, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_LAMBDA_CAPTURE:
        dump_obj_field_start(out, indent, "lambda_capture");
        dump_lambda_capture(&node->lambda_capture, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_VAR_DECL:
        dump_obj_field_start(out, indent, "var_decl");
        dump_var_decl(&node->var_decl, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_VAR_DECL_INST:
        dump_obj_field_start(out, indent, "var_inst");
        dump_var_decl_inst(&node->var_inst, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_FUNC_DECL:
        dump_obj_field_start(out, indent, "func_decl");
        dump_func_decl(&node->func_decl, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_CTOR_MEMB_INIT:
        dump_obj_field_start(out, indent, "memb_init");
        dump_ctor_memb_init(&node->memb_init, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_CLASS:
        dump_obj_field_start(out, indent, "class");
        dump_class(&node->class_, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_ENUM:
        MID_CRASH("can't dump enums yet");

    case MIDPAR_ASTNODETYPE_NAMESPACE:
        dump_obj_field_start(out, indent, "nmspace");
        dump_nmspace(&node->nmspace, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_RETURN:
        dump_obj_field_start(out, indent, "ret");
        dump_return(&node->ret, n_indent, out);
        dump_obj_end(out, indent, true);
        break;

    case MIDPAR_ASTNODETYPE_TMPLT:
        MID_CRASH("can't dump templates yet");

    case MIDPAR_ASTNODETYPE_TMPLT_PARAM:
        MID_CRASH("can't dump template params yet");
    }
}

void midsema_dump_json(const struct midpar_AST *ast, FILE *out)
{
    dump_node_obj(ast->root, 0, out, true);
}
