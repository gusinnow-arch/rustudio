// Adapted from the LLVM Project under Apache-2.0 WITH LLVM-exception.
// Instructions verbatim from compiler-rt llvmorg-20.1.8; see LICENSE-LLVM.txt.
#if !defined(__x86_64__)
#error Intel x86_64 only
#endif
.text
.balign 4
#if defined(__APPLE__)
.private_extern ____chkstk_darwin
.globl ____chkstk_darwin
____chkstk_darwin:
#elif defined(NCODE_RUNTIME_TEST)
.globl ncode_test_stack_probe
.hidden ncode_test_stack_probe
ncode_test_stack_probe:
#else
#error Only for macOS or the native x86_64 test harness
#endif
        push   %rcx
        push   %rax
        cmp    $0x1000,%rax
        lea    24(%rsp),%rcx
        jb     1f
2:
        sub    $0x1000,%rcx
        test   %rcx,(%rcx)
        sub    $0x1000,%rax
        cmp    $0x1000,%rax
        ja     2b
1:
        sub    %rax,%rcx
        test   %rcx,(%rcx)
        pop    %rax
        pop    %rcx
        ret

#if defined(__ELF__)
.section .note.GNU-stack,"",@progbits
#endif
