/* TrueSpec Lab v6.4.1 — local RT1062 retention STOP driver.
 * Derived from our v6.3.7 GPIO-only HAL extension, tested in v6.4.0.
 * The low-power erratum sequence was adapted from Snooze; see THIRD_PARTY_NOTICES.
 * Keep in ITCM (FASTRUN). No direct PLL shutdown, RC calibration, or timer wake.
 * Only pin 2 is supported. Requires exclusive ownership of GPIO4 IRQ 86.
 */
#include <Arduino.h>
#include <imxrt.h>
#include "RetentionStop.h"
#include "SampleConfig.h"
#include "StopDiagnostics.h"

namespace {
// Pin 2 = GPIO_EMC_04. Normal GPIO4 route, not fast GPIO9.
constexpr uint32_t PIN_MASK = 1u << 4;
constexpr uint32_t GPIO_WAKE_MASK = 1u << (IRQ_GPIO4_0_15 - 64);
static_assert(SampleConfig::WAKE == 2, "Wake pad routing is fixed to Teensy pin 2");
constexpr uint32_t GPR_ERRATUM_MASK = 1u << (IRQ_GPR_IRQ - 32);
constexpr uint32_t GPT1_WAKE_MASK = 1u << (IRQ_GPT1 - 96);
// Keep the tested CLPCR value. The named fields account for 0x08280000;
// 0x1C is inherited from the earlier Snooze-based configuration, not a
// recommended generic setting for other RT106x designs.
constexpr uint32_t STOP_HANDSHAKE_FLAGS = CCM_CLPCR_MASK_L2CC_IDLE |
    CCM_CLPCR_BYPASS_LPM_HS0 | CCM_CLPCR_BYPASS_LPM_HS1;
static_assert(STOP_HANDSHAKE_FLAGS == 0x08280000u, "Unexpected CLPCR layout");
constexpr uint32_t LEGACY_CLPCR_BITS = 0x1Cu;
constexpr uint32_t RUN_CLPCR = 0x78u;
static_assert(IRQ_GPIO4_0_15 == 86 && IRQ_GPT1 == 100 && IRQ_GPR_IRQ == 41, "Unexpected IRQ layout");
volatile int wakeSource = -1;

FASTRUN void barrier() { asm volatile("dsb\n\tisb" ::: "memory"); }
static FASTRUN void pin2WakeISR(void) {
    if (GPIO4_ISR & GPIO4_IMR & PIN_MASK) {
        GPIO4_IMR &= ~PIN_MASK; // one shot, suppress bounce
        GPIO4_ISR = PIN_MASK; // W1C
        if (wakeSource == -1) wakeSource = 2;
        barrier();
    }
}
// Interrupts stay masked across WFI until the normal RUN configuration is restored.
// The GPIO latch is checked before letting the temporary ISR execute.
static FASTRUN int enterPreparedStop(uint32_t saved_cgpr, uint32_t saved_imr4, uint32_t gpt1_mask) {
    // Minimal retention STOP: do not switch roots, disable PLLs, reduce rails,
    // or gate unrelated peripherals. No GPT driver is installed.
    const uint32_t saved_tick = SYST_CSR&7u;
    const uint32_t saved_imr2 = GPC_IMR2;
    const uint32_t saved_gate4 = CCM_CCGR4;
    SYST_CSR &= ~SYST_CSR_TICKINT;
    __disable_irq();
    // No timer driver. Reject an existing GPT1 IRQ owner rather than steal it.
    if (NVIC_IS_ENABLED(IRQ_GPT1) || NVIC_IS_PENDING(IRQ_GPT1)) StopDiagnostics::fail(0xD5);
    GPC_IMR4 |= gpt1_mask;
    CCM_CGPR |= CCM_CGPR_INT_MEM_CLK_LPM;
    barrier();
    if (!(GPC_IMR4&gpt1_mask) || !(CCM_CGPR&CCM_CGPR_INT_MEM_CLK_LPM)) StopDiagnostics::fail(0xD5);
    CCM_CCGR4 |= CCM_CCGR4_IOMUXC_GPR(3);
    barrier();
    if ((CCM_CCGR4&CCM_CCGR4_IOMUXC_GPR(3)) != CCM_CCGR4_IOMUXC_GPR(3)) StopDiagnostics::fail(0xEF);
    // No other GPIO4 low-half IRQ user is permitted in this dedicated test.
    const uint32_t saved_gate3 = CCM_CCGR3, saved_imr3 = GPC_IMR3;
    CCM_CCGR3 |= CCM_CCGR3_GPIO4(3);
    barrier();
    if ((CCM_CCGR3&CCM_CCGR3_GPIO4(3)) != CCM_CCGR3_GPIO4(3)) StopDiagnostics::fail(0xD1);
    if ((GPIO4_IMR&0xFFFFu) || NVIC_IS_ENABLED(IRQ_GPIO4_0_15) || NVIC_IS_PENDING(IRQ_GPIO4_0_15)) StopDiagnostics::fail(0xD1);
    const uint32_t saved_route = IOMUXC_GPR_GPR29, saved_dir = GPIO4_GDIR,
        saved_icr = GPIO4_ICR1, saved_edge = GPIO4_EDGE_SEL, saved_mask = GPIO4_IMR;
    void (*saved_vector)(void) = _VectorsRam[IRQ_GPIO4_0_15+16];
    const uint32_t saved_priority = NVIC_GET_PRIORITY(IRQ_GPIO4_0_15);
    // GPIO_EMC_04: input, falling edge, only this pad switched from GPIO9 to GPIO4.
    GPIO4_GDIR &= ~PIN_MASK;
    GPIO4_ICR1 = (GPIO4_ICR1&~(3u << 8))|(3u << 8);
    GPIO4_EDGE_SEL &= ~PIN_MASK;
    IOMUXC_GPR_GPR29 &= ~PIN_MASK;
    GPIO4_ISR = PIN_MASK;
    NVIC_CLEAR_PENDING(IRQ_GPIO4_0_15);
    NVIC_SET_PRIORITY(IRQ_GPIO4_0_15, 128);
    attachInterruptVector(IRQ_GPIO4_0_15, pin2WakeISR);
    GPIO4_IMR |= PIN_MASK;
    GPC_IMR3 &= ~GPIO_WAKE_MASK;
    NVIC_ENABLE_IRQ(IRQ_GPIO4_0_15);
    barrier();
    if ((IOMUXC_GPR_GPR29&PIN_MASK) || (GPIO4_GDIR&PIN_MASK) ||
        ((GPIO4_ICR1 >> 8)&3u) != 3u || (GPIO4_EDGE_SEL&PIN_MASK) ||
        !(GPIO4_IMR&PIN_MASK) || (GPC_IMR3&GPIO_WAKE_MASK) ||
        !NVIC_IS_ENABLED(IRQ_GPIO4_0_15)) StopDiagnostics::fail(0xD2);
    // ERR050143: GPR IRQ 41 must be temporarily unmasked in the GPC while
    // writing CLPCR.LPM. Mask it again before WFI. Preserve its prior state.
    const uint32_t saved_gint = IOMUXC_GPR_GPR1&IOMUXC_GPR_GPR1_GINT;
    IOMUXC_GPR_GPR1 |= IOMUXC_GPR_GPR1_GINT;
    if (!(IOMUXC_GPR_GPR1&IOMUXC_GPR_GPR1_GINT)) StopDiagnostics::fail(0xEF);
    GPC_IMR2 &= ~GPR_ERRATUM_MASK;
    // The following CLPCR bit pattern is retained from the tested driver.
    // ARM clock off, standby count 3, inherited handshake/idle settings;
    // do not request crystal shutdown or standby regulator/rail changes.
    uint32_t stop_clpcr = (CCM_CLPCR | CCM_CLPCR_ARM_CLK_DIS_ON_LPM |
        CCM_CLPCR_STBY_COUNT(3) | LEGACY_CLPCR_BITS | STOP_HANDSHAKE_FLAGS);
    stop_clpcr &= ~(3u | CCM_CLPCR_SBYOS | CCM_CLPCR_VSTBY |
                    CCM_CLPCR_COSC_PWRDOWN | CCM_CLPCR_DIS_REF_OSC);
    CCM_CLPCR = stop_clpcr | CCM_CLPCR_LPM(2);
    GPC_IMR2 |= GPR_ERRATUM_MASK;
    barrier();
    if (CCM_CLPCR & (CCM_CLPCR_SBYOS|CCM_CLPCR_VSTBY|CCM_CLPCR_COSC_PWRDOWN|CCM_CLPCR_DIS_REF_OSC))
        StopDiagnostics::fail(0xEF);
    if (NVIC_IS_ENABLED(IRQ_GPT1) || NVIC_IS_PENDING(IRQ_GPT1) ||
        !(GPC_IMR4&gpt1_mask) || !(CCM_CGPR&CCM_CGPR_INT_MEM_CLK_LPM)) StopDiagnostics::fail(0xD5);
    if ((PGC_CPU_CTRL&PGC_CPU_CTRL_PCR) || (PGC_MEGA_CTRL&PGC_MEGA_CTRL_PCR) ||
        (GPC_CNTR&GPC_CNTR_PDRAM0_PGE)) StopDiagnostics::fail(0xED);
    StopDiagnostics::captureEntry(CCM_CLPCR, SCB_SCR);
    if ((CCM_CLPCR&3u) != 2u || !(SCB_SCR&SCB_SCR_SLEEPDEEP)) StopDiagnostics::fail(0xE6);
    // Reject a pressed button or already-pending falling edge before WFI.
    if (!(GPIO4_PSR&PIN_MASK) || (GPIO4_ISR&PIN_MASK) || NVIC_IS_PENDING(IRQ_GPIO4_0_15)) StopDiagnostics::fail(0xD3);
    StopDiagnostics::mark(0x70);
    __asm volatile ("dsb\n" ::: "memory");
    __asm volatile ("wfi\n" ::: "memory");
    __asm volatile ("isb\n" ::: "memory");
    StopDiagnostics::mark(0x78);
    // While PRIMASK remains set, verify that the physical GPIO latch is set.
    // Unexpected non-GPIO wake is a diagnostic failure, not a successful return.
    if (!(GPIO4_ISR & GPIO4_IMR & PIN_MASK)) StopDiagnostics::fail(0xD6);
    // Return to the proven RUN setting before interrupts are serviced.
    // Deliberately normalise CLPCR to 0x78, rather than restore cold WAIT.
    CCM_CLPCR = RUN_CLPCR;
    SCB_SCR &= ~SCB_SCR_SLEEPDEEP;
    barrier();
    __enable_irq(); // temporary GPIO ISR latches the wake source
    barrier();
    __disable_irq();
    const int result = wakeSource;
    if (result != 2) StopDiagnostics::fail(0xD6);
    // Restore the original pad routing, interrupt vector, priority and masks.
    // W1C clears only our pin's latch; do not clear unrelated GPIO flags.
    GPIO4_IMR &= ~PIN_MASK;
    NVIC_DISABLE_IRQ(IRQ_GPIO4_0_15);
    GPIO4_ISR = PIN_MASK;
    NVIC_CLEAR_PENDING(IRQ_GPIO4_0_15);
    attachInterruptVector(IRQ_GPIO4_0_15, saved_vector);
    NVIC_SET_PRIORITY(IRQ_GPIO4_0_15, saved_priority);
    GPIO4_ICR1 = saved_icr;
    GPIO4_EDGE_SEL = saved_edge;
    GPIO4_GDIR = saved_dir;
    IOMUXC_GPR_GPR29 = saved_route;
    GPIO4_IMR = saved_mask;
    GPC_IMR3 = saved_imr3;
    barrier();
    if (IOMUXC_GPR_GPR29 != saved_route || GPIO4_IMR != saved_mask || GPC_IMR3 != saved_imr3 ||
        GPIO4_GDIR != saved_dir || GPIO4_ICR1 != saved_icr || GPIO4_EDGE_SEL != saved_edge ||
        _VectorsRam[IRQ_GPIO4_0_15+16] != saved_vector || NVIC_IS_ENABLED(IRQ_GPIO4_0_15)) StopDiagnostics::fail(0xD4);
    CCM_CCGR3 = saved_gate3;
    CCM_CGPR = saved_cgpr;
    GPC_IMR4 = saved_imr4;
    GPC_IMR2 = saved_imr2;
    IOMUXC_GPR_GPR1 = (IOMUXC_GPR_GPR1&~IOMUXC_GPR_GPR1_GINT)|saved_gint;
    CCM_CCGR4 = saved_gate4;
    // Only the three SysTick control bits are saved; COUNTFLAG is read-clear.
    // Elapsed STOP time is not added to millis().
    SYST_CSR = saved_tick;
    barrier();
    StopDiagnostics::mark(0xB0);
    __enable_irq();
    return result;
}
} // namespace

// Preserve the entry prologue of the v6.3.7 STOP branch. The discarded WAIT,
// hibernate, oscillator and timer paths are intentionally not included.
FASTRUN int RetentionStop::enter() {
    // Thread mode, normal interrupt-enabled application context only.
    uint32_t primask, ipsr, basepri, faultmask;
    asm volatile("mrs %0, primask" : "=r"(primask));
    asm volatile("mrs %0, ipsr" : "=r"(ipsr));
    asm volatile("mrs %0, basepri" : "=r"(basepri));
    asm volatile("mrs %0, faultmask" : "=r"(faultmask));
    if (primask || ipsr || basepri || faultmask) StopDiagnostics::fail(0xD1);

    const uint32_t savedCgpr = CCM_CGPR;
    const uint32_t savedImr4 = GPC_IMR4;
    // Retention STOP: prevent CPU/RAM power gating. These bits deliberately
    // remain clear after wake (same policy as the validated reference).
    PGC_CPU_CTRL &= ~PGC_CPU_CTRL_PCR;
    PGC_MEGA_CTRL &= ~PGC_MEGA_CTRL_PCR;
    GPC_CNTR &= ~GPC_CNTR_PDRAM0_PGE;
    barrier();
    if ((PGC_CPU_CTRL & PGC_CPU_CTRL_PCR) ||
        (PGC_MEGA_CTRL & PGC_MEGA_CTRL_PCR) ||
        (GPC_CNTR & GPC_CNTR_PDRAM0_PGE)) StopDiagnostics::fail(0xED);

    SCB_SCR = SCB_SCR_SLEEPDEEP;
    wakeSource = -1;
    StopDiagnostics::mark(0x10);
    return enterPreparedStop(savedCgpr, savedImr4, GPT1_WAKE_MASK);
}
