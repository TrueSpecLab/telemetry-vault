/* TrueSpec Lab v6.4.1 — sketch-local clock and sleep controller.
 * Port of the hardware-tested v6.4.0 application controller. The underlying
 * STOP sequence lives in RetentionStop.cpp; no library files are patched.
 * Do not enable the clock-gating option with active ADC/PWM/QuadTimer/DMA users.
 */
#include <Arduino.h>
#include <imxrt.h>
#include "SampleConfig.h"
#include "LowPowerController.h"
#include "RetentionStop.h"
#include "StopDiagnostics.h"
#if !defined(__IMXRT1062__) || !defined(ARDUINO_TEENSY41)
#error "Select Teensy 4.1"
#endif
// Versioned fault packets; success markers deliberately retain the v6.4.0 format.
static constexpr uint32_t ID = 0x54536410u | TSL_GATE_UNUSED;
static constexpr uint32_t MAGIC = 0x64100000u;
using namespace SampleConfig;
// Entry readbacks and DCDC target codes: active, pre-WFI and restored.
static uint32_t gateProof = 0, voltageProof = 0;
// CCGR two-bit field masks: only ADC, PWM and QuadTimer.
static constexpr uint32_t MASK1 = CCM_CCGR1_ADC1(3)|CCM_CCGR1_ADC2(3);
static constexpr uint32_t MASK4 = CCM_CCGR4_PWM1(3)|CCM_CCGR4_PWM2(3)|CCM_CCGR4_PWM3(3)|CCM_CCGR4_PWM4(3);
static constexpr uint32_t MASK6 = CCM_CCGR6_QTIMER1(3)|CCM_CCGR6_QTIMER2(3)|CCM_CCGR6_QTIMER3(3)|CCM_CCGR6_QTIMER4(3);
static_assert(MASK1==0x00030300u && MASK4==0x00ff0000u && MASK6==0xfc030000u,"Unexpected CCGR layout");
static_assert(!(MASK4 & (CCM_CCGR4_IOMUXC(3)|CCM_CCGR4_IOMUXC_GPR(3))) && !(MASK6 & (CCM_CCGR6_DCDC(3)|CCM_CCGR6_ANADIG(3)|CCM_CCGR6_FLEXSPI(3)|CCM_CCGR6_USBOH3(3))),"Critical gate overlap");
static uint32_t gate1Before,gate4Before,gate6Before;

extern "C" uint32_t set_arm_clock(uint32_t frequency);
// Journal uses the low eight bits of the cycle number; wraps intentionally.
static volatile uint32_t cycle = 0;
static uint32_t savedGate5,savedGate6,savedCgpr,savedImr4;
static constexpr uint32_t Z_DIS = 1u << 24; // SNVS low-power zeroisation disable
static volatile uint32_t bootReset,bootStage,bootInv,bootAux,bootAuxInv;
static volatile uint32_t journalError, preClpcr, preScr;
static volatile uint32_t savedCpu, savedBus, savedSrsr;
static uint32_t savedRoot, savedMux, savedArmDiv, savedArmPLL, savedDcdc, savedTick;
static volatile uint32_t clockMatch;
static volatile int32_t observedWake=-1;
static bool hasSlept = false;
// The stock core calls its weak startup hook after RAM initialisation.
// Capture reset cause and retained scratch before setup changes the journal.
static void captureBoot() {
    bootReset = SRC_SRSR;
    bootStage = SNVS_LPGPR2;
    bootInv = SNVS_LPGPR3;
    bootAux = SNVS_LPGPR0;
    bootAuxInv = SNVS_LPGPR1;
}
extern "C" void startup_middle_hook(void) { captureBoot(); }

// Complete peripheral writes before changing power or interrupt state.
static FASTRUN void barrier() {
    asm volatile("dsb\n\tisb" ::: "memory");
}
static FASTRUN bool gatesOK() {
    const uint32_t g = CCM_CCGR5;
    return (g & (3u << 28)) && (g & (3u << 30));
}
FASTRUN void StopDiagnostics::mark(uint32_t stage) {
    // D0 falls immediately on WFI return, before writing the retained journal.
    if (stage == 0x78) digitalWriteFast(WFI_MARK, LOW);
    if (gatesOK()) {
        const uint32_t word = MAGIC | ((cycle & 255u) << 12)
                            | (TSL_GATE_UNUSED << 8) | (stage & 255u);
        SNVS_LPGPR2 = word;
        SNVS_LPGPR3 = ~word;
        barrier();
        if (SNVS_LPGPR2 != word || SNVS_LPGPR3 != ~word) journalError = 1;
    } else {
        journalError = 1;
    }
    // D0 rises at the last entry checkpoint. It measures the WFI boundary,
    // not the actual internal SoC power-state transition.
    if (stage == 0x70) digitalWriteFast(WFI_MARK, HIGH);
}

// Read back the selected settings at the local driver's pre-WFI boundary.
FASTRUN void StopDiagnostics::captureEntry(uint32_t clpcr, uint32_t scr) {
    preClpcr = clpcr;
    preScr = scr;
    gateProof = 1u | ((CCM_CCGR1 & MASK1) == 0u ? 2u : 0u)
                   | ((CCM_CCGR4 & MASK4) == 0u ? 4u : 0u)
                   | ((CCM_CCGR6 & MASK6) == 0u ? 8u : 0u);
    voltageProof |= (DCDC_REG3 & DCDC_REG3_TRG_MASK) << 8;
    if (TSL_GATE_UNUSED && gateProof != 15u) fail(0xD9);
    const uint32_t target = (voltageProof >> 8) & 255u;
    if (!target || target > (voltageProof & 255u)) fail(0xD7);
}

static FASTRUN bool auxWrite(uint32_t word) {
    if (!gatesOK()) return false;
    SNVS_LPGPR0 = word;
    SNVS_LPGPR1 = ~word;
    barrier();
    return SNVS_LPGPR0 == word && SNVS_LPGPR1 == ~word;
}

// A failed hardware invariant is not a successful wake. Record the stage,
// reset and let begin() refuse to re-arm on a warm reset.
FASTRUN void StopDiagnostics::fail(uint32_t s) {
    __disable_irq();
    mark(s);
    barrier();
    SCB_AIRCR = 0x05FA0004u; // VECTKEY + SYSRESETREQ
    barrier();
    for (;;) asm volatile("nop");
}
// The validated path retains the crystal and automatic DCDC clock switching.
// A missing regulator gate or changed clock root is a reason to refuse sleep.
static bool clockOK() {
    return (XTALOSC24M_LOWPWR_CTRL & 17u) == 1u
        && !(CCM_CBCDR & CCM_CBCDR_PERIPH_CLK_SEL)
        && !(CCM_ANALOG_MISC0 & CCM_ANALOG_MISC0_XTAL_24M_PWD)
        && (CCM_CCGR6 & CCM_CCGR6_DCDC(3)) == CCM_CCGR6_DCDC(3)
        && (DCDC_REG0 & DCDC_REG0_STS_DC_OK)
        && !(DCDC_REG0 & (DCDC_REG0_DISABLE_AUTO_CLK_SWITCH | DCDC_REG0_PWD_OSC_INT));
}

// Pack the selected clock/voltage status into the retained fault journal.
// This is register evidence, not an independent frequency measurement.
static FASTRUN void saveClockSnapshot(uint32_t phase){
  if((CCM_CCGR6&CCM_CCGR6_DCDC(3))!=CCM_CCGR6_DCDC(3))StopDiagnostics::fail(0xE8);
  uint32_t root=CCM_CBCDR,arm=CCM_CACRR,pll=CCM_ANALOG_PLL_ARM,dc=DCDC_REG0;
  uint32_t w=6u|((phase&7u)<<3)|((arm&7u)<<6)|(((root>>10)&7u)<<9)|(((root>>8)&3u)<<12)
    |(uint32_t(!!(root&CCM_CBCDR_PERIPH_CLK_SEL))<<14)
    |(uint32_t(!!(pll&CCM_ANALOG_PLL_ARM_LOCK))<<15)
    |(uint32_t(!!(pll&CCM_ANALOG_PLL_ARM_BYPASS))<<16)
    |(uint32_t(!!(pll&CCM_ANALOG_PLL_ARM_POWERDOWN))<<17)
    |(uint32_t(!!(dc&DCDC_REG0_STS_DC_OK))<<18)
    |(uint32_t(!!(XTALOSC24M_LOWPWR_CTRL&16u))<<19)
    |(uint32_t(!!(CCM_ANALOG_MISC0&CCM_ANALOG_MISC0_XTAL_24M_PWD))<<20)
    |(uint32_t(!!CCM_CDHIPR)<<21)|(uint32_t(!!(SYST_CSR&SYST_CSR_TICKINT))<<22)
    |(uint32_t(observedWake==36)<<23)|(uint32_t(!!(PMU_MISC1&(1u<<27)))<<24)
    |(uint32_t(!!(dc&DCDC_REG0_DISABLE_AUTO_CLK_SWITCH))<<25)
    |(uint32_t(!!(dc&DCDC_REG0_PWD_OSC_INT))<<26)
    |(uint32_t(!!(dc&DCDC_REG0_PWD_CMP_OFFSET))<<27)
    |((clockMatch&1u)<<29)
    |(XTALOSC24M_OSC_CONFIG2&0x80000000u);
  if(!auxWrite(w))StopDiagnostics::fail(0x65);
}
// The stock core can start with WAIT selected (LPM=1); after our STOP
// routine returns, RUN (LPM=0) is mandatory. Never accept STOP on entry.
static constexpr bool lpmOK(uint32_t lpm, bool firstEntry){
  return lpm==0u || (firstEntry && lpm==1u);
}
static_assert(lpmOK(0u,true) && lpmOK(1u,true) && !lpmOK(2u,true) && !lpmOK(3u,true), "cold entry LPM policy");
static_assert(lpmOK(0u,false) && !lpmOK(1u,false) && !lpmOK(2u,false) && !lpmOK(3u,false), "restoration LPM policy");
// Check selected active clock roots, PLL, rail readiness, SysTick and reset status.
// Unselected clock mux paths may legitimately change in set_arm_clock().
static bool restored(bool firstEntry=false){
  if((CCM_CCGR6&CCM_CCGR6_DCDC(3))!=CCM_CCGR6_DCDC(3))return false;
  const uint32_t rootMask=CCM_CBCDR_PERIPH_CLK_SEL|CCM_CBCDR_AHB_PODF_MASK|CCM_CBCDR_IPG_PODF_MASK;
  const uint32_t pllMask=CCM_ANALOG_PLL_ARM_LOCK|CCM_ANALOG_PLL_ARM_ENABLE|CCM_ANALOG_PLL_ARM_BYPASS|CCM_ANALOG_PLL_ARM_POWERDOWN|CCM_ANALOG_PLL_ARM_DIV_SELECT_MASK;
  return (CCM_CBCDR&rootMask)==savedRoot && (CCM_CBCMR&CCM_CBCMR_PRE_PERIPH_CLK_SEL_MASK)==savedMux && (CCM_CACRR&7u)==savedArmDiv && (CCM_ANALOG_PLL_ARM&pllMask)==savedArmPLL
    && (DCDC_REG3&DCDC_REG3_TRG_MASK)==savedDcdc && (DCDC_REG0&DCDC_REG0_STS_DC_OK) && !CCM_CDHIPR
    && F_CPU_ACTUAL==savedCpu && F_BUS_ACTUAL==savedBus && SRC_SRSR==savedSrsr
    && !(XTALOSC24M_LOWPWR_CTRL&16u) && !(CCM_ANALOG_MISC0&CCM_ANALOG_MISC0_XTAL_24M_PWD)
    && !(SCB_SCR&SCB_SCR_SLEEPDEEP) && lpmOK(CCM_CLPCR&3u,firstEntry) && (SYST_CSR&7u)==savedTick
    && CCM_CCGR5==savedGate5 && CCM_CCGR6==savedGate6

    && !(DCDC_REG0&(DCDC_REG0_DISABLE_AUTO_CLK_SWITCH|DCDC_REG0_PWD_OSC_INT))
    && (TEMPMON_TEMPSENSE0&3u)==2u && !(PMU_MISC1&(1u<<27));
}
// Fault-only diagnostic transport: 16 words, LSB first, checksummed.
// Successful cycles use short D7 pulses in the sketch, not this slow transport.
static void report(uint32_t event, int32_t wake, uint32_t stage, uint32_t inv,
                   uint32_t aux, uint32_t auxinv) {
    uint32_t words[] = {
        0x6410B001u, ID, event, bootReset, SRC_SRSR, stage, inv, aux, auxinv,
        uint32_t(wake), TEMPMON_TEMPSENSE0, TEMPMON_TEMPSENSE2,
        F_CPU_ACTUAL, F_BUS_ACTUAL, (journalError ? 1u : 0u), 0
    };
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < 15; ++i) hash = (hash ^ words[i]) * 16777619u;
    words[15] = hash;
    // 200 ms preamble, 60 ms gap. Each 20 ms bit slot encodes a zero with
    // a 5 ms high pulse, or a one with a 15 ms high pulse.
    delay(350);
    digitalWriteFast(TELEMETRY, HIGH);
    delay(200);
    digitalWriteFast(TELEMETRY, LOW);
    delay(60);
    for (uint32_t word : words) {
        for (unsigned bit = 0; bit < 32; ++bit) {
            const unsigned highMs = (word & (1u << bit)) ? 15u : 5u;
            digitalWriteFast(TELEMETRY, HIGH);
            delay(highMs);
            digitalWriteFast(TELEMETRY, LOW);
            delay(20u - highMs);
        }
    }
}

// Save active clock state per attempt, not once for the lifetime of the app.
static void saveBaseline() {
    savedCpu = F_CPU_ACTUAL;
    savedBus = F_BUS_ACTUAL;
    savedSrsr = SRC_SRSR;
    if (savedCpu != RUN_CPU || savedBus != RUN_BUS) StopDiagnostics::fail(0xD7);
    savedRoot = CCM_CBCDR & (CCM_CBCDR_PERIPH_CLK_SEL | CCM_CBCDR_AHB_PODF_MASK | CCM_CBCDR_IPG_PODF_MASK);
    savedMux = CCM_CBCMR & CCM_CBCMR_PRE_PERIPH_CLK_SEL_MASK;
    savedArmDiv = CCM_CACRR & 7u;
    savedArmPLL = CCM_ANALOG_PLL_ARM & (CCM_ANALOG_PLL_ARM_LOCK | CCM_ANALOG_PLL_ARM_ENABLE |
                  CCM_ANALOG_PLL_ARM_BYPASS | CCM_ANALOG_PLL_ARM_POWERDOWN | CCM_ANALOG_PLL_ARM_DIV_SELECT_MASK);
    savedDcdc = DCDC_REG3 & DCDC_REG3_TRG_MASK;
    savedTick = SYST_CSR & 7u;
    savedGate5 = CCM_CCGR5;
    savedGate6 = CCM_CCGR6;
    savedCgpr = CCM_CGPR;
    savedImr4 = GPC_IMR4;
}

// Returns true only for verified GPIO wake. False = pin became low before
// the STOP driver was invoked. Any fault after entry uses the journal/reset.
bool LowPower::sleepOnce() {
    saveBaseline();
    ++cycle;
    observedWake = -1;
    clockMatch = 0;
    preClpcr = 0;
    preScr = 0;
    gateProof = 0;
    if (!clockOK() || !restored(!hasSlept)) StopDiagnostics::fail(0xE9);
    StopDiagnostics::mark(0x05);
    if (journalError) StopDiagnostics::fail(0x65);
    digitalWriteFast(CALL, HIGH);
    barrier();

    // Phase 1: reduce CPU frequency through the stock core routine. It owns
    // the voltage/frequency sequencing; do not write regulator targets here.
    StopDiagnostics::mark(0xD7);
    voltageProof = savedDcdc & 0xFFu;
    if (set_arm_clock(SLEEP_CPU) != SLEEP_CPU || !clockOK() ||
        F_CPU_ACTUAL != SLEEP_CPU || F_BUS_ACTUAL != SLEEP_CPU) StopDiagnostics::fail(0xD7);

    // Phase 2: gate only the selected, unused peripherals. Snapshot the
    // post-clock-transition registers, not the pre-transition values.
    gate1Before = CCM_CCGR1;
    gate4Before = CCM_CCGR4;
    gate6Before = CCM_CCGR6;
    if (TSL_GATE_UNUSED) {
        __disable_irq();
        // Reject IRQ owners; this cannot detect polling or DMA-only users.
        const unsigned irqs[] = {IRQ_ADC1, IRQ_ADC2, IRQ_ADC_ETC0, IRQ_ADC_ETC1,
            IRQ_ADC_ETC2, IRQ_ADC_ETC_ERR, IRQ_QTIMER1, IRQ_QTIMER2, IRQ_QTIMER3, IRQ_QTIMER4};
        for (unsigned irq : irqs)
            if (NVIC_IS_ENABLED(irq) || NVIC_IS_PENDING(irq)) StopDiagnostics::fail(0xDB);
        for (unsigned irq = IRQ_FLEXPWM1_0; irq <= IRQ_FLEXPWM1_FAULT; ++irq)
            if (NVIC_IS_ENABLED(irq) || NVIC_IS_PENDING(irq)) StopDiagnostics::fail(0xDB);
        for (unsigned irq = IRQ_FLEXPWM2_0; irq <= IRQ_FLEXPWM4_FAULT; ++irq)
            if (NVIC_IS_ENABLED(irq) || NVIC_IS_PENDING(irq)) StopDiagnostics::fail(0xDB);
        CCM_CCGR1 = gate1Before & ~MASK1;
        CCM_CCGR4 = gate4Before & ~MASK4;
        CCM_CCGR6 = gate6Before & ~MASK6;
        barrier();
        if (CCM_CCGR1 != (gate1Before & ~MASK1) || CCM_CCGR4 != (gate4Before & ~MASK4) ||
            CCM_CCGR6 != (gate6Before & ~MASK6)) StopDiagnostics::fail(0xD9);
        __enable_irq();
    }

    // Phase 3: enter STOP, or cancel if the button became LOW during setup.
    // The local driver retains its D3 guard for a press racing the final
    // pre-WFI check. It can reset and lock out in this narrow race.
    const bool entered = digitalReadFast(WAKE) != LOW;
    const int wake = entered ? RetentionStop::enter() : -1;

    // Phase 4: restore the selected gate fields before restoring CPU speed.
    // The same path is used when the attempt was cancelled before STOP.
    __disable_irq();
    if (TSL_GATE_UNUSED) {
        CCM_CCGR1 = (CCM_CCGR1 & ~MASK1) | (gate1Before & MASK1);
        CCM_CCGR4 = (CCM_CCGR4 & ~MASK4) | (gate4Before & MASK4);
        CCM_CCGR6 = (CCM_CCGR6 & ~MASK6) | (gate6Before & MASK6);
    }
    barrier();
    if (CCM_CCGR1 != gate1Before || CCM_CCGR4 != gate4Before ||
        CCM_CCGR6 != gate6Before) StopDiagnostics::fail(0xDA);
    gateProof |= 16u;
    __enable_irq();

    // Phase 5: restore 600 MHz and verify the selected RUN invariants.
    StopDiagnostics::mark(0xD8);
    if (set_arm_clock(savedCpu) != savedCpu) StopDiagnostics::fail(0xD8);
    voltageProof |= (DCDC_REG3 & DCDC_REG3_TRG_MASK) << 16;
    observedWake = wake;
    clockMatch = restored(!hasSlept && !entered);
    if (!clockMatch || CCM_CGPR != savedCgpr || GPC_IMR4 != savedImr4) StopDiagnostics::fail(0xEC);
    if (entered && (wake != 2 || (preClpcr & 3u) != 2u || !(preScr & 4u) ||
        (gateProof & 17u) != 17u || (TSL_GATE_UNUSED && gateProof != 31u))) StopDiagnostics::fail(0xF6);
    if ((voltageProof & 255u) != ((voltageProof >> 16) & 255u)) StopDiagnostics::fail(0xD8);
    if (entered) hasSlept = true;
    saveClockSnapshot(5); // No separate SysTick benchmark in this build.
    StopDiagnostics::mark(entered ? 0xF2 : 0x06);
    if (journalError) StopDiagnostics::fail(0x65);
    digitalWriteFast(WFI_MARK, LOW);
    digitalWriteFast(CALL, LOW);
    return entered;
}

// Initialise the markers and active-low button. No Snooze version check:
// the STOP driver is compiled as a normal source file alongside this sketch.
bool LowPower::begin() {
    const uint8_t outputs[] = {WFI_MARK, CALL, RETURN, TELEMETRY};
    for (uint8_t pin : outputs) {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
    }
    pinMode(WAKE, INPUT_PULLUP);
    if (!gatesOK()) {
        report(3, -1, bootStage, bootInv, bootAux, bootAuxInv);
        return false;
    }
    // Cold power-on is the supported start path. Do not retry a failed sleep
    // automatically after a software/watchdog reset, which could create a loop.
    if (bootReset != 1u || SRC_SRSR != 1u) {
        report(1, -1, bootStage, bootInv, bootAux, bootAuxInv);
        return false;
    }
    // Disable SNVS zeroisation for the retained diagnostic words, as in v6.4.0.
    // This sample owns LPGPR0..3 and is not for security-sensitive workloads.
    SNVS_LPCR |= Z_DIS;
    barrier();
    StopDiagnostics::mark(0x00);
    if (journalError || !(SNVS_LPCR & Z_DIS) || !auxWrite(0u))
        StopDiagnostics::fail(0x65);
    return true;
}
