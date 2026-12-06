# TrueSpec Lab — Teensy 4.0 GPIO-only STOP example

**Version 6.4.1 · Standalone edition**  
No library patches, no Snooze installation, no custom board package.

## What the sample does

This example ports the TrueSpec Lab v6.4.0 application lifecycle and the v6.3.7 GPIO-only STOP driver into ordinary sketch-local C++ files. It targets the **Teensy 4.0 / i.MX RT1062** specifically. This is a retention STOP demonstration, not hibernate or power-off.

- Pin 2 is an active-LOW input using the internal pull-up.
- While the button is held LOW, the application stays awake at 600 MHz.
- After approximately five seconds of continuously observed HIGH input, the controller requests 24 MHz through the stock core, optionally gates unused ADC/PWM/QuadTimer clocks and enters STOP (`CCM_CLPCR.LPM = 2`, `SLEEPDEEP = 1`, `WFI`).
- The next falling edge on pin 2 wakes the processor. GPIO routing and the selected interrupt/clock settings are restored, followed by 600 MHz operation.
- The application repeats indefinitely by design. There is no programmed timer fallback and no intentional reset after a successful wake.

The original v6.4.0 hardware recording passed three consecutive GPIO wakes, four sleep entries and 4,999–5,000 ms inactivity intervals. At nominal 3.65 V VIN, the average of its four sleep medians was 22.454 mA (pooled sleep mean 22.608 mA). Those measurements are **historical reference values, not v6.4.1 measurements**. The standalone port still needs a clean target build and hardware validation.

## Quick start (Arduino IDE)

1. Install the normal Teensy board support following PJRC's instructions: https://www.pjrc.com/teensy/td_download.html . A standard Teensyduino core is the only Arduino-side dependency. The exact core version used for the earlier hardware tests was not recorded; compatibility across releases is not claimed.
2. Extract this archive. Open `TrueSpecLab_Teensy40_v6_4_1/TrueSpecLab_Teensy40_v6_4_1.ino` directly. Keep all `.cpp` and `.h` files inside that same sketch folder. Do not copy any of these files into installed libraries or board packages. Do not copy `tests/mock_core` into the sketch.
3. Select **Teensy 4.0**, **600 MHz** CPU speed and your normal USB programming option (Serial is suitable for uploading). Compile and upload. No Python, Snooze or patching is needed for firmware operation. Other Teensy models are intentionally unsupported.
4. Wire a normally open momentary push button between pin 2 and GND. No external voltage is needed on pin 2. Disconnect USB, then cold power-cycle the board with the button released. The sample intentionally requires a cold power-on reset to start; a software reset is report-only.
5. The application becomes active (pin 7 HIGH) and requests STOP after five seconds HIGH. Wait for pin 7 to fall, wait another 15–20 seconds and press the button. Pin 7 rises when normal operation resumes. Hold the button, release it and verify another five-second interval before sleep.

The marker outputs are optional measurement connections; no PPK2 is required for basic operation. There is no onboard LED or serial print in the default sample, so observe pin 7 with a logic probe, meter or logic analyzer. USB is disconnected during sleep testing. Do not attach an external voltage to a GPIO pin.

## Power and measurement wiring

Use a suitable regulated supply through VIN, with common ground. The historical laboratory supply was 3.65 V at VIN (near the lower end of the Teensy 4.0 input specification); keep it within the supported range under load, and never apply 3.65 V directly to the 3.3 V rail. Use the board's normal USB power for programming and avoid simultaneously applying external VIN and USB power without the board's documented power isolation. Different supply voltages and peripheral connections will change measured board current.

| PPK2 channel | Teensy pin | Direction / meaning |
|---|---:|---|
| D0 | 3 | Output, HIGH at WFI boundary |
| D1 | 2 | Input, button active LOW |
| D4 | 4 | Output, complete sleep/restore call HIGH |
| D5 | 7 | Output, application active HIGH |
| D7 | 9 | Output, boot/wake confirmation or fault report |

Connect common ground and the correct **3.3 V digital reference** for the measurement equipment. D7 boot signature is 300 ms with optional clock gating enabled, 400 ms with it disabled; each successful wake produces a 100 ms pulse. These are firmware guard-confirmation markers, not direct measurements of oscillator frequency or the internal SoC state.

## Source organisation

| File | Responsibility |
|---|---|
| `TrueSpecLab_Teensy40_v6_4_1.ino` | Readable Arduino setup/loop and lifecycle orchestration |
| `SampleConfig.h` | Frequencies, inactivity interval, fixed wake pin and marker assignments, gating option |
| `IdlePolicy.h` | Testable wraparound-safe inactivity timer |
| `ApplicationHooks.h` | Four extension points for actual application work |
| `LowPowerController.h/.cpp` | Clock/rail sequencing, peripheral gate save/restore, readbacks and retained fault diagnostics |
| `RetentionStop.h/.cpp` | Local RT1062 GPIO4/GPC/NVIC/CLPCR/WFI implementation, executed from ITCM |
| `StopDiagnostics.h` | Internal interface from the local driver to the controller |

The STOP driver is compiled as a standard sketch translation unit. It calls no Snooze symbols. It relies on the stock `Arduino.h`, `imxrt.h`, `set_arm_clock()` and interrupt vector interface. The sketch supplies its own implementation of the core's weak `startup_middle_hook` to capture reset information. That is a supported link-time hook, not a file modification. Do not define another middle hook in this sample without merging the two uses.

## Maintain or integrate

`SampleConfig.h` exposes `IDLE_MS = 5000`, `SLEEP_CPU = 24000000`, `RUN_CPU = 600000000`, the marker pins, and `TSL_GATE_UNUSED`. The driver is deliberately fixed to Teensy pin 2 (`GPIO_EMC_04`, GPIO4_IO04 normal route, GPIO9_IO04 fast route); changing only `WAKE` is not sufficient and the build rejects it. The frequencies and RUN bus guard reflect the tested configuration, so any other setting needs revalidation. The analyzer assumes the default five-second interval and pulse widths; update its limits and test fixtures if changing the timing protocol.

`TSL_GATE_UNUSED = 1` is the default bare-board demonstration. It gates only the selected ADC, FlexPWM and QuadTimer fields. Set `TSL_GATE_UNUSED = 0` before integrating a real application with these peripherals. This only disables the extra clock gating; it does not make arbitrary PWM, ADC, DMA, USB or timer work safe during clock/STOP transitions. The IRQ-owner checks do not detect all peripheral users.

Use the four short callbacks in `ApplicationHooks.h`:

| Hook | Contract |
|---|---|
| `applicationBegin()` | Initialise application state and peripherals after the cold boot check. |
| `applicationTick(bool buttonLow)` | Execute bounded, nonblocking work while awake; keep sampling the button frequently. |
| `applicationBeforeSleep()` | Return true only after quiescing application hardware; return false to defer sleep with application state intact. |
| `applicationAfterWake(bool woke)` | Restore hardware after the normal clock tree returns; false indicates cancellation before low-level entry. |

The sample has no PWM/ADC workload. Suspend outstanding DMA/transfers and restore driver-specific state after a clock change. Use only normal thread context with interrupts enabled. Reserve pins 2/3/4/7/9, GPIO4 lower-half IRQ 86, GPT1 IRQ 100 and SNVS LPGPR0–3. The GPIO ISR is temporary and its vector, priority, pad route and interrupt mask are restored after wake. Do not install competing pin-2/GPIO4/GPT1 interrupt handlers.

The retained STOP sequence includes the ERR050143 workaround (briefly unmask GPR IRQ 41 when selecting LPM, then mask again). The inherited CLPCR bits are deliberately retained from the hardware-tested code, rather than inventing a new configuration. The CPU/MEGA/RAM power-gating request bits stay disabled after wake, by design; RUN CLPCR is normalised to `0x78`. The local driver does not shut down PLLs, manually change regulator targets, or select/calibrate the RC oscillator. Do not generalise this sequence to other SoCs without reviewing their power-control and errata requirements.

## Fault handling and limitations

The sample retains the v6.4.0 diagnostic policy. The controller checks entry, the physical GPIO latch and wake ISR, and selected RUN invariants. It writes complementary stage/auxiliary journal words to SNVS LPGPR0–3. **It also sets SNVS_LPCR.Z_DIS to retain the journal**; the sample is not intended for security-sensitive workloads relying on SNVS zeroisation. Do not combine with other consumers of these scratch registers. A hardware-invariant fault requests a reset, and on a warm reset the sketch sends a D7 report and refuses to re-arm. This is diagnostic lockout, not a general safety mechanism. Power cycle to retry. A late button press racing the final pre-WFI checks still triggers the existing D3 protective reset; avoid this boundary in the initial test. The additional context guard in this port refuses low-level entry if called from an ISR or with interrupt masking already active.

A successful wake does not reset. No timer fallback or watchdog is provided. If wake fails, preserve the trace and remove power. `millis()` does not include STOP duration; the idle policy starts a fresh interval after waking. The current saving is not a guaranteed specification, and long-duration reliability and real application drivers remain untested. The core clock routine itself can wait for hardware handshakes, so a fault lockout cannot be guaranteed in every hang scenario.

Fault frame: 16 words LSB-first, new magic `0x6410B001`, ID `0x54536411` gated / `0x54536410` ungated. The stage word carries `0x64100000 | ((cycle & 255) << 12) | (gate << 8) | stage`. A successful cycle has only marker pulses, so the trace alone cannot authenticate its firmware version; record the sketch version and board settings alongside the log.

| Stage (low byte) | Meaning |
|---|---|
| `0x65` | SNVS journal readback failure |
| `0xD1` | GPIO IRQ ownership, clock gate or invalid entry context |
| `0xD2` | GPIO wake routing/IRQ configuration readback |
| `0xD3` | Button low or pending edge at final pre-WFI guard |
| `0xD4` | GPIO vector/routing/interrupt restoration failure |
| `0xD5` | GPT1 IRQ in use or memory-clock/GPC setting invalid |
| `0xD6` | Non-GPIO wake or ISR did not confirm wake |
| `0xD7` / `0xD8` | Clock/voltage reduction or restoration failure |
| `0xD9` / `0xDA` | Gate entry or restoration failure |
| `0xDB` | Interrupt owner of a selected peripheral |
| `0xE6` | STOP/SLEEPDEEP readback mismatch |
| `0xE8` | DCDC register clock unavailable |
| `0xE9` / `0xEC` | Pre-sleep or restored clock-state invariant failed |
| `0xED` | CPU/MEGA/RAM power-gating request armed |
| `0xEF` | Erratum setup or STOP configuration failure |
| `0xF6` | Final wake/entry verification failure |

## Optional PPK2 validation

Record 90 seconds at 1 kHz, nominal 3.65 V VIN, before cold power-on, button released. After first sleep entry, wait 15–20 seconds, press and hold for at least 3 seconds, release. After the next sleep entry, wait ~5 seconds, press and release; repeat once. Leave the fourth sleep open for at least 5 seconds at capture end. Use `v641_A1.csv` as the filename.

From the extracted package root, with Python 3 installed:

```sh
python tools/analyze_v641.py --allow-isolated-marker-gaps --output-dir decoded v641_A1.csv
```

The analyzer uses standard-library Python only; it checks three correlated GPIO wake edges, five-second return-to-STOP behaviour, held-button active time, at least one completed sleep >=12 seconds, boot/wake proof pulses and the open final sleep. It recognises both the v6.4.0 and v6.4.1 fault-report magic; success markers are unchanged. Any missing/ambiguous relevant marker must be explicitly qualified or rejected. Cancelled sleep attempts are rejected by this prescribed-test analyzer and need manual review. There is no numeric success RTC packet in this sample. Compare the resulting interval medians with the historical v6.4.0 22.454 mA reference, but do not claim identical current until measured.

## Validation and release status

See `TEST_RESULTS.txt`. The actual idle-policy header passed its host C++ assertions. The Python lifecycle/fault/source regression suite passed. Both clock-gating configurations were compiled into Cortex-M7 objects using Clang and **mock** declarations; this checks C++ and ARM instruction syntax but does not check real header compatibility, link placement or hardware. The new analyzer also passed the historical v6.4.0 log. No clean stock Teensyduino toolchain or hardware is available in this environment. A normal target compile/upload and one three-wake recording are the remaining release checks. No previous package, installed library or recording has been changed.

Optional developer tests from the archive root:

```sh
python -m unittest discover -s tests -v
g++ -std=c++11 -Wall -Wextra -pedantic tests/test_idle.cpp -o test_idle
./test_idle
python tests/compile_mock.py
```

The mock headers in `tests/mock_core/` are compile fixtures only; **never use them in a hardware build**.

## References and attribution

- PJRC Teensy 4 core: https://github.com/PaulStoffregen/cores/tree/master/teensy4 (`imxrt.h`, `clockspeed.c`, `startup.c`). The stock core is not bundled.
- Snooze project (historical basis for the low-power entry sequence): https://github.com/duff2013/Snooze . The original library and patch scripts are not bundled or required. See `THIRD_PARTY_NOTICES.txt` for the upstream MIT notice.
- NXP i.MX RT1060 reference manual: https://www.pjrc.com/teensy/IMXRT1060RM_rev3.pdf . Erratum ERR050143: https://www.nxp.com/docs/en/errata/IMXRT1060CE_B.pdf .

Choose a distribution licence for the TrueSpec Lab-authored portions before public publication. This package preserves upstream attribution without choosing a new licence on the owner's behalf.
