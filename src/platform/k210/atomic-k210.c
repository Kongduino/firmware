// Sub-word atomics for the K210. RISC-V's atomic instructions work on 32 and
// 64 bits only, and GCC 8 leaves 1-byte operations (std::atomic<bool>) to
// libatomic, which the Kendryte toolchain doesn't link. These do them with a
// compare-and-swap on the aligned 32-bit word that holds the byte (the K210
// is little-endian).

#include <stdbool.h>
#include <stdint.h>

static volatile uint32_t *containingWord(volatile void *p, uint32_t *shift)
{
    *shift = ((uintptr_t)p & 3) * 8;
    return (volatile uint32_t *)((uintptr_t)p & ~(uintptr_t)3);
}

uint8_t __atomic_exchange_1(volatile void *p, uint8_t value, int order)
{
    (void)order;
    uint32_t shift;
    volatile uint32_t *word = containingWord(p, &shift);
    uint32_t mask = 0xFFu << shift;
    uint32_t old = __atomic_load_n(word, __ATOMIC_RELAXED);
    uint32_t replacement;
    do {
        replacement = (old & ~mask) | ((uint32_t)value << shift);
    } while (!__atomic_compare_exchange_n(word, &old, replacement, true, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED));
    return (uint8_t)((old & mask) >> shift);
}

bool __atomic_compare_exchange_1(volatile void *p, void *expected, uint8_t desired, bool weak, int success, int failure)
{
    (void)weak;
    (void)success;
    (void)failure;
    uint32_t shift;
    volatile uint32_t *word = containingWord(p, &shift);
    uint32_t mask = 0xFFu << shift;
    uint8_t want = *(uint8_t *)expected;
    uint32_t old = __atomic_load_n(word, __ATOMIC_RELAXED);
    while (true) {
        uint8_t current = (uint8_t)((old & mask) >> shift);
        if (current != want) {
            *(uint8_t *)expected = current;
            return false;
        }
        uint32_t replacement = (old & ~mask) | ((uint32_t)desired << shift);
        if (__atomic_compare_exchange_n(word, &old, replacement, true, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED))
            return true;
    }
}
