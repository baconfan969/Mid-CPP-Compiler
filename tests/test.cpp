void func(const int *p);
void func(int *p);

class Class {
public:
    int x;

    constexpr Class() : x(123) {};

    constexpr Class(int x) : x(x) {};

    constexpr Class(const Class &other) : x(other.x) {};
    // Class(Class &&) = delete;
    constexpr Class(Class &&other) : x(other.x) {};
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
    Class direct_list_2{direct_list_1};
    Class direct_list_3{Class(10)};
    // Class direct_list_4{10.f};

    static constexpr int constexpr_var_1 = 10;
    constexpr int constexpr_var_2(constexpr_var_1 + 10);
    constexpr Class constexpr_var_3(constexpr_var_1 + 5);
    static constexpr Class constexpr_var_4 = 67;
    constexpr Class constexpr_var_5(Class(67));
    constexpr const Class &constexpr_var_6 = constexpr_var_4;

    constexpr int copy_value_init_1 = {};
    constexpr Class copy_value_init_2 = {};

    constexpr int copy_direct_init_1 = {5};
    constexpr Class copy_direct_init_2 = {6};

    int &ref_direct_init_1(y);
    const int &ref_direct_init_2(10);
    int &&ref_direct_init_3(10);
    Class &ref_direct_init_4(x);
    const Class &ref_direct_init_5(10);
    Class &&ref_direct_init_6(10);

    constexpr const int &ref_copy_direct_list_init_1 = {constexpr_var_1};

    return 0;
}
