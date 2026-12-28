#pragma once

// TODO: move the helper functions into a different file to prevent circular
//       includes

#include "generics/dynarray.h"
#include "position.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_FuncDecl;

enum middiag_WarnFlag {
    MIDDIAG_WARN_EXTRA_QUALIFICATION,
};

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
};
midgen_dynarray_struct_named(mid_DiagVec, struct mid_Diag);

void middiag_deinit(struct mid_Diag *self);
void middiag_print(const struct mid_Diag *diag);

struct midlex_Token;

[[gnu::format(printf, 3, 4)]]
struct mid_Diag middiag_create_simple(enum middiag_Type type,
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
// access                           - corresponds to midpar_ClassAccess
struct mid_Diag middiag_field_not_visible_err(int access,
                                              const struct midlex_Token *tok);

struct mid_Diag
middiag_ident_declared_here_note(const char *name,
                                 const struct midlex_Token *tok);
struct mid_Diag middiag_ident_defined_here_note(const char *name,
                                                const struct midlex_Token *tok);
struct mid_Diag
middiag_field_declared_here_note(const struct midlex_Token *tok);
struct mid_Diag
middiag_using_this_func_note(const struct midpar_FuncDecl *func);

#ifdef __cplusplus
}
#endif
