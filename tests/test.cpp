int main()
{
    int *(*(*p0)(int, char **)[5]);
    int((*(*p1)[10])(int, char, ...)[20]);

    return 0;
}
