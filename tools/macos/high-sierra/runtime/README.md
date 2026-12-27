# Intel High Sierra stack probe

This is the page-touching stack probe, **not** an empty stub and not a system-library change. Source: [NCode-Codex at 920a434](https://github.com/gusinnow-arch/NCode-Codex/tree/920a4342746d5f63d50fafa7dcb67f3ff8bef8b4/scripts/high-sierra-runtime), adapted from the [LLVM compiler-rt llvmorg-20.1.8 chkstk implementation](https://github.com/llvm/llvm-project/blob/llvmorg-20.1.8/compiler-rt/lib/builtins/x86_64/chkstk.S). Keep LICENSE-LLVM.txt with distributed binaries. The harness is based on the NCode runtime tests and checks only the stack probe.

The upstream v0.11.4 Intel binary imports `____chkstk_darwin`. On Intel macOS, compile the assembly using `clang -arch x86_64 -mmacosx-version-min=10.13 -c stack-probe.S -o /absolute/path/stack-probe.o`, pass `-C link-arg=/absolute/path/stack-probe.o` to **target** rustc invocations, and verify that the final binary does not import it. Do not mask warnings from other unresolved runtime dependencies.

Linux x86_64 contract check (run in this directory):

```sh
cc -O2 -Wall -Wextra -Werror -mno-red-zone -DNCODE_RUNTIME_TEST test-stack-probe.c stack-probe.S -o test-probe
./test-probe
```

This tests register preservation, boundary sizes and that excessive stack growth in a subprocess really traps. It does not test the GUI on an old Mac.
