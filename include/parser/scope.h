#pragma once

#include "diag.h"
#include "lexer/token.h"

#ifdef __cplusplus
extern "C" {
#endif

// FIXME: doesnt work with operator overloads
struct midsema_Ident *midpar_parse_scope_res(midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             const struct midsema_Scope *scope,
                                             struct mid_DiagVec *diags);
// returns the next idx after the scope resolution
midlex_TokenIter midpar_skip_scope_res(midlex_TokenIter start);
// does start point to the beginning of a scope resolution
bool midpar_is_scope_res(midlex_TokenIter start);

#ifdef __cplusplus
}
#endif
