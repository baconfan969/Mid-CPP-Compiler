int main()
{
    int x;
    char *str;
    const float &ref = x;

    auto lambda = [&, x, str] { return ref; };
    lambda();
}
