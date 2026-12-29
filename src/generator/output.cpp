#include "openosc/generator/output.hpp"
#include <cmath>
#include "openosc/platform/board.hpp"
#include "openosc/platform/interrupts.hpp"

namespace openosc::generator {
namespace {
alignas(32) uint16_t tables[2][1024] __attribute__((section(".generator")));
// The jack's PWM timer on PA6: the user's square output and the calibration reference, one setup.
// Both are 16-bit APB1 timers with the same CR1, CCMR1, CCER and CCR1 fields.
#ifdef OPENOSC_GD32H737
// GD32H737 PA6 has no DAC output, and its one timer output is TIMER2_CH0 (TIM3, AF2). The DAC
// stream's TIM6 update, DAC2 and BDMA2 have no counterpart on this pin: only PWM plays.
constexpr bool DacStream = false;
constexpr uint32_t PwmAlternate = GPIO_AF2_TIM3;
TIM_TypeDef *pwmTimer() { return TIM3; }
void enablePwmTimer() { __HAL_RCC_TIM3_CLK_ENABLE(); }
#else
constexpr bool DacStream = true;
constexpr uint32_t PwmAlternate = GPIO_AF9_TIM13;
TIM_TypeDef *pwmTimer() { return TIM13; }
void enablePwmTimer() { __HAL_RCC_TIM13_CLK_ENABLE(); }
#endif
void startPwm(const OutputPlan &plan, unsigned dutyPermille) {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    enablePwmTimer();
    TIM_TypeDef *timer = pwmTimer();
    timer->CR1 = 0;
    timer->PSC = plan.timer.prescaler;
    timer->ARR = plan.timer.reload;
    timer->CCR1 = plan.compare;
    timer->CCMR1 = (6U << 4) | TIM_CCMR1_OC1PE;
    if (dutyPermille == 0)
        timer->CCMR1 = 4U << 4;
    if (dutyPermille == 1000)
        timer->CCMR1 = 5U << 4;
    timer->CCER = TIM_CCER_CC1E;
    timer->EGR = TIM_EGR_UG;
    timer->SR = 0;
    GPIO_InitTypeDef gpio{};
    gpio.Pin = GPIO_PIN_6;
    gpio.Pull = GPIO_NOPULL;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = PwmAlternate;
    HAL_GPIO_Init(GPIOA, &gpio);
    timer->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
}
void stopPwm() {
    TIM_TypeDef *timer = pwmTimer();
    timer->CR1 &= ~TIM_CR1_CEN;
    timer->CCER = 0;
}
// The DAC stream: TIM6 updates, DAC2 and its BDMA2 channel. False while the channel would not disable.
bool stopStream() {
    TIM6->CR1 &= ~TIM_CR1_CEN;
    DAC2->CR = 0;
    BDMA2_Channel0->CCR &= ~BDMA_CCR_EN;
    for (unsigned wait = 0; (BDMA2_Channel0->CCR & BDMA_CCR_EN) && wait < 10000; ++wait)
        __NOP();
    if (BDMA2_Channel0->CCR & BDMA_CCR_EN)
        return false;
    BDMA2->IFCR = BDMA_FLAG_GL0;
    return true;
}
void floatJack() {
    GPIO_InitTypeDef pin{};
    pin.Pin = GPIO_PIN_6;
    pin.Mode = GPIO_MODE_ANALOG;
    HAL_GPIO_Init(GPIOA, &pin);
}
}
// The APB1 timer clock read at a boundary (a setting, ON, retime, the reference's start), never each
// pass: it is an RCC (SRD) read path the capture DMA shares (GitHub #33). True when it moved since the
// last read; a plan made at the clock before is then stale.
bool Output::readClock() {
    const uint32_t hz = TimerClock::apb1();
    const bool moved = hz != timerHz_;
    timerHz_ = hz;
    return moved;
}
#if defined(OPENOSC_LITE)
Output::Output(PeripheralResources &resources) : resources_(resources) {}
#else
Output::Output(PeripheralResources &resources) : resources_(resources), banks_(tables) {}
#endif
bool Output::configure(const Settings &settings) {
    if (readClock()) configured_ = false; // Planned at another clock: not the same any more.
    // Editing an inactive section must not interrupt the DAC or restart a sweep.
    if (configured_ && settings.valid() && settings_.sameWave(settings) && settings_.program.sameOutput(settings.program)) {
        settings_.program = settings.program;
        settings_.scale = settings.scale;
        return true;
    }
    return replan(settings);
}
bool Output::replan(const Settings &settings) {
#if defined(OPENOSC_LITE)
    OutputPlan plan;
    if (!OutputPlan::calculate(settings, timerHz_, plan))
        return false;
    // With no loaded waveform the other table is always free, whatever plays from this one.
    const unsigned next = activeBank_ ^ 1U;
    if (!plan.pwm && !WaveTable::build(settings, tables[next], plan.count))
        return false;
#else
    const bool arbitrary = settings.arbitrary();
    if (arbitrary && !banks_.loaded()) {
        // Selected with no waveform (after a reset): kept as asked, off until one is committed. Not
        // while the output is on: what plays stays.
        if (enabled_ || !settings.valid() || !DacCapabilities::plays(settings)) return false;
        settings_ = settings; plan_ = {}; configured_ = false; status_ = DataStatus::NoData;
        return true;
    }
    OutputPlan plan;
    if (!OutputPlan::calculate(settings, timerHz_, plan, banks_.points()))
        return false;
    // A built table never goes into the loaded waveform's bank; when that leaves it only the bank that
    // plays, the table is built there after the halt (and the previous one again if the start fails).
    const unsigned playingBank = playing();
    const bool table = !arbitrary && !plan.pwm;
    const unsigned next = arbitrary ? banks_.bank() : banks_.tableBank(activeBank_, playingBank);
    const bool inPlace = table && next == playingBank;
    if (table) banks_.claim(next);
    if (table && !inPlace && !WaveTable::build(settings, tables[next], plan.count))
        return false;
#endif
    const bool wasEnabled = enabled_;
    if (wasEnabled && !halt())
        return false;
#if !defined(OPENOSC_LITE)
    if (inPlace) WaveTable::build(settings, tables[next], plan.count);
#endif
    const auto previousSettings = settings_;
    const auto previousPlan = plan_;
    const auto previousBank = activeBank_;
    const bool wasConfigured = configured_;
    settings_ = settings;
    plan_ = plan;
    activeBank_ = next;
    configured_ = true;
    if (wasEnabled) {
        if (apply()) return true;
        const auto failure = status_;
        if (!halt()) return false;
        settings_ = previousSettings; plan_ = previousPlan; activeBank_ = previousBank; configured_ = wasConfigured;
#if !defined(OPENOSC_LITE)
        if (inPlace && wasConfigured) WaveTable::build(previousSettings, tables[previousBank], previousPlan.count);
#endif
        if (wasConfigured && apply()) status_ = failure;
        else status_ = DataStatus::HardwareError;
        releaseStopped();
        if (!enabled_) referenceHeld_ = true;
        return false;
    }
    status_ = DataStatus::Ok;
    return true;
}
bool Output::halt() {
    stopPwm();
    if (DacStream && !stopStream()) {
        status_ = DataStatus::HardwareError;
        referenceHeld_ = true;
        return false;
    }
    __DSB();
    enabled_ = false;
    floatJack();
    return true;
}
bool Output::apply() {
    __HAL_RCC_GPIOA_CLK_ENABLE();
    enablePwmTimer();
    if (DacStream) {
        __HAL_RCC_TIM6_CLK_ENABLE();
        __HAL_RCC_DAC2_CLK_ENABLE();
        __HAL_RCC_BDMA2_CLK_ENABLE();
    }
    if (!halt())
        return false;
    if (plan_.pwm) {
        startPwm(plan_, settings_.dutyPermille);
    } else {
        // Settings stay as kept (the boot's restore, the editors): only this ON is refused.
        if (!DacStream) {
            status_ = DataStatus::Unsupported;
            return false;
        }
        // The capture yields the bus first: no BDMA request while it runs above the loaded rate.
        if (client_ && !client_->dacStreamStarting()) {
            status_ = DataStatus::Busy;
            return false;
        }
        floatJack();
#if !defined(OPENOSC_LITE)
        if (settings_.program.sweeping()) {
            sweepLast_ = sweepShown_ = Board::milliseconds();
            sweepElapsed_ = 0;
            // An ON after OFF always starts at the first endpoint.
            stepSweep();
        }
#endif
        TIM6->CR1 = 0;
        TIM6->PSC = plan_.timer.prescaler;
        TIM6->ARR = plan_.timer.reload;
        TIM6->CR2 = TIM_CR2_MMS_1;
        TIM6->EGR = TIM_EGR_UG;
        TIM6->SR = 0;
        DAC2->MCR = 0;
        DAC2->DHR12R1 = tables[activeBank_][0];
        DMAMUX2_Channel0->CCR = BDMA_REQUEST_DAC2_CH1;
        BDMA2_Channel0->CPAR = uint32_t(reinterpret_cast<uintptr_t>(&DAC2->DHR12R1));
        BDMA2_Channel0->CM0AR = uint32_t(reinterpret_cast<uintptr_t>(tables[activeBank_]));
        BDMA2_Channel0->CNDTR = plan_.count;
        BDMA2_Channel0->CCR =
            BDMA_CCR_DIR | BDMA_CCR_CIRC | BDMA_CCR_MINC | BDMA_CCR_PSIZE_0 | BDMA_CCR_MSIZE_0;
        DAC2->SR = DAC_SR_DMAUDR1;
        DAC2->CR = DAC_CR_EN1 | DAC_CR_TEN1 | DAC_CR_TSEL1_0 | DAC_CR_TSEL1_2 | DAC_CR_DMAEN1;
        __DMB();
        BDMA2_Channel0->CCR |= BDMA_CCR_EN;
        Board::delay(1);
        TIM6->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
    }
    enabled_ = true;
    status_ = DataStatus::Ok;
    return true;
}
void Output::stopped(OutputFault fault) {
    fault_ = fault;
    ++faults_;
}
bool Output::enable() {
    if (enabled_)
        return true;
    stopReference(); // The user's output takes the jack and its PWM timer.
    // A clock change no retime() followed (a refused restart's safe clock) leaves a stale plan.
    if (readClock()) configured_ = false;
    // A refused ON (Unsupported, Busy, a failed start) keeps the jack quiet until an explicit OFF.
    referenceHeld_ = true;
#if !defined(OPENOSC_LITE)
    if (settings_.arbitrary() && !banks_.loaded()) { status_ = DataStatus::NoData; return false; } // Nothing to play.
#endif
    if (!configured_ && !configure(settings_)) {
        // Only a setting kept from another clock (a run-mode change, the boot's restore) gets here:
        // configure() refuses a new one before it is kept.
        OutputPlan probe;
#if defined(OPENOSC_LITE)
        if (settings_.valid() && !OutputPlan::calculate(settings_, timerHz_, probe)) {
#else
        if (settings_.valid() && !OutputPlan::calculate(settings_, timerHz_, probe, banks_.points())) {
#endif
            status_ = DataStatus::Unsupported;
            stopped(OutputFault::Limit);
        }
        return false;
    }
    if (!lease_.valid() && !resources_.acquire(PeripheralResources::GeneratorDma|PeripheralResources::OutputJack, lease_)) {
        status_ = DataStatus::Busy;
        return false;
    }
    if (apply()) { referenceHeld_ = false; return true; }
    releaseStopped();
    return false;
}
#if !defined(OPENOSC_LITE)
ArbitraryBanks::Stage Output::beginArbitrary(const void *owner, ArbitraryBanks::Table *scratch) {
    const auto stage = banks_.begin(owner, activeBank_, playing(), scratch);
    // The table kept for a later ON of another shape may be the stage's bank: built again then.
    if (stage == ArbitraryBanks::Stage::Ready && banks_.staged() == activeBank_) configured_ = false;
    return stage;
}
Output::Commit Output::commitArbitrary(const void *owner, unsigned points, ArbitrarySource source, uint32_t selectRate) {
    if (banks_.lost(owner)) { banks_.abort(owner); return Commit::Lost; }
    ArbitraryBanks::Undo undo;
    if (!banks_.commit(owner, points, source, undo, playing())) { banks_.abort(owner); return Commit::Refused; }
    if (!selectRate && !settings_.arbitrary()) return Commit::Done; // Kept for when Arbitrary is selected.
    readClock();
    const bool wasEnabled = enabled_;
    auto next = settings_;
    if (selectRate) {
        next.continuous();
        next.shape = Shape::Arbitrary;
        next.arbitrarySamplesPerSecond = selectRate;
    }
    if (replan(next)) return Commit::Done; // Planned for the new points, and playing if it was on.
    if (!wasEnabled && !selectRate) { // Off: kept, planned again at ON (its rate may not play at this clock).
        configured_ = false; plan_ = {};
        return Commit::Done;
    }
    // Restore the previous table too if a manual switch failed after exchanging the codes.
    banks_.rollback(undo);
    return Commit::Refused;
}
#endif
// After a start that did not go through: once this output's own DAC stream is confirmed stopped,
// the jack and its DMA go back (the DMM serial output may take them). A halt whose BDMA would not
// disable keeps them: that stream may still be running.
void Output::releaseStopped() {
    if (!enabled_ && (!DacStream || !(BDMA2_Channel0->CCR & BDMA_CCR_EN))) lease_.release();
}
void Output::disable() {
    stopReference();
    if (lease_.valid()) {
        if (!halt())
            return;
        lease_.release();
    }
    status_ = DataStatus::Ok;
    referenceHeld_ = false; // The explicit OFF: the reference may drive the jack again.
}
// The reference: the jack's PWM on PA6 (pwmTimer), planned exactly at the APB1 timer clock that runs (the
// factory's PSC from the core MHz is exact only where the timer clock is the core's). Not while the
// user's output or its unfinished halt holds the jack, nor when the jack is leased elsewhere. The
// clock is read once per start: every clock change stops the reference first (suspendForClock, the
// shutdown's disable()), so a running reference never needs it again.
bool Output::startReference() {
    if (referenceOn_ || enabled_ || lease_.valid()) return referenceOn_;
    if (!resources_.acquire(PeripheralResources::OutputJack, referenceLease_)) return false;
    if (readClock()) configured_ = false; // The user's plan too was made at the clock before.
    OutputPlan plan;
    if (!OutputPlan::calculate(referenceSettings(), timerHz_, plan) || !plan.pwm) { referenceLease_.release(); return false; }
    startPwm(plan, referenceSettings().dutyPermille);
    referenceOn_ = true;
    return true;
}
void Output::stopReference() {
    if (!referenceOn_ && !parked_) return;
    if (referenceOn_) stopPwm();
    floatJack();
    referenceOn_ = parked_ = false;
    referenceLease_.release();
}
void Output::reference(bool allowed, bool parkIdle) {
    const bool available = !enabled_ && !referenceHeld_ && !lease_.valid();
    const bool park = DacStream && available && parkIdle && !allowed;
    if ((park && parked_) || (allowed && available && referenceOn_)) return;
    stopReference();
    if (allowed && available) { startReference(); return; }
#ifndef OPENOSC_GD32H737
    if (park && resources_.acquire(PeripheralResources::OutputJack, referenceLease_)) {
        // A weak pull-down still picks up the 20 kHz scope offset PWM. Clear the latch before
        // connecting the low-side driver. Keep the jack leased until the next handoff.
        __HAL_RCC_GPIOA_CLK_ENABLE();
        GPIOA->BSRR = uint32_t(GPIO_PIN_6) << 16;
        GPIO_InitTypeDef pin{};
        pin.Pin = GPIO_PIN_6;
        pin.Mode = GPIO_MODE_OUTPUT_OD;
        pin.Pull = GPIO_NOPULL;
        pin.Speed = GPIO_SPEED_FREQ_LOW;
        HAL_GPIO_Init(GPIOA, &pin);
        parked_ = true;
    }
#endif
}
#if !defined(OPENOSC_LITE)
// Keep the waveform bank playing. Use a bounded calculation in the foreground loop:
// the smallest prescaler that fits, then the nearest period. At low rates this
// avoids searching thousands of timer pairs per step.
void Output::stepSweep() {
    const auto &p = settings_.program;
    const double ticks = timerHz_ / (p.frequency(sweepElapsed_) * plan_.count);
    const uint32_t scale = uint32_t(std::ceil(ticks / 65536));
    const uint32_t period = uint32_t(std::lround(ticks / scale));
    if (period < DacCapabilities::minimumDivider(timerHz_) || period > 65536) return;
    auto &timer = plan_.timer;
    timer.prescaler = uint16_t(scale - 1);
    timer.reload = uint16_t(period - 1);
    timer.actualHz = {timerHz_, scale * period};
    if (!enabled_ || sweepLast_ - sweepShown_ >= 100) {
        sweepShown_ = sweepLast_;
        plan_.actualHz = {timerHz_, uint64_t(scale) * period * plan_.count};
    }
    if (DacStream && enabled_) {
        // Both preloads must latch together. Leave the DAC and DMA enabled.
        if (TIM6->PSC != timer.prescaler) {
            TIM6->CR1 |= TIM_CR1_UDIS;
            TIM6->PSC = timer.prescaler;
            TIM6->ARR = timer.reload;
            TIM6->CR1 &= ~TIM_CR1_UDIS;
        } else TIM6->ARR = timer.reload;
    }
}
#endif

// A DAC underrun stops the DMA requests for good (the stream must be set up again), a BDMA transfer
// error stops the channel: the output is halted, OFF, HardwareError, and the stop counted once
// (faults(): the UI's toast, SCPI's -240). Never restarted here: the same rate would underrun again,
// and the reference neither (referenceHeld_) until the user's explicit OFF.
void Output::service() {
    if (DacStream && enabled_ && !plan_.pwm && ((BDMA2->ISR & BDMA_FLAG_TE0) || (DAC2->SR & DAC_SR_DMAUDR1))) {
        const auto fault = (BDMA2->ISR & BDMA_FLAG_TE0) ? OutputFault::Transfer : OutputFault::Underrun;
        if (!halt())
            return;
        lease_.release();
        status_ = DataStatus::HardwareError;
        referenceHeld_ = true;
        stopped(fault);
#if !defined(OPENOSC_LITE)
    } else if (enabled_ && settings_.program.sweeping()) {
        const uint32_t now = Board::milliseconds();
        const uint32_t delta = now - sweepLast_;
        if (delta < 10) return;
        sweepLast_ = now;
        sweepElapsed_ = (sweepElapsed_ + delta) % (settings_.program.tenths * 200U);
        stepSweep();
#endif
    }
}
} // namespace openosc::generator
