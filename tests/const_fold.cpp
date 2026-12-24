constexpr const char *const_str_func()
{
    return "asdf";
}

constexpr int const_func(int x)
{
    ;
    return 1 + const_str_func()[x];
}

constexpr int const_recursive_func()
{
    return const_recursive_func();
}

constexpr const int &const_ref_func(const int &x)
{
    return x;
}

void func()
{
    constexpr static int x = 10;
    constexpr const int *a = &x;
    constexpr const int *b = a + 1;
    constexpr int d_a = *a;

    constexpr const char *str = "asdf";
    constexpr const char *str_p0a = str + 0;
    constexpr const char *str_p1a = str + 1;
    constexpr const char *str_p2a = str + 2;
    constexpr const char *str_p3a = str + 3;
    constexpr const char *str_p4a = str + 4;
    constexpr const char *str_p5a = str + 5;
    constexpr char str_c0 = str[0];
    constexpr char str_c1 = str[1];
    constexpr char str_c2 = str[2];
    constexpr char str_c3 = str[3];
    constexpr char str_c4 = str[4];
    constexpr const char *str_p0b = &str[0];
    constexpr const char *str_p1b = &str[1];
    constexpr const char *str_p2b = &str[2];
    constexpr const char *str_p3b = &str[3];
    constexpr const char *str_p4b = &str[4];
    constexpr const char *str_p5b = &str[5];

    class Class {
    public:
        int x = 0, y = 1, z = 2;
    };

    constexpr static Class class_var;
    constexpr const Class *class_p0 = &class_var;
    constexpr const Class *class_p1 = &class_var + 1;

    constexpr auto field = class_var.x;
    constexpr auto p_field = class_p0->y;
    constexpr auto adding_fields = class_var.z + class_var.y;
    constexpr auto adding_p_fields = class_p0->z + class_p0->y;
    constexpr const int *field_ptr = &class_var.y;

    constexpr long double *flt_p = nullptr;

    constexpr int func_call0 = const_func(0);
    constexpr int func_call1 = const_func(1);
    constexpr int func_call2 = const_func(2);
    constexpr int func_call3 = const_func(3);
    constexpr int func_call4 = const_func(4);

    static int rt_val = 10;
    constexpr int *ptr_to_rt = &rt_val;

    static int rt_val_arr[5];
    constexpr int *ptr_to_rt_elem = &rt_val_arr[2];

    constexpr int &ref_to_rt = rt_val;
    constexpr const int &ref_to_ct = x;

    static constexpr int &&rvalue_ref = 10;

    constexpr int adding_refs = ref_to_ct + ref_to_ct;

    const int implicit_constexpr = 10;
    constexpr int adding_implicit_constexpr = implicit_constexpr + 5;

    constexpr const int &func_ref = const_ref_func(x);
    constexpr int func_cpy = const_ref_func(x);

    union Union {
        int x = 10;
        float y;

        // constexpr Union() : x(10) {}
    };

    constexpr Union union_var;
    constexpr int get_union_memb = union_var.x;

    static Union rt_union_var;
    constexpr int *get_rt_union_memb_ptr = &rt_union_var.x;
    constexpr int &get_rt_union_memb_ref = rt_union_var.x;

    class ClassWCtor {
    public:
        int x;
        int y;
        char z;

        constexpr ClassWCtor(int arg) : x{arg}, y(10.f), z() {}
    };

    ClassWCtor class_w_ctor = ClassWCtor(x % 3);

    constexpr static int &&var = 10;
}
