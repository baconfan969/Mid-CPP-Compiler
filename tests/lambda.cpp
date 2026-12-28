int main()
{
    int var;
    static int static_var;

    // no error
    [&] -> int { return var; };

    // no error
    [=] -> int { return var; };

    // no error
    [var] -> int { return var; };

    // no error
    [] -> int { return static_var; };

    // no error
    [] -> int { return main(); };

    // "error: 'main' in the lambda capture list is not a variable"
    [main] -> int { return 1 + 2; };

    // "error: 'static_var' in the lambda capture list does not have automatic
    // storage duration"
    [static_var] -> int { return 1 + 2; };

    // "error: can't use 'this' outside of a non-static member function"
    [this] -> int { return 1 + 2; };

    // no error
    [=, &var] -> int { return 1 + 2; };

    // "error: can't capture by value when the capture default is '='"
    [=, var] -> int { return 1 + 2; };

    // no error
    [&, var] -> int { return 1 + 2; };

    // "error: can't capture by reference when the capture default is '&'"
    [&, &var] -> int { return 1 + 2; };

    // "error: undeclared identifier 'u'"
    [u] -> int { return 1 + 2; };

    // "error: expected identifier"
    [= u, v] -> int { return 1 + 2; };

    // "error: expected identifier"
    [&5](int x, float y) -> int { return x + y; };

    // "error: expected identifier"
    [+](int x, float y) -> int { return x + y; };

    // "error: can't capture 'this' by reference"
    [&this](int x, float y) -> int { return x + y; };
}
