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
    // doesn't work yet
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
}
