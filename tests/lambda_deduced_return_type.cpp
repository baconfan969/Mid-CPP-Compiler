int non_overloaded(int);
void overloaded(int);
char *overloaded(float);

int main()
{
    // returns void
    // [] {};

    // returns void
    // [] { return; };

    // returns void
    /*
    [] {
        return;
        return;
    };
    */

    // returns int
    // [] { return 1; };

    // returns int
    // [](const int arg) { return arg; };

    // "error: can't deduce the return type of a lambda with multiple return
    // statements"
    // should also note each return statement
    /*
    [] {
        return 1;
        return 2;
    };
    */

    // returns int
    /*
    [] {
        int x = 10;
        return x;
    };
    */

    // returns void
    /*
    [] {
        int x = 10;
        float y = 10.f;
        class Class {
            int func()
            {
                return 123;
            }
        };
    };
    */

    // returns int (*)(int)
    // [] { return non_overloaded; };

    // "error: can't deduce the return type of a lambda from the type
    // '<'overloaded' in the root scope>'"
    [] { return overloaded; };
}
