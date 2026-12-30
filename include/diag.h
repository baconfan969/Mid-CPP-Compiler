#pragma once

#include "generics/dynarray.h"
#include "position.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midast_FuncDecl;

// gcc / clang style warning flags
enum middiag_WarnFlag {
    MIDDIAG_WARN_PEDANTIC_START,
    MIDDIAG_WARN_PEDANTIC_GENERIC, // the current mid_CXXVersion is used to
                                   // determine what version this corresponds
                                   // to
    MIDDIAG_WARN_PEDANTIC_CXX_11,
    MIDDIAG_WARN_PEDANTIC_END,

    MIDDIAG_WARN_DUPLICATE_DECL_SPECIFIER,

    MIDDIAG_WARN_DEFAULTED_FUNCTION_DELETED,

    MIDDIAG_WARN_END, // unused, just marks the end of the enum so it can be
                      // iterated over.
};
midgen_dynarray_struct_named(middiag_WarnFlagVec, enum middiag_WarnFlag);

// doesn't add the "-W" prefix
const char *middiag_warn_flag_to_str(enum middiag_WarnFlag flag);
enum middiag_WarnFlag middiag_get_pedantic_flag();

enum middiag_Type {
    MIDDIAG_TYPE_ERROR,
    MIDDIAG_TYPE_WARNING,
    MIDDIAG_TYPE_NOTE,
};

struct mid_Diag {
    struct mid_Position pos;
    const char *line; // terminated by '\n'
    char *msg;
    enum middiag_Type type;
    enum middiag_WarnFlag warn_flag;
};
midgen_dynarray_struct_named(mid_DiagVec, struct mid_Diag);

void middiag_deinit(struct mid_Diag *self);
void middiag_print(const struct mid_Diag *diag);

struct midlex_Token;

[[gnu::format(printf, 3, 4)]]
struct mid_Diag middiag_create_simple(enum middiag_Type type,
                                      const struct midlex_Token *tok,
                                      const char *restrict fmt, ...);

[[gnu::format(printf, 3, 4)]]
struct mid_Diag middiag_create_warn(enum middiag_WarnFlag flag,
                                    const struct midlex_Token *tok,
                                    const char *restrict fmt, ...);

struct mid_Diag middiag_missing_semicolon_err(const struct midlex_Token *tok);
struct mid_Diag middiag_expected_token_err(const char *name,
                                           const struct midlex_Token *tok);
struct mid_Diag middiag_unexpected_token_err(const char *name,
                                             const struct midlex_Token *tok);
struct mid_Diag middiag_ident_redefined_err(const char *name,
                                            const struct midlex_Token *tok);
struct mid_Diag middiag_ident_undeclared_err(const char *name,
                                             const struct midlex_Token *tok);
struct mid_Diag middiag_func_redefined_err(const struct midast_FuncDecl *func);
struct mid_Diag
middiag_implicitly_decl_func_redefined_err(const struct midast_FuncDecl *func);
// access                           - corresponds to midast_ClassAccess
struct mid_Diag middiag_field_not_visible_err(int access,
                                              const struct midlex_Token *tok);

struct mid_Diag
middiag_ident_declared_here_note(const char *name,
                                 const struct midlex_Token *tok);
struct mid_Diag middiag_ident_defined_here_note(const char *name,
                                                const struct midlex_Token *tok);
struct mid_Diag
middiag_func_declared_here_note(const struct midast_FuncDecl *func);
struct mid_Diag
middiag_func_defined_here_note(const struct midast_FuncDecl *func);
struct mid_Diag
middiag_field_declared_here_note(const struct midlex_Token *tok);
struct mid_Diag
middiag_using_this_func_note(const struct midast_FuncDecl *func);

#ifdef __cplusplus
}
#endif
