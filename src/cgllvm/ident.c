#include "cgllvm/ident.h"

void midllvm_ident_deinit(struct midllvm_Ident *self)
{
    free(self->name);
}
