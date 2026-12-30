# Mid C++ Compiler (mcppc)

A *very very* early WIP C++ compiler written in C23.

I'm currently planning on only supporting C++11 because I would like to finish
this project before I die.

Also worth mentioning this codebase has absolutely no AI written code because
I would never rely on a clanker to write my code for me.

## Language Support

While I'm planning on fully supporting C++11, right now the compiler is an early
WIP so that goal's a ways away right now.

### C Support

I might eventually add support for parsing C as well but right now the focus
is on C++.

# Building

This compiler has no external dependencies other than CMAKE so if you have a
C23 compatible compiler you should be able to run the following in the project
directory to build the mcppc binary:

```
cmake .
make
```

The binary should then be in the "bin/" folder:

```
bin/mcppc --help
```

Note that I have only tested this codebase with CLang on Linux Mint and macOS.

# Project Structure

* src/lexer/          - Stuff related to the lexing pass
* src/parser/         - AST data types and parsing the token stream
* src/sema/           - Stuff for operating on the AST
* src/generics/       - Generic data structures
* tests/              - C++ test programs go here

The include directory mirrors the src directory.

# Modules

There are several modules within the compiler for various tasks.
Here's a brief overfiew of all of them:

* mid_*           - Top level prefix, everything not in its own module goes in
                  here.
* midflt_*        - Arbitrary precision floats
* midint_*        - Arbitrary precision integers
* midllvm_*       - Stuff related to LLVM, like generating LLVM IR
* midcmd_*        - Stuff related to the command line, like parsing command line
                    arguments
* middiag_*       - Stuff related to compiler diagnostics
* midstr_*        - Stuff related to dynamic strings
* midgen_*        - Generic data types
* midlex_*        - The lexer
* midlit_*        - Stuff related to literals
* midast_*        - The AST
* midpar_*        - The parser
* midsema_*       - The semantic analyser
* midsymb_*       - The symbol table
* midtype_*       - Info about C++ data types
* midutf8_*       - UTF8 stuff
