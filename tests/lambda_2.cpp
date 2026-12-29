class Class {
    int x;

    int func()
    {
        auto lambda = [=] { return this->x; };

        return lambda();
    }
};
