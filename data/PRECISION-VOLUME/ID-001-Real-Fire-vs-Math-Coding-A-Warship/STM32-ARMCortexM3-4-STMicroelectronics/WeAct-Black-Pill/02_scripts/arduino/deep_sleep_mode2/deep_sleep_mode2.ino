/*
  TrueSpec Lab: STM32F411 (WeAct Black Pill) Deep Sleep & External Wakeup Test
  Uses STM32LowPower DEEP_SLEEP_MODE (Stop mode). Wakes via RTC Timer OR Digital Pin.
  Requires: STM32duino core + STM32LowPower library (which pulls in STM32RTC).
*/

#include <Arduino.h>
#include <STM32LowPower.h>

#define TIME_TO_SLEEP  10UL      // Sleep interval in seconds (10s)
#define WAKEUP_PIN     PB13      // Any EXTI-capable GPIO pin (e.g., PB13, PA1, PA2; avoid PA0 if using WKUP hardware)

enum WakeupSource : uint8_t {
  WAKE_BOOT_OR_RESET = 0,
  WAKE_TIMER,
  WAKE_EXT_PIN
};

volatile uint8_t lastWakeSource = WAKE_BOOT_OR_RESET;
volatile bool pinWokeFlag = false;
uint32_t wakeCount = 0;          // Retained in SRAM across DEEP_SLEEP_MODE (Stop mode)

void extPinWakeupCallback() {
  // Keep ISRs minimal: avoid Serial or heavy logic inside callbacks
  pinWokeFlag = true;
  lastWakeSource = WAKE_EXT_PIN;
}

void timerWakeupCallback() {
  if (!pinWokeFlag) {
    lastWakeSource = WAKE_TIMER;
  }
}

void print_wakeup_reason() {
  Serial.print("Wakeup cause: ");
  switch (lastWakeSource) {
    case WAKE_EXT_PIN:
      Serial.println("External EXTI interrupt (Digital Pin fell LOW)");
      break;
    case WAKE_TIMER:
      Serial.println("RTC Timer expired (10s interval)");
      break;
    case WAKE_BOOT_OR_RESET:
    default:
      Serial.println("First boot or hardware/software reset");
      break;
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000); // Allow USB CDC / UART serial to initialize

  // Configure external active-low input with internal pull-up
  // Wire a pushbutton between WAKEUP_PIN and GND.
  pinMode(WAKEUP_PIN, INPUT_PULLUP);

  LowPower.begin();
  LowPower.attachInterruptWakeup(WAKEUP_PIN, extPinWakeupCallback, FALLING, DEEP_SLEEP_MODE);
  // Optional explicit RTC callback registration if you want a dedicated timer callback:
  // LowPower.enableWakeupFrom(&STM32RTC::getInstance(), timerWakeupCallback, nullptr);
}

void loop() {
  wakeCount++;
  pinWokeFlag = false;

  Serial.println("\n--- TrueSpec Lab: Deep Sleep Forensic Log (STM32F411) ---");
  Serial.println("Cycle / Wake number: " + String(wakeCount));
  print_wakeup_reason();

  // --- ACTIVE-LOW HOLD LOGIC ---
  // If the pin is currently held LOW, stay active and prevent entering deep sleep.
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

  // Default to timer wakeup unless extPinWakeupCallback() sets pinWokeFlag
  lastWakeSource = WAKE_TIMER;

  // Enters low-power mode for TIME_TO_SLEEP seconds or until WAKEUP_PIN triggers
  LowPower.deepSleep();

  // Execution resumes here upon waking from DEEP_SLEEP_MODE
  delay(50); // Brief settle time for clocks/USB CDC after waking
}