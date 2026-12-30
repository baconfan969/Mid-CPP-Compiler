class Class {
public:
    int x;

    int operator+(int);
};

int Class::operator+(int y)
{
    return x + y;
}

Class &Class::operator=(const Class &) {}

int main()
{
    Class x;
    x + 10;
}
