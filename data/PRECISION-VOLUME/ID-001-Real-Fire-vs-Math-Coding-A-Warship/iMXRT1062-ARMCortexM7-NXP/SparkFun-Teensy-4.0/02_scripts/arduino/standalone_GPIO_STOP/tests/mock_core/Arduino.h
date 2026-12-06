#pragma once
// Compile-only declarations. These are NOT Teensyduino headers and must never
// be placed in the Arduino sketch directory or used to build real firmware.
#include <stdint.h>
#define FASTRUN __attribute__((section(".fastrun"), noinline))
constexpr uint8_t LOW=0, HIGH=1, OUTPUT=1, INPUT_PULLUP=2;
void pinMode(uint8_t, uint8_t);
void digitalWrite(uint8_t, uint8_t);
void digitalWriteFast(uint8_t, uint8_t);
uint8_t digitalReadFast(uint8_t);
uint32_t millis();
void delay(uint32_t);
inline void __disable_irq() { asm volatile("cpsid i" ::: "memory"); }
inline void __enable_irq() { asm volatile("cpsie i" ::: "memory"); }
