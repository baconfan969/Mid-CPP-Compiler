class Class {
    int x, y, z;
    static int u, v, w;

    void func()
    {
        [&] -> void { [&, this] -> void { x + y - z; }; };
    }
};
