void func(const int *p);
void func(int *p);

class Class {
public:
    Class(int x);
};

void func_2(Class arg);

void func_3(Class &&arg);

int main()
{
    int arr[10];
    func(arr);

    func_2(10);

    func_3(arr[0]);

    return 0;
}
