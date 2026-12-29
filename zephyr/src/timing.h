#pragma once
#include <zephyr/kernel.h>

// Cycle counter for short times (it wraps after a minute), milliseconds for long ones.
inline uint32_t cycles() { return k_cycle_get_32(); }
inline uint32_t usSince(uint32_t start) {
  return (k_cycle_get_32() - start) / (CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC / 1000000);
}
inline uint32_t millis() { return k_uptime_get_32(); }
