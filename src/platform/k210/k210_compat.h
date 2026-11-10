// Force-included in every file of the K210 build (-include in k210.ini),
// before the Maixduino core's headers. The build doesn't track a forced
// include: after changing this file, clean the build (pio run -t clean).
//
// sleep.h: the core's wiring.h includes "sleep.h" meaning the Kendryte SDK's,
// but finds Meshtastic's src/sleep.h first (-Isrc). While K210_SDK_SLEEP_H is
// defined, src/sleep.h stands in for the SDK's: always in C files (the core,
// the SDK), and in C++ files while Arduino.h is first included, here.
//
// pgm_read_dword: see below.
//
// min/max: the core's wiring_constants.h defines min() and max() as macros, which
// break the C++ standard library (std::numeric_limits<T>::max(),
// std::min(a, b, comp)...). It only defines them if they aren't defined yet,
// so define each as its own name and use the std:: versions instead, as the
// ESP32 core does. The core's unguarded abs() and round() macros are undone
// in architecture.h.
#pragma once

#ifndef __cplusplus
#define K210_SDK_SLEEP_H
#else
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

// This toolchain's libstdc++ was built without its C99 support
// (_GLIBCXX_USE_C99_*): std:: lacks the C99 functions newlib provides.
// Bring in the ones Meshtastic uses.
namespace std
{
using ::llround;
using ::lround;
using ::round;
using ::snprintf;
using ::trunc;
using ::vsnprintf;
} // namespace std

#define min min
#define max max
using std::max;
using std::min;

#define K210_SDK_SLEEP_H
#include <Arduino.h>
#undef K210_SDK_SLEEP_H

// The core's avr/pgmspace.h reads a dword as an unsigned long, 64 bits on the
// K210: twice the width, and a misaligned load (a crash, see k210.ini) from a
// 4-byte aligned address. Crypto's Curve25519 reads its limbs this way.
#undef pgm_read_dword
#undef pgm_read_dword_near
#undef pgm_read_dword_far
#define pgm_read_dword(addr) (*(const uint32_t *)(addr))
#define pgm_read_dword_near(addr) pgm_read_dword(addr)
#define pgm_read_dword_far(addr) pgm_read_dword(addr)
#endif
