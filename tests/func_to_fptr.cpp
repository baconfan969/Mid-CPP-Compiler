void func(int, int);
void func(float);

int main()
{
    void (*fptr)(int, int) = func;
}
