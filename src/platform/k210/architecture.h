#pragma once

#ifndef ARCH_K210 // also set by k210.ini, for files that don't include configuration.h
#define ARCH_K210
#endif

// The Maixduino core defines abs() and round() as macros, which break
// std::abs() and std::round(): use the library functions instead
#ifdef __cplusplus
#undef abs
#undef round
using std::abs;
#endif

//
// defaults for the Kendryte K210 architecture
//

#ifndef HAS_RADIO
#define HAS_RADIO 1
#endif
#ifndef HAS_WIRE
#define HAS_WIRE 1
#endif
#ifndef HAS_SCREEN
#define HAS_SCREEN 1
#endif
#ifndef HAS_BUTTON
#define HAS_BUTTON 1 // also what creates the input broker, for the touch screen
#endif
#ifndef HAS_TELEMETRY
#define HAS_TELEMETRY 1
#endif
#ifndef HAS_SENSOR
#define HAS_SENSOR 1
#endif

//
// set HW_VENDOR
//
#define HW_VENDOR meshtastic_HardwareModel_PRIVATE_HW
