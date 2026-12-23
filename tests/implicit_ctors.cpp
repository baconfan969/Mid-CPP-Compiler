class NonMovable {
    NonMovable(NonMovable &&) = delete;
};

class Base {
    // Base() = default;
    // Base(int x = 10);

    int &&ref;

    Base(Base &) = default;
};

class Test : Base {
    NonMovable field;
};

// Base var;

/*
Test &&func();

Test other = func();
*/
