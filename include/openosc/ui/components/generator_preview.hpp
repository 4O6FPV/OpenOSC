#pragma once
#include "lvgl.h"
#include "openosc/generator/waveform.hpp"

namespace openosc::ui {
class GeneratorPreview {
public:
    lv_obj_t *create(lv_obj_t *parent);
    void compact(bool enabled);
    // An Arbitrary setting draws `samples` (its `points` codes, `revision` the loaded one's); none: no curve.
    void update(const generator::Settings &settings, uint32_t color, const uint16_t *samples = nullptr, unsigned points = 0, uint32_t revision = 0);

private:
    static constexpr unsigned Columns = 96;
    static void draw(lv_event_t *event);
#if !defined(OPENOSC_LITE)
    void reduce(const uint16_t *source, unsigned points); // Arbitrary codes to pairs of extrema.
    unsigned burstPoints() const; // The full group, at equal time intervals.
#endif
    void build(const generator::Settings &settings); // A built shape, its burst group or its sweep's chirp.
#if !defined(OPENOSC_LITE)
    void chirp(const uint16_t *cycle, const generator::Program &program);
    unsigned arbitraryPeriods() const; // 3, 2 or 1 by the detail of the loaded waveform's columns.
#endif
    lv_obj_t *object_ = nullptr;
    // One period as it plays, on a 0..1000 grid of the DAC's codes: each column's first and later
    // extreme in time (equal within one held sample), so a narrow spike and a held step keep their shape.
    // A burst uses the same buffer as a single series of evenly spaced samples, including idle.
    uint16_t *samples_ = nullptr;
    // How many times draw() repeats that period across the plot: 3 for a built shape, 1..3 for an
    // Arbitrary waveform by its detail, 1 for a burst group or a sweep's chirp.
    uint8_t periods_ = 1;
    bool compact_ = false;
#if !defined(OPENOSC_LITE)
    generator::Program program_; // The program drawn (its pass time changes nothing in the picture).
#endif
    char level_[64] = ""; // generator::LevelText::describe(): the level line (UTF-8: Cyrillic takes two bytes a letter).
    generator::Shape shape_ = generator::Shape::Sine;
    uint16_t duty_ = 0;
    uint16_t low_ = 0, high_ = 1000; // The codes a built shape spans on that grid (ZT703S levels).
    uint32_t revision_ = 0;
    uint32_t color_ = 0;
    bool valid_ = false;
};
} // namespace openosc::ui
