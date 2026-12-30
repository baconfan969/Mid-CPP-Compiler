#pragma once

#include "diag.h"
#include "lexer/token.h"

#ifdef __cplusplus
extern "C" {
#endif

struct midpar_ScopeResResult {
    union {
        // used if is_operator is false.
        // if the qualified name is a function, this points to any existing
        // overload
        struct midsema_Ident *ident;

        // used if is_operator is true
        struct midsema_Scope *parent;
    };

    bool is_operator; // did the scope res end in the operator keyword?
                      // example:         A::B::operator int()
    bool is_dtor;     // true if the scope resolution refers to a dtor
                      // example:         A::B::~B()
    bool failed;
};

// out_end                      - optional. the end of the scope res.
//                                on failure, this is set to however far the
//                                function managed to get before failing.
// diags                        - optional.
struct midpar_ScopeResResult
midpar_parse_scope_res(midlex_TokenIter start, midlex_TokenIter *out_end,
                       const struct midsema_Scope *scope,
                       struct mid_DiagVec *diags);
// returns the next idx after the scope resolution
midlex_TokenIter midpar_skip_scope_res(midlex_TokenIter start);
// does start point to the beginning of a scope resolution
bool midpar_is_scope_res(midlex_TokenIter start);

#ifdef __cplusplus
}
#endif
