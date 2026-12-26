Run `make fuzz` using Clang with libFuzzer and sanitizer runtimes installed.
On macOS use `make fuzz FUZZ_CC="$(brew --prefix llvm)/bin/clang"`.
The smoke run passes 10,000 length-delimited buffers to the request line parser.
Run `bin/fuzz-http corpus/` with a writable corpus for a longer session.
