int main()
{
    int x;
    char *str;
    const float &ref = x;

    [&, x, str] { return ref; };
}
