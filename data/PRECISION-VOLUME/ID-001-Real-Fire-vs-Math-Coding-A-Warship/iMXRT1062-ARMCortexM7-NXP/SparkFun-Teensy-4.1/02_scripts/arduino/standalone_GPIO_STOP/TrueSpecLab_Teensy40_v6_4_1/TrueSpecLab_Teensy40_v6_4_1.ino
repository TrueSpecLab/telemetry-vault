/* TrueSpec Lab — v6.4.1 standalone GPIO-only STOP example
 * Board: Teensy 4.0 (i.MX RT1062), Teensyduino CPU speed 600 MHz.
 * No Snooze library, patch scripts or modifications to the Teensyduino core.
 * Keep every file in this sketch folder together.
 *
 * Connect a normally-open button from pin 2 to GND. LOW keeps the application
 * awake. After five seconds HIGH, enter retention STOP at a reduced clock;
 * the next falling edge wakes the processor. No programmed timer timeout.
 * Marker pins are optional instrumentation; see README for wiring and safety.
 */
#include <Arduino.h>
#include "SampleConfig.h"
#include "IdlePolicy.h"
#include "ApplicationHooks.h"
#include "LowPowerController.h"

using namespace SampleConfig;
static IdlePolicy idle;
static bool ready = false;
static bool proofActive = false;
static uint32_t proofStart = 0;
static uint32_t proofWidth = 0;

// Nonblocking proof pulse: boot is 300/400 ms, successful wake is 100 ms.
// D7 does not measure frequency; it confirms the controller guards passed.
static void startProof(uint32_t width) {
    proofStart = millis();
    proofWidth = width;
    proofActive = true;
    digitalWriteFast(TELEMETRY, HIGH);
}

static void serviceProof(uint32_t now) {
    if (proofActive && uint32_t(now - proofStart) >= proofWidth) {
        digitalWriteFast(TELEMETRY, LOW);
        proofActive = false;
    }
}

void setup() {
    if (!LowPower::begin()) return; // Warm-reset or configuration fault lockout.
    applicationBegin();
    idle.begin(millis());
    ready = true;
    digitalWriteFast(RETURN, HIGH);
    startProof(BOOT_PULSE_MS);
}

void loop() {
    if (!ready) {
        delay(10); // No automatic re-arm after a fault; cold power cycle to retry.
        return;
    }

    uint32_t now = millis();
    serviceProof(now);
    bool low = digitalReadFast(WAKE) == LOW;
    idle.observe(now, low); // Observe the button before and after each app tick.
    applicationTick(low);
    now = millis();
    low = digitalReadFast(WAKE) == LOW;
    if (!idle.observe(now, low) || proofActive) return;

    // A hook can veto sleep (e.g. data transfer in progress). Restart the idle
    // timer rather than repeatedly calling an unsuccessful preparation hook.
    if (!applicationBeforeSleep()) {
        idle.begin(millis());
        return;
    }
    if (digitalReadFast(WAKE) == LOW) {
        applicationAfterWake(false); // Undo a preparation cancelled by a press.
        idle.begin(millis());
        return;
    }

    digitalWriteFast(RETURN, LOW);
    const bool woke = LowPower::sleepOnce(); // Blocks in STOP until GPIO wake.
    applicationAfterWake(woke);
    // millis() does not include STOP duration. Start a new awake idle interval.
    idle.begin(millis());
    digitalWriteFast(RETURN, HIGH);
    if (woke) startProof(WAKE_PULSE_MS);
}
