#include "parser/ast_log.h"
#include "attribute.h"
#include "ints.h"
#include "literal.h"
#include "macros.h"
#include "parser/ast.h"
#include "parser/class.h"
#include "parser/expr.h"
#include "parser/expr_type.h"
#include "parser/func_decl.h"
#include "parser/namespace.h"
#include "parser/template.h"
#include "parser/type.h"
#include "parser/var_decl.h"
#include "position.h"
#include "sema/expr.h"
#include "sema/ident.h"
#include "sema/init_kind.h"
#include "sema/type.h"
#include "sema/type_conv.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

constexpr int indent_width = 4;

MID_ATTRIBUTE((format(printf, 3, 4)))
static void log_w_indent(FILE *out, int indent, const char *fmt, ...)
{
    for (int i = 0; i < indent; ++i) {
        for (int j = 0; j < indent_width; ++j)
            fputc(' ', out);
    }

    va_list args;
    va_start(args);

    vfprintf(out, fmt, args);

    va_end(args);
}

static void log_expr(const struct midpar_Expr *expr, FILE *out);

static void log_lit_expr(const struct midpar_Expr *expr, FILE *out)
{
    switch (expr->type) {
    case MIDPAR_EXPRTYPE_CHAR_LIT:
    case MIDPAR_EXPRTYPE_STRING_LIT:
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        break;

    case MIDPAR_EXPRTYPE_WCHAR_LIT:
    case MIDPAR_EXPRTYPE_WSTRING_LIT:
        fputc('L', out);
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        break;

    case MIDPAR_EXPRTYPE_CHAR16_LIT:
    case MIDPAR_EXPRTYPE_STRING16_LIT:
        fputc('u', out);
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        break;

    case MIDPAR_EXPRTYPE_CHAR32_LIT:
    case MIDPAR_EXPRTYPE_STRING32_LIT:
        fputc('U', out);
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        break;

    case MIDPAR_EXPRTYPE_UINT_LIT:
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        fprintf(out, "u");
        break;

    case MIDPAR_EXPRTYPE_LONG_LIT:
    case MIDPAR_EXPRTYPE_LONGDOUBLE_LIT:
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        fprintf(out, "l");
        break;

    case MIDPAR_EXPRTYPE_ULONG_LIT:
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        fprintf(out, "ul");
        break;

    case MIDPAR_EXPRTYPE_LONGLONG_LIT:
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        fprintf(out, "ll");
        break;

    case MIDPAR_EXPRTYPE_ULONGLONG_LIT:
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        fprintf(out, "ull");
        break;

    case MIDPAR_EXPRTYPE_FLOAT_LIT:
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        fprintf(out, "f");
        break;

    default:
        midlit_fprint_expr_type(out, midlit_v(&expr->info.val), expr->type);
        break;
    }
}

static void log_ident_expr(const struct midpar_Expr *expr, FILE *out)
{
    assert(expr->type == MIDPAR_EXPRTYPE_IDENTIFIER);

    fprintf(out, "%s", expr->info.ident);
}

static void log_this_expr(const struct midpar_Expr *expr, FILE *out)
{
    assert(expr->type == MIDPAR_EXPRTYPE_THIS);

    fprintf(out, "this");
}

static void log_bin_scope_res(const struct midpar_Expr *expr, FILE *out)
{
    const struct midpar_Expr *lhs = expr->info.bin.lhs;
    const struct midpar_Expr *rhs = expr->info.bin.rhs;

    if (lhs->type == MIDPAR_EXPRTYPE_IDENTIFIER)
        fprintf(out, "%s", lhs->info.ident);
    else
        log_bin_scope_res(lhs, out);

    const struct mid_Position *pos =
        &expr->scope_res_ident.parent->node->start->pos;
    fprintf(out, "#%d:%d", pos->line, pos->column);

    fprintf(out, "::%s", rhs->info.ident);
}

static void log_unary_scope_res(const struct midpar_Expr *expr, FILE *out)
{
    const struct midpar_Expr *child = expr->info.child;
    fprintf(out, "::%s", child->info.ident);
}

static void log_scope_res_expr(const struct midpar_Expr *expr, FILE *out)
{
    if (expr->type == MIDPAR_EXPRTYPE_BIN_SCOPE_RES)
        log_bin_scope_res(expr, out);
    else
        log_unary_scope_res(expr, out);
}

// doesn't include parentheses
static void log_initializer_list(const struct midpar_ExprSpan *args, FILE *out)
{
    for (mid_isize i = 0; i < args->len; ++i) {
        if (i > 0)
            fprintf(out, ", ");

        log_expr(args->arr[i], out);
    }
}

static void log_func_call_expr(const struct midpar_Expr *expr, FILE *out)
{
    const struct midpar_Expr *dest = expr->info.call.callee;
    if (midsema_is_scope_res(dest->type))
        log_scope_res_expr(dest, out);
    else if (midsema_is_memb_sel(dest->type))
        log_expr(dest, out);
    else if (dest->ret.spec == MIDPAR_TYPESPEC_FUNC)
        fprintf(out, "%s", dest->ret.func.name);
    else
        MID_CRASH("func call dest expr not supported");

    fprintf(out, "#%" PRIi32 ":%" PRIi32 "(", expr->node->start->pos.line,
            expr->node->start->pos.column);

    log_initializer_list(&MIDPAR_EXPRSPAN(expr->info.call.args), out);

    fprintf(out, ")");
}

static void log_generic_expr(const struct midpar_Expr *expr, FILE *out)
{
    fprintf(out, "_%s", midpar_exprtype_name(expr->type));
    if (expr->node)
        fprintf(out, "#%" PRIi32 ":%" PRIi32, expr->node->start->pos.line,
                expr->node->start->pos.column);
    else if (midsema_is_cast(expr->type))
        fprintf(out, "#%s", midsema_type_conv_rank_to_str(expr->conv_rank));

    fprintf(out, "(");

    if (midsema_is_unaryop(expr->type)) {
        log_expr(expr->info.child, out);
    } else if (midsema_is_binop(expr->type)) {
        log_expr(expr->info.bin.lhs, out);
        fprintf(out, ", ");
        log_expr(expr->info.bin.rhs, out);
    } else if (midsema_is_ternaryop(expr->type)) {
        for (int i = 0; i < MID_SARRLEN(expr->info.tri.args); ++i) {
            if (i > 0)
                fprintf(out, ", ");
            log_expr(expr->info.tri.args[i], out);
        }
    } else {
        log_initializer_list(&MIDPAR_EXPRSPAN(expr->info.args), out);
    }

    fprintf(out, ")");
}

static void log_const_folded_expr(const struct midpar_Expr *expr, FILE *out)
{
    midlit_fprint(out, &expr->info.val);
}

static void log_expr(const struct midpar_Expr *expr, FILE *out)
{
    if (expr->type == MIDPAR_EXPRTYPE_CONST_FOLD)
        log_const_folded_expr(expr, out);
    else if (expr->type == MIDPAR_EXPRTYPE_IDENTIFIER)
        log_ident_expr(expr, out);
    else if (expr->type == MIDPAR_EXPRTYPE_THIS)
        log_this_expr(expr, out);
    else if (midsema_is_numlit(expr->type))
        log_lit_expr(expr, out);
    else if (midsema_is_scope_res(expr->type))
        log_scope_res_expr(expr, out);
    else if (expr->type == MIDPAR_EXPRTYPE_FUNC_CALL)
        log_func_call_expr(expr, out);
    else
        log_generic_expr(expr, out);
}

static void log_func_params(const struct midpar_FuncDecl *func, FILE *out)
{
    mid_isize end = func->params.len;
    for (mid_isize i = 0; i < end; ++i) {
        auto param = func->params.arr[i]->insts.arr[0];

        char *type = midsema_type_to_str(&param->type, param->name);
        fprintf(out, "%s", type);
        free(type);
        type = NULL;

        fprintf(out, "<%s INIT>", midsema_init_kind_to_str(param->init_kind));

        if (i + 1 < end)
            fprintf(out, ", ");
    }
}

static void log_tor_entry(const struct midpar_FuncDecl *func, FILE *out)
{
    const char *type = midpar_func_parent(func)->node->class_.name;
    if (func->is_dtor)
        fprintf(out, "~%s", type);
    else
        fprintf(out, "%s", type);

    fprintf(out, "(");
    log_func_params(func, out);
    fprintf(out, ")");
}

static void log_generic_func_entry(const struct midpar_FuncDecl *func,
                                   FILE *out)
{
    char *type = midsema_type_to_str(&func->ret, func->name);
    fprintf(out, "%s", type);

    if (func->is_op_overload)
        fprintf(out, "#%s", midpar_exprtype_name(func->op_overload));

    fprintf(out, "(");
    log_func_params(func, out);
    fprintf(out, ")");

    free(type);
}

static void log_func_entry(const struct midpar_FuncDecl *func, FILE *out,
                           int indent)
{
    log_w_indent(out, indent, "");

    if (MIDPAR_GET_IS_IMPLICIT(func))
        fprintf(out, "(implicitly declared) ");

    if (func->quals.is_constexpr)
        fprintf(out, "constexpr ");

    if (func->is_tor)
        log_tor_entry(func, out);
    else
        log_generic_func_entry(func, out);
}

static void log_ctor_memb_init(const struct midpar_CtorMemberInit *init,
                               FILE *out)
{
    fprintf(out, "%s%c", init->name, init->uses_curlies ? '{' : '(');

    log_initializer_list(&MIDPAR_EXPRSPAN(init->args), out);

    fprintf(out, "%c", init->uses_curlies ? '}' : ')');
}

static void
log_ctor_memb_init_list(const struct midpar_CtorMemberInitPVec *inits,
                        FILE *out)
{
    if (inits->len == 0)
        return;

    fprintf(out, ": ");

    for (mid_isize i = 0; i < inits->len; ++i) {
        if (i > 0)
            fprintf(out, ", ");
        log_ctor_memb_init(inits->arr[i], out);
    }
}

static void log_func_node(const struct midpar_FuncDecl *func, FILE *out,
                          int indent)
{
    log_func_entry(func, out, indent);
    if (!func->has_def) {
        fprintf(out, ";\n\n");
        return;
    }

    if (func->quals.is_default)
        fprintf(out, " = default ");
    else if (func->quals.is_delete)
        fprintf(out, " = delete ");

    log_ctor_memb_init_list(&func->memb_inits, out);

    fputc('\n', out);
    log_w_indent(out, indent, "{\n");

    for (mid_isize i = 0; i < func->nodes.len; ++i) {
        const struct midpar_ASTNode *child = func->nodes.arr[i];
        midpar_log_node(child, out, indent + 1);
    }

    log_w_indent(out, indent, "}\n\n");
}

static void log_var_name(const struct midpar_VarDeclInst *inst, FILE *out)
{
    char *type = midsema_type_to_str(&inst->type, inst->name);
    fprintf(out, "%s", type);
    free(type);
}

static void log_var_inst(const struct midpar_VarDeclInst *inst, FILE *out)
{
    log_var_name(inst, out);

    fprintf(out, "<%s INIT>", midsema_init_kind_to_str(inst->init_kind));

    if (inst->ctor)
        fprintf(out, "#%" PRIi32 ":%" PRIi32,
                MIDPAR_GET_START(inst->ctor)->pos.line,
                MIDPAR_GET_START(inst->ctor)->pos.column);

    if (inst->uses_init_list) {
        if (inst->init_list.braced)
            fprintf(out, "{");
        else
            fprintf(out, "(");

        log_initializer_list(&MIDPAR_EXPRSPAN(inst->init_list.args), out);

        if (inst->init_list.braced)
            fprintf(out, "}");
        else
            fprintf(out, ")");
    } else if (inst->init.expr) {
        fprintf(out, " = ");
        log_expr(inst->init.expr, out);
    }

    if (inst->constexpr_val) {
        fprintf(out, " (constexpr value: ");
        midlit_fprint(out, inst->constexpr_val);
        fprintf(out, ")");
    }
}

static void log_var_node(const struct midpar_VarDecl *var, FILE *out,
                         int indent)
{
    log_w_indent(out, indent, "");

    for (mid_isize i = 0; i < var->insts.len; ++i) {
        log_var_inst(var->insts.arr[i], out);

        if (i + 1 < var->insts.len) {
            fprintf(out, ", ");
        } else {
            fprintf(out, ";\n\n");
        }
    }
}

static void log_class_bases(const struct midpar_Class *class_, FILE *out)
{
    if (class_->bases.len > 0) {
        fprintf(out, " : ");
        return;
    }

    mid_isize end = class_->bases.len;
    for (mid_isize i = 0; i < end; ++i) {
        fprintf(out, "%s", class_->bases.arr[i]->name);

        if (i + 1 < end)
            fprintf(out, ", ");
    }
}

static void log_class_entry(const struct midpar_Class *class_, FILE *out,
                            int indent)
{
    switch (class_->type) {
    case MIDPAR_CLASSTYPE_CLASS:
        log_w_indent(out, indent, "class ");
        break;

    case MIDPAR_CLASSTYPE_STRUCT:
        log_w_indent(out, indent, "struct ");
        break;

    case MIDPAR_CLASSTYPE_UNION:
        log_w_indent(out, indent, "union ");
        break;
    }

    fprintf(out, "%s", class_->name);
    log_class_bases(class_, out);
}

static void log_class_node(const struct midpar_Class *class_, FILE *out,
                           int indent)
{
    log_class_entry(class_, out, indent);

    if (!class_->has_def) {
        fprintf(out, ";\n\n");
        return;
    }

    fputc('\n', out);
    log_w_indent(out, indent, "{\n");

    log_w_indent(out, indent, "public:\n");
    for (mid_isize i = 0; i < class_->pub_childs.len; ++i) {
        const struct midpar_ASTNode *child = class_->pub_childs.arr[i];
        midpar_log_node(child, out, indent + 1);
    }

    log_w_indent(out, indent, "private:\n");
    for (mid_isize i = 0; i < class_->priv_childs.len; ++i) {
        const struct midpar_ASTNode *child = class_->priv_childs.arr[i];
        midpar_log_node(child, out, indent + 1);
    }

    log_w_indent(out, indent, "protected:\n");
    for (mid_isize i = 0; i < class_->prot_childs.len; ++i) {
        const struct midpar_ASTNode *child = class_->prot_childs.arr[i];
        midpar_log_node(child, out, indent + 1);
    }

    log_w_indent(out, indent, "};\n");

    if (class_->var)
        log_var_node(class_->var, out, indent);
    else
        fprintf(out, "\n");
}

static void log_namespace_node(const struct midpar_Namespace *nmspace,
                               FILE *out, int indent)
{
    log_w_indent(out, indent, "namespace %s\n", nmspace->name);
    log_w_indent(out, indent, "{\n");

    for (mid_isize i = 0; i < nmspace->childs.len; ++i) {
        const struct midpar_ASTNode *child = nmspace->childs.arr[i];
        midpar_log_node(child, out, indent);
    }

    log_w_indent(out, indent, "} // namespace %s\n\n", nmspace->name);
}

static void log_return_node(const struct midpar_Return *ret, FILE *out,
                            int indent)
{
    log_w_indent(out, indent, "return");

    if (ret->expr) {
        fprintf(out, " ");
        log_expr(ret->expr, out);
    }

    fprintf(out, ";\n\n");
}

static void log_tmplt_base(const struct midpar_Tmplt *tmplt, FILE *out);

static void log_tmplt_param(const struct midpar_TmpltParam *param, FILE *out)
{
    switch (param->kind) {
    case MIDPAR_TMPLTPARAM_TYPE:
        fprintf(out, "typename%s %s", param->type.variadic ? "..." : "",
                param->type.name);
        if (param->type.def_arg) {
            char *def_arg = midsema_type_to_str(param->type.def_arg, nullptr);
            fprintf(out, " = %s", def_arg);
            free(def_arg);
        }
        break;

    case MIDPAR_TMPLTPARAM_NONTYPE: {
        char *type = midsema_type_to_str(&param->non_type.type, nullptr);
        fprintf(out, "%s%s %s", type, param->non_type.variadic ? "..." : "",
                param->non_type.name);

        if (param->non_type.def_arg) {
            fprintf(out, " = ");
            log_expr(param->non_type.def_arg, out);
        }
        free(type);
    } break;

    case MIDPAR_TMPLTPARAM_TMPLT:
        log_tmplt_base(param->tmplt.tmplt, out);
        fprintf(out, "%s %s\n", param->tmplt.variadic ? "..." : "",
                param->tmplt.name);

        if (!midsema_is_identptr_null(&param->tmplt.def_arg)) {
            fprintf(out, " = %s",
                    midsema_deref_identptr(&param->tmplt.def_arg)->name);
        }
    }
}

static void log_tmplt_base(const struct midpar_Tmplt *tmplt, FILE *out)
{
    fprintf(out, "template <");

    for (mid_isize i = 0; i < tmplt->params.len; ++i) {
        if (i > 0)
            fprintf(out, ", ");
        log_tmplt_param(tmplt->params.arr[i], out);
    }

    fprintf(out, ">");
}

static void log_tmplt_node(const struct midpar_Tmplt *tmplt, FILE *out,
                           int indent)
{
    log_w_indent(out, indent, "");
    log_tmplt_base(tmplt, out);
    fprintf(out, "\n");

    if (tmplt->child)
        midpar_log_node(tmplt->child, out, indent);

    int next_indent = indent + 4;
    for (mid_isize i = 0; i < tmplt->insts.len; ++i) {
        log_w_indent(out, next_indent, "TEMPLATE INSTANCE:\n");
        midpar_log_node(tmplt->insts.arr[i].inst, out, next_indent);
    }
}

static void log_expr_stmt_node(const struct midpar_ExprStmt *stmt, FILE *out,
                               int indent)
{
    if (stmt->expr_tree) {
        log_w_indent(out, indent, "");
        log_expr(stmt->expr_tree, out);
        fprintf(out, "\n\n");
    } else {
        log_w_indent(out, indent, "(NULL EXPR)");
    }
}

void midpar_log_node(const struct midpar_ASTNode *node, FILE *out, int indent)
{
    if (node->type == MIDPAR_ASTNODETYPE_FUNC_DECL)
        log_func_node(&node->func_decl, out, indent);
    else if (node->type == MIDPAR_ASTNODETYPE_CLASS)
        log_class_node(&node->class_, out, indent);
    else if (node->type == MIDPAR_ASTNODETYPE_NAMESPACE)
        log_namespace_node(&node->nmspace, out, indent);
    else if (node->type == MIDPAR_ASTNODETYPE_VAR_DECL)
        log_var_node(&node->var_decl, out, indent);
    else if (node->type == MIDPAR_ASTNODETYPE_RETURN)
        log_return_node(&node->ret, out, indent);
    else if (node->type == MIDPAR_ASTNODETYPE_EXPR_STMT)
        log_expr_stmt_node(&node->expr_stmt, out, indent);
    else if (node->type == MIDPAR_ASTNODETYPE_TMPLT)
        log_tmplt_node(&node->tmplt, out, indent);
}

void midpar_log_ast(const struct midpar_ASTNode *root, FILE *out)
{
    assert(root->type == MIDPAR_ASTNODETYPE_ROOT);

    for (mid_isize i = 0; i < root->root.len; ++i) {
        const struct midpar_ASTNode *child = root->root.arr[i];
        midpar_log_node(child, out, 0);
    }
}
