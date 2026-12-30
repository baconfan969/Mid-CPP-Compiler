#include "cmd.h"
#include "apfloat.h"
#include "diag.h"
#include "generics/dynarray.h"
#include "ints.h"
#include "mid_alloc.h"
#include "version.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool cmd_args_inited = false;
static struct midcmd_Args cmd_args;

static void print_help_menu(void)
{
    printf("Mid C++ Compiler\n\n");
    printf("Usage: mcppc [options] file...\n\n");
    printf("Options:\n");
    printf("\t-h, --help\t\tPrint the help menu\n");
    printf("\t-W, -Wno\t\tEnable or disable warnings respectively\n");
    printf("\t-std=<version>, --std=<version>\t\tWhich ISO C++ version to "
           "target. Currently the only supported target is ISO C++11\n");
    printf("\t--ast\t\tLog the contents of the AST in an easily readable "
           "format\n");
    printf("\t-ast-dump\t\tDump the contents of the AST in JSON\n");
    printf("\t--log-tokens\t\tLog a list of every token in the compilation "
           "unit\n");
    printf("\t--log-symbols\t\tLog a list of every symbol in the compilation "
           "unit\n");
    printf("\t-fset-rounding-mode=<mode>\t\tTells the compiler to assume a "
           "specific rounding mode. Valid modes are \"nearest-ties-even\", "
           "\"nearest-ties-away\", \"down\", \"up\" and \"towards-zero\". By "
           "default the "
           "compiler assumes \"nearest-ties-even\" is selected\n");
    printf("\t-fconstexpr-depth=<num>\t\tMaximum allowed recursion depth "
           "within a constant expression\n");
    printf("\t-fconstexpr-steps=<num>\t\tMaximum allowed number of evaluation "
           "steps within a constant expression\n");
}

// finds the equals sign in the argument. returns -1 if it couldn't be found
// example: "-std=c++11"
//               ^
//          find_eq(arg)
static mid_isize find_eq(const char *arg)
{
    for (mid_isize i = 0; arg[i] != '\0'; ++i) {
        if (arg[i] == '=')
            return i;
    }

    return -1;
}

static char *get_arg_with_eq_name(const char *arg, mid_isize eq)
{
    char *name = mid_malloc((eq + 1) * sizeof(*name));
    memcpy(name, arg, eq * sizeof(*name));
    name[eq] = '\0';

    return name;
}

static char *get_arg_with_eq_value(const char *arg, mid_isize eq)
{
    mid_isize arg_len = strlen(arg);
    mid_isize val_len = arg_len - eq;

    char *val = mid_malloc((val_len + 1) * sizeof(*val));
    strcpy(val, &arg[eq + 1]);

    return val;
}

static void print_warn(const char *restrict fmt, ...)
{
    va_list args;
    va_start(args);

    fprintf(stderr, "%swarning%s: ", midcmd_ansi_magenta, midcmd_ansi_reset);
    vfprintf(stderr, fmt, args);

    va_end(args);
}

static void fset_rounding_mode(struct midcmd_Args *args, const char *val)
{
    if (!strcmp(val, "nearest-ties-even"))
        args->fpu.rmode = MIDFLT_ROUND_NEAREST_TIES_EVEN;
    else if (!strcmp(val, "nearest-ties-away"))
        args->fpu.rmode = MIDFLT_ROUND_NEAREST_TIES_AWAY;
    else if (!strcmp(val, "down"))
        args->fpu.rmode = MIDFLT_ROUND_DOWN;
    else if (!strcmp(val, "up"))
        args->fpu.rmode = MIDFLT_ROUND_UP;
    else if (!strcmp(val, "towards-zero"))
        args->fpu.rmode = MIDFLT_ROUND_TOWARDS_ZERO;
    else
        print_warn("unknown rounding mode '%s'\n", val);
}

static void set_language_version(struct midcmd_Args *args, const char *arg)
{
    const char *unsupported_str = "%s isn't supported, defaulting to c++11\n";

    if (!strcmp(arg, "c++98"))
        print_warn(unsupported_str, arg);
    else if (!strcmp(arg, "c++03"))
        print_warn(unsupported_str, arg);
    else if (!strcmp(arg, "c++11"))
        args->cxx_version = MID_CXX_11;
    else if (!strcmp(arg, "c++14"))
        print_warn(unsupported_str, arg);
    else if (!strcmp(arg, "c++17"))
        print_warn(unsupported_str, arg);
    else if (!strcmp(arg, "c++20"))
        print_warn(unsupported_str, arg);
    else if (!strcmp(arg, "c++23"))
        print_warn(unsupported_str, arg);
    else if (!strcmp(arg, "c++26"))
        print_warn(unsupported_str, arg);
    else
        print_warn("unknown language version '%s', defaulting to c++11\n", arg);

    args->cxx_version = MID_CXX_11;
}

// returns true if the argument was successfully read, false otherwise
static bool read_arg_with_eq(struct midcmd_Args *args, const char *arg)
{
    mid_isize eq = find_eq(arg);
    if (eq == -1)
        return false;

    char *name = get_arg_with_eq_name(arg, eq);
    char *val = get_arg_with_eq_value(arg, eq);

    bool found = true;
    if (!strcmp(name, "-fset-rounding-mode"))
        fset_rounding_mode(args, val);
    else if (!strcmp(name, "-fconstexpr-depth"))
        args->max_constexpr_recursion = strtol(val, nullptr, 0);
    else if (!strcmp(name, "-fconstexpr-steps"))
        args->max_constexpr_steps = strtol(val, nullptr, 0);
    else if (!strcmp(name, "-std") || !strcmp(name, "--std"))
        set_language_version(args, val);
    else
        found = false;

    free(name);
    free(val);
    return found;
}

// returns MIDDIAG_WARN_END if there was no matching warning flag
// NOTE: str shouldn't include the "-W" or "-Wno-" prefix
static enum middiag_WarnFlag get_warning_flag(const char *str)
{
    for (enum middiag_WarnFlag i = 0; i < MIDDIAG_WARN_END; ++i) {
        const char *flag = middiag_warn_flag_to_str(i);
        if (!strcmp(flag, str))
            return i;
    }

    return MIDDIAG_WARN_END;
}

enum middiag_WarnFlag *
find_disabled_flag(const struct middiag_WarnFlagVec *flags,
                   enum middiag_WarnFlag flag)
{
    for (mid_isize i = 0; i < flags->len; ++i) {
        if (flags->arr[i] == flag)
            return &flags->arr[i];
    }

    return nullptr;
}

static void disable_warning_flag(struct midcmd_Args *args,
                                 enum middiag_WarnFlag flag)
{
    // make sure not to add any duplicates
    if (!find_disabled_flag(&args->disabled_warns, flag))
        midgen_dynpush(&args->disabled_warns, flag);
}

static void enable_warning_flag(struct midcmd_Args *args,
                                enum middiag_WarnFlag flag)
{
    enum middiag_WarnFlag *disabled =
        find_disabled_flag(&args->disabled_warns, flag);
    if (!disabled)
        return;

    mid_isize idx = disabled - args->disabled_warns.arr;
    midgen_dynremove(&args->disabled_warns, idx);
}

static void disable_warning(struct midcmd_Args *args, const char *arg)
{
    const char *flag_str = &arg[sizeof("-Wno-") - 1];

    if (!strcmp(flag_str, "pedantic")) {
        disable_warning_flag(args, MIDDIAG_WARN_PEDANTIC_GENERIC);
    } else {
        enum middiag_WarnFlag flag = get_warning_flag(flag_str);
        if (flag == MIDDIAG_WARN_END) {
            print_warn("unknown warning flag '%s'\n", flag_str);
            return;
        }

        disable_warning_flag(args, flag);
    }
}

static void enable_warning(struct midcmd_Args *args, const char *arg)
{
    const char *flag_str = &arg[sizeof("-W") - 1];

    if (!strcmp(flag_str, "all")) {
        midgen_dynclear(&args->disabled_warns);
    } else if (!strcmp(flag_str, "pedantic")) {
        enable_warning_flag(args, MIDDIAG_WARN_PEDANTIC_GENERIC);
    } else {
        enum middiag_WarnFlag flag = get_warning_flag(flag_str);
        if (flag == MIDDIAG_WARN_END) {
            print_warn("unknown warning flag '%s'\n", flag_str);
            return;
        }

        enable_warning_flag(args, flag);
    }
}

static void disable_all_warnings(struct midcmd_Args *args)
{
    midgen_dynclear(&args->disabled_warns);

    for (enum middiag_WarnFlag i = 0; i < MIDDIAG_WARN_END; ++i) {
        midgen_dynpush(&args->disabled_warns, i);
    }
}

static void set_default_args(struct midcmd_Args *args)
{
    midgen_dynpush(&args->disabled_warns, MIDDIAG_WARN_PEDANTIC_GENERIC);

    args->fpu.rmode = MIDFLT_ROUND_NEAREST_TIES_EVEN;

    args->max_constexpr_recursion = 512;
    args->max_constexpr_steps = 1048576;

    args->cxx_version = MID_CXX_11;
}

void midcmd_init_args(int argc, const char *const *argv)
{
    cmd_args = (struct midcmd_Args){};
    set_default_args(&cmd_args);

    bool help = false;

    for (int i = 1; i < argc; ++i) {
        if (!strncmp(argv[i], "-Wno-", 5))
            disable_warning(&cmd_args, argv[i]);
        else if (!strncmp(argv[i], "-W", 2))
            enable_warning(&cmd_args, argv[i]);
        else if (!strcmp(argv[i], "-w"))
            disable_all_warnings(&cmd_args);
        else if (!strcmp(argv[i], "-pedantic"))
            enable_warning_flag(&cmd_args, MIDDIAG_WARN_PEDANTIC_GENERIC);
        else if (!strcmp(argv[i], "--ast"))
            cmd_args.log_ast = true;
        else if (!strcmp(argv[i], "--log-tokens"))
            cmd_args.log_tokens = true;
        else if (!strcmp(argv[i], "--log-symbols"))
            cmd_args.log_symbols = true;
        else if (!strcmp(argv[i], "-ast-dump"))
            cmd_args.dump_ast_json = true;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help"))
            help = true;
        else if (read_arg_with_eq(&cmd_args, argv[i]))
            continue;
        else if (argv[i][0] == '-')
            print_warn("unknown cmd line argument '%s'\n", argv[i]);
        else
            cmd_args.src = argv[i];
    }

    cmd_args_inited = true;

    if (help)
        print_help_menu();
}

const struct midcmd_Args *midcmd_get_args(void)
{
    assert(cmd_args_inited);
    return &cmd_args;
}

const struct midcmd_FPUArgs *midcmd_get_fpu()
{
    return &midcmd_get_args()->fpu;
}

void midcmd_prt_line(const char *line)
{
    for (mid_isize i = 0; line[i] != '\n'; ++i)
        putchar(line[i]);
}

char *midcmd_fmt_to_str(const char *restrict fmt, ...)
{
    va_list args;
    va_start(args, fmt);

    char *str = midcmd_v_fmt_to_str(fmt, args);

    va_end(args);
    return str;
}

char *midcmd_v_fmt_to_str(const char *restrict fmt, va_list args)
{
    va_list argscpy;
    va_copy(argscpy, args);

    char *str = nullptr;
    int len = vsnprintf(str, 0, fmt, args);
    str = mid_malloc((len + 1) * sizeof(*str));
    vsnprintf(str, len + 1, fmt, argscpy);

    va_end(argscpy);

    return str;
}

void midcmd_prt_column_arrow(int32_t column)
{
    for (int32_t i = 0; i < column - 1; ++i)
        printf(" ");
    printf("^\n");
}
