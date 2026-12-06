#pragma once
#include <stdint.h>

// The bare-board example matches the v6.4.0 measured configuration.
// Set to 0 before integrating ADC/PWM/QuadTimer workloads; this is not a
// substitute for stopping DMA and preparing peripherals for clock changes.
#ifndef TSL_GATE_UNUSED
#define TSL_GATE_UNUSED 1
#endif
#if TSL_GATE_UNUSED != 0 && TSL_GATE_UNUSED != 1
#error "TSL_GATE_UNUSED must be 0 or 1"
#endif

namespace SampleConfig {
constexpr uint32_t RUN_CPU = 600000000u;   // Select 600 MHz in Arduino IDE.
constexpr uint32_t RUN_BUS = 150000000u;
constexpr uint32_t SLEEP_CPU = 24000000u;  // Core routine manages DCDC target.
constexpr uint32_t IDLE_MS = 5000u;       // Continuous HIGH interval before STOP.
constexpr uint8_t WAKE = 2;               // Fixed GPIO_EMC_04 / GPIO4_IO04.
constexpr uint8_t WFI_MARK = 3;           // PPK2 D0: WFI boundary.
constexpr uint8_t CALL = 4;               // PPK2 D4: sleep + restore call.
constexpr uint8_t RETURN = 7;             // PPK2 D5: application active.
constexpr uint8_t TELEMETRY = 9;          // PPK2 D7: boot/wake/fault marker.
constexpr uint32_t BOOT_PULSE_MS = TSL_GATE_UNUSED ? 300u : 400u;
constexpr uint32_t WAKE_PULSE_MS = 100u;
}
