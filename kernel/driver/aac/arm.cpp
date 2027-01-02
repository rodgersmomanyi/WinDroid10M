// What the compiler leaves to the C runtime on ARM32 only: Windows' way to divide. The divisor comes first, then the
// dividend; back come the quotient and, right after it, the remainder, which the compiler makes use of. A divisor of
// nought gives nought, as the processor's own division does.
#include <stdint.h>

extern "C" {
__attribute__((naked)) void __rt_udiv() {
    asm(".arch_extension idiv\n"
        "udiv r2, r1, r0\n"
        "mls r1, r2, r0, r1\n"
        "mov r0, r2\n"
        "bx lr\n");
}

__attribute__((naked)) void __rt_sdiv() {
    asm(".arch_extension idiv\n"
        "sdiv r2, r1, r0\n"
        "mls r1, r2, r0, r1\n"
        "mov r0, r2\n"
        "bx lr\n");
}

__attribute__((used)) int64_t pntaac_sdiv64(int64_t divisor, int64_t dividend, int64_t* remainder) {
    const uint64_t n = dividend < 0 ? 0 - static_cast<uint64_t>(dividend) : static_cast<uint64_t>(dividend);
    const uint64_t d = divisor < 0 ? 0 - static_cast<uint64_t>(divisor) : static_cast<uint64_t>(divisor);
    uint64_t q = 0, r = 0;
    if (d) {
        for (int i = 63; i >= 0; --i) {
            const bool over = r >> 63;
            r = (r << 1) | ((n >> i) & 1);
            if (over || r >= d) r -= d, q |= 1ULL << i;
        }
    }
    *remainder = static_cast<int64_t>(dividend < 0 ? 0 - r : r);
    return static_cast<int64_t>((dividend < 0) != (divisor < 0) ? 0 - q : q);
}

// r0:r1 divisor, r2:r3 dividend -> r0:r1 quotient, r2:r3 remainder.
__attribute__((naked)) void __rt_sdiv64() {
    asm("push {r4, lr}\n"
        "sub sp, sp, #16\n"
        "add r12, sp, #8\n"
        "str r12, [sp]\n"
        "bl pntaac_sdiv64\n"
        "ldr r2, [sp, #8]\n"
        "ldr r3, [sp, #12]\n"
        "add sp, sp, #16\n"
        "pop {r4, pc}\n");
}
}
