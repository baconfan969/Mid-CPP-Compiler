// #include "cgllvm/codegen.h"
// #include "cgllvm/name_mangle.h"
#include "apfloat.h"
#include "apint.h"
#include "cmd.h"
#include "diag.h"
#include "ints.h"
#include "lexer/token.h"
#include "lexer/tokenize.h"
#include "literal.h"
#include "mid_alloc.h"
#include "parser/ast.h"
#include "parser/ast_log.h"
#include "position.h"
#include "sema/dump_json.h"
#include "symbol.h"
#include "types.h"
#include <assert.h>
#include <errno.h>
#include <float.h>
#include <locale.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "can't open input file '%s': %s\n", path,
                strerror(errno));
        return nullptr;
    }

    fseek(f, 0L, SEEK_END);
    mid_isize len = ftell(f);
    rewind(f);

    char *str = mid_malloc((len + 1) * sizeof(*str));
    str[len] = '\0';

    for (mid_isize i = 0; i < len; ++i)
        str[i] = fgetc(f);

    fclose(f);

    return str;
}

static bool is_warn_disabled(enum middiag_WarnFlag flag)
{
    const struct middiag_WarnFlagVec *disabled =
        &midcmd_get_args()->disabled_warns;

    for (mid_isize i = 0; i < disabled->len; ++i) {
        if (disabled->arr[i] == flag) {
            return true;
        } else if (disabled->arr[i] == MIDDIAG_WARN_PEDANTIC_GENERIC) {
            return flag == middiag_get_pedantic_flag();
        }
    }

    return false;
}

// returns true if at least one of them was an error
static bool print_diags(const struct mid_DiagVec *diags)
{
    bool err = false;
    for (mid_isize i = 0; i < diags->len; ++i) {
        const struct mid_Diag *diag = &diags->arr[i];

        if (diag->type == MIDDIAG_TYPE_ERROR) {
            err = true;
        } else if (diag->type == MIDDIAG_TYPE_WARNING &&
                   is_warn_disabled(diag->warn_flag)) {
            continue;
        }

        middiag_print(diag);
    }

    return err;
}

static void log_tokens(const struct midlex_TokenVec *toks)
{
    for (mid_isize i = 0; i < toks->len; ++i) {
        printf("i = %" MID_PRIisz ", pos = (%d, %d), type = %d", i,
               toks->arr[i].pos.line, toks->arr[i].pos.column,
               toks->arr[i].type);
        if (toks->arr[i].type == MIDLEX_TOKENTYPE_INT_LIT) {
            printf(", value int = %" PRId64,
                   midint_to_sint(&toks->arr[i].val.i));
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_LONG_LIT) {
            printf(", value long = %" PRId64,
                   midint_to_sint(&toks->arr[i].val.i));
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_LONGLONG_LIT) {
            printf(", value long long = %" PRId64,
                   midint_to_sint(&toks->arr[i].val.i));
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_UINT_LIT) {
            printf(", value u int = %" PRId64,
                   midint_to_uint(&toks->arr[i].val.i));
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_ULONG_LIT) {
            printf(", value u long = %" PRId64,
                   midint_to_uint(&toks->arr[i].val.i));
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_ULONGLONG_LIT) {
            printf(", value u long long = %" PRId64,
                   midint_to_uint(&toks->arr[i].val.i));
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_FLOAT_LIT) {
            printf(", value f = ");
            midflt_print(&toks->arr[i].val.flt, stdout);
            printf("\n");
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_DOUBLE_LIT) {
            printf(", value d = ");
            midflt_print(&toks->arr[i].val.flt, stdout);
            printf("\n");
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_LONGDOUBLE_LIT) {
            printf(", value ld = ");
            midflt_print(&toks->arr[i].val.flt, stdout);
            printf("\n");
        } else if (toks->arr[i].type == MIDLEX_TOKENTYPE_STRING_LIT) {
            printf(", value str = '%s'", toks->arr[i].val.str.c);
        }
        printf("\n");
    }
}

static void log_symbols(const struct midsymb_Table *symtbl)
{
    for (mid_isize i = 0; i < symtbl->len; ++i)
        printf("symtbl[%" MID_PRIisz "] = '%s'\n", i, symtbl->arr[i]);
}

static void log_ast(const char *path, const struct midpar_AST *ast)
{
    FILE *f = fopen(path, "w");
    if (!f) {
        perror("can't open ast log file");
        return;
    }

    midpar_log_ast(ast, f);

    fclose(f);
}

static void init_modules()
{
    midflt_init_module();
    midtype_init_module();
}

int main(int argc, char **argv)
{
    // enables unicode
    setlocale(LC_CTYPE, "en_US.UTF-8");

    init_modules();

    midcmd_init_args(argc, (const char *const *)argv);

    char *src = nullptr;
    struct midlex_Tokenize lex = {};
    struct midpar_AST ast = {};

    if (!midcmd_get_args()->src) {
        fprintf(stderr, "expected an input file\n");
        goto failed;
    }

    src = read_file(midcmd_get_args()->src);
    if (!src)
        goto failed;

    lex = midlex_tokenize(src, midcmd_get_args()->src);
    if (print_diags(&lex.diags))
        goto failed;

    ast = midpar_create_ast(lex.toks.arr);

    if (print_diags(&ast.diags))
        goto failed;

    if (midcmd_get_args()->log_tokens)
        log_tokens(&lex.toks);
    if (midcmd_get_args()->log_symbols)
        log_symbols(&lex.symtbl);

    if (midcmd_get_args()->ast_out)
        log_ast(midcmd_get_args()->ast_out, &ast);
    if (midcmd_get_args()->dump_ast)
        midsema_dump_json(&ast, stdout);

    /*
    test_mangling(&scope);

    midllvm_init_codegen();
    midllvm_codegen(&root);
    */

    midpar_ast_deinit(&ast);
    midlex_tokenize_deinit(&lex);
    free(src);
    return 0;

failed:
    midpar_ast_deinit(&ast);
    midlex_tokenize_deinit(&lex);
    free(src);
    return 1;
}
