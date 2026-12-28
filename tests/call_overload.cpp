class Functor {
public:
    int operator()(int x, float y);
    float operator()(float x, int y);
};

int main()
{
    Functor var;
    auto x = var(1, 2); // compiler should mark this call as ambiguous
    auto y = var(1.f, 2);
}
