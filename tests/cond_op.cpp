constexpr int fib(int n)
{
    return n <= 1 ? n : (fib(n - 2) + fib(n - 1));
}

int main()
{
    fib(10);
}
