void func(int, int);
int func(float);
int func(float, ...);

int main()
{
    void (*fptr_1)(int, int) = func; // no error

    int (*fptr_2)(float) = func; // no error

    void (*fptr_3)(float) = func; // can't convert

    int (*fptr_4)(int) = func; // can't convert

    int (*fptr_5)(float, ...) = func; // no error
}
