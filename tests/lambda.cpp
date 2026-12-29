int main()
{
    int x;
    char *str;
    const float &ref = x;

    auto lambda = [&, x, str](int arg) { return ref - arg; };
    lambda(10);
}
