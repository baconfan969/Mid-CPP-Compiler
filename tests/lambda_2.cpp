class Class {
    int x;

    void func_1() const
    {
        auto lambda = [=] { return this->x; }; // no error
    }

    void func_2() const
    {
        auto lambda = [=] { return x; }; // no error
    }

    void func_3() const
    {
        auto lambda = [=] { return [=] { return x; }(); }; // no error
    }

    void func_4() const
    {
        auto lambda = [this] { return x; }; // no error
    }

    void func_5() const
    {
        auto lambda = [] { return x; }; // "error: undeclared identifier 'x'"
    }

    void func_6() const
    {
        class Nested {
            int y = [=] { return x; }(); // "error: undeclared identifier 'x'"
        };
    }

    void func_7() const
    {
        // "error: undeclared identifier 'x'"
        auto lambda = [] { return [=] { return x; }(); }; // error
    }

    int func_8() const
    {
        auto lambda = [&] { return [this] { return x; }(); }; // no error
    }

    int func_9() const
    {
        auto lambda = [this] { return [this] { return x; }(); }; // no error
    }
};
