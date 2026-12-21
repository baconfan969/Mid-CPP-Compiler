void func(const int *p);
void func(int *p);

class Class {
public:
    int x;

    constexpr Class(int x) : x(x) {};

    Class(Class &);
    Class(Class &&) /* = delete*/;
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

    Class direct_1(10);
    Class direct_2(direct_1);
    Class direct_3(Class(10));

    Class direct_list_1{10};
    Class direct_list_2(direct_list_1);
    Class direct_list_3(Class(10));
    // Class direct_list_4{10.f};

    return 0;
}
