#include "buzzer.hpp"
#include "driver/gpio.h"
#include "driver/ledc.h"

namespace openosc::companion {
namespace {
constexpr auto Pin = GPIO_NUM_1;
constexpr auto Speed = LEDC_LOW_SPEED_MODE;
constexpr auto Timer = LEDC_TIMER_0;
constexpr auto Channel = LEDC_CHANNEL_0;
constexpr auto Resolution = LEDC_TIMER_10_BIT;

bool applyDuty(uint8_t percent) {
    return ledc_set_duty(Speed, Channel, Beeper::counts(percent, Resolution)) == ESP_OK &&
           ledc_update_duty(Speed, Channel) == ESP_OK;
}

void releaseTimer() {
    ledc_timer_pause(Speed, Timer);
    ledc_timer_config_t timer{};
    timer.speed_mode = Speed;
    timer.timer_num = Timer;
    timer.deconfigure = true;
    ledc_timer_config(&timer);
}
}

bool Buzzer::play(const uint8_t *data, size_t size, uint32_t now) {
    if (!size) { stop(); return true; }
    const size_t count = size / BuzzerNoteBytes;
    if (size % BuzzerNoteBytes || count > MaxBuzzerNotes) return false;

    for (size_t index = 0; index < count; ++index)
        if (!validBuzzerNote(readBuzzerNote(data + index * BuzzerNoteBytes))) return false;
    for (size_t index = 0; index < count; ++index) notes_[index] = readBuzzerNote(data + index * BuzzerNoteBytes);

    count_ = count;
    index_ = 0;
    heldFrequency_ = 0;
    return startNote(now);
}

// BuzzerSetup (GitHub #730): the duty of every later tone, and of the one playing now.
bool Buzzer::setup(const uint8_t *data, size_t size) {
    if (size != 1 || !Beeper::dutyValid(data[0])) return false;
    // A rest is part of playback, but its PWM output must stay disabled.
    if ((heldFrequency_ || (count_ && notes_[index_].frequencyHz)) && !applyDuty(data[0])) return false;
    dutyPercent_ = data[0];
    return true;
}

bool Buzzer::hold(const uint8_t *data, size_t size, uint32_t now) {
    if (!size) {
        if (heldFrequency_) stop();
        return true;
    }
    if (size != BuzzerNoteBytes) return false;
    const auto note = readBuzzerNote(data);
    if (!note.frequencyHz || !validBuzzerNote(note)) return false;
    if (count_) return true; // A melody already owns playback.
    if (heldFrequency_ != note.frequencyHz && !output(note.frequencyHz)) { stop(); return false; }
    heldFrequency_ = note.frequencyHz;
    deadline_ = now + note.durationMs;
    return true;
}

void Buzzer::poll(uint32_t now) {
    if (!playing() || int32_t(now - deadline_) < 0) return;
    if (heldFrequency_ || ++index_ == count_) stop();
    else startNote(now);
}

void Buzzer::stop() {
    count_ = 0;
    heldFrequency_ = 0;
    if (!configured_) return;
    ledc_stop(Speed, Channel, 0);
    ledc_timer_pause(Speed, Timer);
}

bool Buzzer::startNote(uint32_t now) {
    const auto &note = notes_[index_];
    if (!output(note.frequencyHz)) { stop(); return false; }
    deadline_ = now + note.durationMs;
    return true;
}

bool Buzzer::output(unsigned frequencyHz) {
    if (configured_) {
        if (ledc_stop(Speed, Channel, 0) != ESP_OK) return false;
        if (!frequencyHz) return ledc_timer_pause(Speed, Timer) == ESP_OK;
        if (ledc_set_freq(Speed, Timer, frequencyHz) != ESP_OK || ledc_timer_resume(Speed, Timer) != ESP_OK) return false;
    } else {
        if (!frequencyHz) return true;
        ledc_timer_config_t timer{};
        timer.speed_mode = Speed;
        timer.duty_resolution = Resolution;
        timer.timer_num = Timer;
        timer.freq_hz = frequencyHz;
        timer.clk_cfg = LEDC_USE_XTAL_CLK;
        if (ledc_timer_config(&timer) != ESP_OK) return false;
        ledc_channel_config_t channel{};
        channel.gpio_num = Pin;
        channel.speed_mode = Speed;
        channel.channel = Channel;
        channel.timer_sel = Timer;
        if (ledc_channel_config(&channel) != ESP_OK) { releaseTimer(); return false; }
        configured_ = true;
    }
    return applyDuty(dutyPercent_);
}
}
