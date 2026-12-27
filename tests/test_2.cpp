class NonMovable {
public:
    NonMovable() = default;
    NonMovable(NonMovable &&) = delete;
    // NonMovable(NonMovable &&) = default;
};

class Derivative : NonMovable {
public:
    Derivative() = default; // warns abt the ctor being implicitly deleted
};

class Literal {
public:
    int x, y;

    constexpr Literal(int x = 0, int y = 0) : x(x), y(y) {}

    constexpr Literal operator+(const Literal &other) const
    {
        return Literal(x + other.x, y + other.y);
    }
};

int main()
{
    /*
    Derivative a, b;
    a = b; // detects the copy assignment is deleted
    */

    constexpr NonMovable nm_a =
        NonMovable(); // detects the move ctor is deleted

    constexpr Literal l_a(1, 2), l_b(3, 4);
    constexpr Literal l_c = l_a + l_b;
}
