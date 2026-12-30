#pragma once

#include "ast/type.h"
#include "diag.h"
#include "lexer/token.h"

#ifdef __cplusplus
extern "C" {
#endif

// diags - optional
void midpar_set_squal_flag(struct midast_TypeStorQual *qual,
                           const struct midlex_Token *tok,
                           struct mid_DiagVec *diags);
// diags - optional
void midpar_set_dqual_flag(struct midast_TypeDataQual *qual,
                           const struct midlex_Token *tok,
                           struct mid_DiagVec *diags);
// diags - optional
midlex_TokenIter midpar_parse_quals(midlex_TokenIter start,
                                    struct midast_TypeStorQual *squals,
                                    struct midast_TypeDataQual *dquals,
                                    struct mid_DiagVec *diags);

struct midast_Type
midpar_parse_type(midlex_TokenIter start, midlex_TokenIter *out_end,
                  struct midsema_Scope *scope, midlex_TokenIter *out_declname,
                  bool is_type_id, struct midast_Allocators *allocs,
                  struct mid_DiagVec *diags);
// used if the type is inside an expression. prevents the type parser from
// trying to parse parentheses and automatically assumes the type is a type id.
struct midast_Type midpar_parse_type_in_expr(midlex_TokenIter start,
                                             midlex_TokenIter *out_end,
                                             struct midsema_Scope *scope,
                                             struct midast_Allocators *allocs,
                                             struct mid_DiagVec *diags);
struct midast_Type midpar_parse_type_base(midlex_TokenIter start,
                                          midlex_TokenIter *out_end,
                                          struct midsema_Scope *scope,
                                          struct midast_Allocators *allocs,
                                          struct mid_DiagVec *diags);
struct midast_Type midpar_parse_type_no_base(
    midlex_TokenIter start, midlex_TokenIter *out_end,
    const struct midast_Type *base, struct midsema_Scope *scope,
    midlex_TokenIter *out_declname, bool is_type_id,
    struct midast_Allocators *allocs, struct mid_DiagVec *diags);
// can the token be the start of a type?
bool midpar_valid_type_start(midlex_TokenIter tok,
                             const struct midsema_Scope *scope);

#ifdef __cplusplus
}
#endif
