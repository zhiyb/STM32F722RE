// ARMv6-M (Cortex-M0) has no load/store-exclusive instructions, so clang
// emits calls to __atomic_* helpers that compiler_rt does not provide. The
// firmware is single-threaded (polled; only SysTick), so plain accesses are
// the correct implementation here.
#include <stdint.h>

uint8_t __atomic_load_1(const volatile void *p, int m) { (void)m; return *(const volatile uint8_t *)p; }
uint16_t __atomic_load_2(const volatile void *p, int m) { (void)m; return *(const volatile uint16_t *)p; }
uint32_t __atomic_load_4(const volatile void *p, int m) { (void)m; return *(const volatile uint32_t *)p; }

void __atomic_store_1(volatile void *p, uint8_t v, int m) { (void)m; *(volatile uint8_t *)p = v; }
void __atomic_store_2(volatile void *p, uint16_t v, int m) { (void)m; *(volatile uint16_t *)p = v; }
void __atomic_store_4(volatile void *p, uint32_t v, int m) { (void)m; *(volatile uint32_t *)p = v; }

uint8_t __atomic_fetch_add_1(volatile void *p, uint8_t v, int m) { uint8_t o = *(volatile uint8_t *)p; *(volatile uint8_t *)p = o + v; return o; }
uint16_t __atomic_fetch_add_2(volatile void *p, uint16_t v, int m) { uint16_t o = *(volatile uint16_t *)p; *(volatile uint16_t *)p = o + v; return o; }
uint32_t __atomic_fetch_add_4(volatile void *p, uint32_t v, int m) { uint32_t o = *(volatile uint32_t *)p; *(volatile uint32_t *)p = o + v; return o; }

uint32_t __atomic_add_fetch_4(volatile void *p, uint32_t v, int m) { *(volatile uint32_t *)p += v; return *(volatile uint32_t *)p; }
