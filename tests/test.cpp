void func(const int *p);
void func(int *p);

class Class {
public:
    Class(int x);

    Class(Class &);
    Class(Class &&) = delete;
};

void func_2(Class arg);

void func_3(Class &&arg);

int main()
{
    int arr[10]{10, 'a'};
    func(arr);

    func_2(10);

    func_3(arr[0]);

    Class x = 10;
    int y = 20;
    int z = 30.f;

    Class class_arr[2]{10, 20.f};

    return 0;
}
