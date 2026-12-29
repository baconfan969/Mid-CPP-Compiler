class Class {
    int x;

    int func() const
    {
        auto lambda = [=] { return this->x; };

        return lambda();
    }
};
