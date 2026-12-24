class NonMovable {
    NonMovable(NonMovable &&) = delete;

public:
    NonMovable();
};

class Base {
    // Base() = default;
    // Base(int x = 10);

    int &&ref;

    Base(Base &) = default;

public:
    Base();
};

class Test : Base {
    NonMovable field;

public:
    Test();
};

int main()
{
    NonMovable var, other;
    var = other;
}

// Base var;

/*
Test &&func();

Test other = func();
*/
