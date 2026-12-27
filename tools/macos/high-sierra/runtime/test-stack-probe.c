/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
/* Ported from NCode-Codex runtime test, checking only stack probes here. */
static void probe(size_t n) {
    uintptr_t ax = n, cx = 0x5123746512345678ULL;
    __asm__ volatile ("call ncode_test_stack_probe" : "+a"(ax), "+c"(cx) : : "cc", "memory");
    assert(ax == n && cx == 0x5123746512345678ULL);
}
int main(void) {
    const size_t sizes[] = {0, 1, 7, 4095, 4096, 4097, 8192, 12289, 65536};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) probe(sizes[i]);
    pid_t pid = fork(); assert(pid >= 0);
    if (!pid) {
        struct rlimit zero = {0, 0}; assert(setrlimit(RLIMIT_CORE, &zero) == 0);
        struct rlimit stack = {262144, 262144}; assert(setrlimit(RLIMIT_STACK, &stack) == 0);
        probe(8 * 1024 * 1024); _exit(70);
    }
    int status=0; assert(waitpid(pid, &status, 0) == pid);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    return 0;
}
