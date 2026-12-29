int main()
{
    int x;
    [&](int arg) { return x + arg; };
}

/*
int main()
{
    int x;
    char *str;
    const float &ref = x;

    auto lambda = [&, x, str](int arg) { return ref - arg; };
    lambda(10);

    // -Wpedantic: "warning: ISO C++11 doesn't support deducing the return type
    // of a lambda with multiple statements [-Wpedantic]"
    []() {
        int x = 10;
        return x;
    };
}
*/
