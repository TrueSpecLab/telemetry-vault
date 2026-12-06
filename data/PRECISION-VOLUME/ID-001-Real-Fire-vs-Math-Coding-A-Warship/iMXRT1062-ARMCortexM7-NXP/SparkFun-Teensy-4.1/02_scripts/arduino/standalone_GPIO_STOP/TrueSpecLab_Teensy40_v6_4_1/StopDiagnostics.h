#pragma once
#include <stdint.h>

// Internal interface between the STOP driver and the application controller.
// These are ordinary sketch-local C++ functions, not custom core/HAL symbols.
namespace StopDiagnostics {
void mark(uint32_t stage);
void captureEntry(uint32_t clpcr, uint32_t scr);
[[noreturn]] void fail(uint32_t stage);
}
