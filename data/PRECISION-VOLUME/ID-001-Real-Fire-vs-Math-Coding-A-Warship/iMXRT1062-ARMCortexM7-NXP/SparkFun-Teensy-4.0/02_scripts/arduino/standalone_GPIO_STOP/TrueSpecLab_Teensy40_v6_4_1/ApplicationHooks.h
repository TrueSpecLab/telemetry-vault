#pragma once

// Add application behaviour here. The sample intentionally has no PWM/ADC
// workload. Keep callbacks short and nonblocking. Reserve pins 2,3,4,7,9,
// GPIO4 low-half IRQ, GPT1 IRQ and SNVS LPGPR0..3 for the sleep framework.

inline void applicationBegin() {
    // Initialise your application's outputs, sensors and state.
}

inline void applicationTick(bool buttonLow) {
    // Called repeatedly while the processor is awake at 600 MHz.
    // buttonLow is true while the active-low trigger is held.
    (void)buttonLow;
}

inline bool applicationBeforeSleep() {
    // Stop peripheral transfers, DMA, timers and PWM safely before changing
    // clocks. Put external hardware into its intended low-power state.
    // Return false to defer sleep; leave the application operational.
    return true;
}

inline void applicationAfterWake(bool woke) {
    // Restore quiesced hardware after the clock controller restores RUN.
    // woke=false means the attempt was cancelled before STOP entry.
    // Reinitialise peripherals if they depend on changed clock rates.
    (void)woke;
}
