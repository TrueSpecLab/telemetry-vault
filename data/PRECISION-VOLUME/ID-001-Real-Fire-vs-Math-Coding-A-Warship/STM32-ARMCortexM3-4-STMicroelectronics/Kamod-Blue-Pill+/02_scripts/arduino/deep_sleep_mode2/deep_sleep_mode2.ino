/*
  TrueSpec Lab: STM32F103C8T (Kamod Blue Pill+) Deep Sleep & External Wakeup Test
  Uses STM32LowPower DEEP_SLEEP_MODE (Stop mode). Wakes via RTC Alarm OR EXTI Pin.
  Requires: STM32duino core + STM32LowPower library (which includes STM32RTC).
*/

#include <Arduino.h>
#include <STM32LowPower.h>

#define TIME_TO_SLEEP  10UL      // Sleep interval in seconds (10s)
#define WAKEUP_PIN     PB13      // EXTI-capable GPIO pin (e.g., PB13, PB1, PA1; avoid PA0 if using WKUP)

enum WakeupSource : uint8_t {
  WAKE_BOOT_OR_RESET = 0,
  WAKE_TIMER,
  WAKE_EXT_PIN
};

volatile uint8_t lastWakeSource = WAKE_BOOT_OR_RESET;
volatile bool pinWokeFlag = false;
uint32_t wakeCount = 0;          // Retained in SRAM across Stop mode (DEEP_SLEEP_MODE)

void extPinWakeupCallback() {
  // Keep ISRs minimal: set flags only, no Serial or blocking delays
  pinWokeFlag = true;
  lastWakeSource = WAKE_EXT_PIN;
}

void print_wakeup_reason() {
  Serial.print("Wakeup cause: ");
  switch (lastWakeSource) {
    case WAKE_EXT_PIN:
      Serial.println("External EXTI interrupt (Digital Pin fell LOW)");
      break;
    case WAKE_TIMER:
      Serial.println("RTC Alarm expired (10s interval)");
      break;
    case WAKE_BOOT_OR_RESET:
    default:
      Serial.println("First boot or hardware/software reset");
      break;
  }
}

void setup() {
  Serial.begin(115200);
  delay(1500); // Allow USB CDC / UART serial monitor to connect

  // Active-low button input: wire a pushbutton between WAKEUP_PIN and GND.
  // STM32F1 supports INPUT_PULLUP / INPUT_PULLDOWN / INPUT on standard GPIOs.
  pinMode(WAKEUP_PIN, INPUT_PULLUP);

  LowPower.begin();
  LowPower.attachInterruptWakeup(WAKEUP_PIN, extPinWakeupCallback, FALLING, DEEP_SLEEP_MODE);
}

void loop() {
  wakeCount++;
  pinWokeFlag = false;

  Serial.println("\n--- TrueSpec Lab: Deep Sleep Forensic Log (STM32F103C8T) ---");
  Serial.println("Cycle / Wake number: " + String(wakeCount));
  print_wakeup_reason();

  // --- ACTIVE-LOW HOLD LOGIC ---
  // Stay awake while WAKEUP_PIN is held LOW so you can observe active state.
  if (digitalRead(WAKEUP_PIN) == LOW) {
    Serial.println("Input pin is LOW. Staying active...");
    while (digitalRead(WAKEUP_PIN) == LOW) {
      Serial.print(".");
      delay(500);
    }
    Serial.println("\nInput pin released HIGH. Proceeding to sleep cycle.");
  }

  Serial.println("Entering DEEP_SLEEP_MODE (Stop mode)...");
  Serial.println("Triggers: RTC Timer (" + String(TIME_TO_SLEEP) + "s) OR Pin going LOW.");
  Serial.flush();

  // Default to timer wakeup unless extPinWakeupCallback() fires
  lastWakeSource = WAKE_TIMER;

  // Pass milliseconds so the RTC alarm wakes the MCU after TIME_TO_SLEEP seconds
  // (calling deepSleep() with no arguments waits indefinitely for an external interrupt).
  LowPower.deepSleep(TIME_TO_SLEEP * 1000UL);

  // Execution resumes here after waking from Stop mode
  delay(100); // Allow PLL/system clock and serial link to stabilize after wake
}