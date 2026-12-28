int main()
{
    [=, u, v] -> int { return 1 + 2; };

    // "error: expected identifier"
    // [= u, v] -> int { return 1 + 2; };

    // "error: expected identifier"
    // [&5](int x, float y) -> int { return x + y; };

    // "error: expected identifier"
    // [+](int x, float y) -> int { return x + y; };

    // "error: can't capture 'this' by reference"
    // [&this](int x, float y) -> int { return x + y; };
}
