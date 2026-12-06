/*
  TrueSpecLab: STM32 Standby Mode
  Targets: STM32F411 BlackPill, KAMOD-BLUEPILL+
  Requires: STM32LowPower Library (from Library Manager)
*/
#include "STM32LowPower.h"

void setup() {
  Serial.begin(115200);
  delay(2000); 

  Serial.println("STM32 Boot Sequence Initiated.");
  
  // Initialize the Low Power library
  LowPower.begin();

  Serial.println("Cutting main regulator. Entering Standby Mode for 10 seconds...");
  Serial.flush();

  // Entering Standby Mode (or Shutdown Mode on newer chips). 
  // Waking from this state acts as a hardware reset.
  // The argument is the RTC wake-up timer in milliseconds.
  LowPower.shutdown(10000); 
  
  // Code execution stops here.
}

void loop() {
  // Empty. Waking up from shutdown/standby re-runs setup().
}
