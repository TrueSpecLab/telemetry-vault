#pragma once

namespace LowPower {
// Configure the marker pins, check cold boot and initialise the fault journal.
// False means stay awake in lockout; the fault report has already been sent.
bool begin();

// Blocking until GPIO wake, with clock/gate restoration and guard checks.
// True = confirmed GPIO wake; false = button already LOW before local entry.
// On hardware invariant failure the controller journals and requests reset.
// Only call from normal loop context after applicationBeforeSleep succeeds.
bool sleepOnce();
}
