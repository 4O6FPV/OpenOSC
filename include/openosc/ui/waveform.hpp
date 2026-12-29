#pragma once
#include "lvgl.h"
#include "openosc/acquisition/frame.hpp"
#include "openosc/settings/theme.hpp"
#include "openosc/ui/scope/painter.hpp"
#include "openosc/ui/scope/column_cache.hpp"

namespace openosc {
class WaveformWidget {
public:
#if defined(OPENOSC_LITE)
    explicit WaveformWidget(plot::Storage &storage = plot::applicationStorage()) : model_(storage) {}
#else
    explicit WaveformWidget(plot::Storage &storage = plot::applicationStorage(),
                            scope::SpectrumStorage &spectrum = plot::applicationSpectrum())
        : model_(storage, spectrum) {}
#endif
    WaveformWidget(const WaveformWidget &) = delete;
    WaveformWidget &operator=(const WaveformWidget &) = delete;
    lv_obj_t *create(lv_obj_t *parent);
    void colors(const Theme &theme);
    // The Scope appearance's roles the theme has no field for (plot::Palette: FollowSource and
    // Contrast keep their automatic meaning); repaints. Never touches the record or the options.
    void roles(uint32_t trigger, uint32_t tagText, uint32_t readout);
    const plot::Palette &palette() const { return palette_; } // The colours in force (tests).
    // Swap CH1/CH2 (plot::ChannelView): repaints the record on show, a held one included; never
    // touches the record, the options or the model.
    void channelView(const plot::ChannelView &view);
    void setFrame(const scope::FrameView &frame);
    bool configure(const plot::Options &options);
    const plot::Options &options() const { return model_.options(); }
#if !defined(OPENOSC_LITE)
    // Channel > Filter (Theme::filters): repaints, a held record re-projected, when they change.
    void filters(const plot::ChannelFilters &filters);
    const plot::ChannelFilters &filters() const { return model_.filters(); }
#endif
    const plot::Model &model() const { return model_; }
    bool needsFrame() const { return model_.needsFrame(); }
    void clear();
    void held(bool value);
    void prepareSingle() { model_.prepareSingle(); }
    void trigger(scope::Channel channel, double codes);
#if !defined(OPENOSC_LITE)
    bool followSensitivity(const scope::FrameMetadata &next); // plot::Model's, repainted.
#endif
    bool previewWindow(); // Before previewPositions, once no record can redraw a changed view (plot::Model).
    bool previewPositions(const scope::FrameMetadata *next, const scope::TriggerSettings *trigger = nullptr); // True when something moved.
    bool cursorLines(const plot::CursorOptions &cursors);
    void cursorFocus(plot::CursorLine line);
#if OPENOSC_PLUGINS
    void pluginChanged(); // Its curve or marks (plot::PluginLayer) are others, or gone.
#endif
    void frontChannel(unsigned channel); // Repaints, a held record included, when it changes.
    // The trigger level at the upper (+1) or lower (-1) end of its range, else 0 (issue #61): a
    // small badge beside the marker. Leaving the limit also ends a pulse. Repaints the margin only.
    void triggerLimit(int limit);
    // A press against the limit: the marker pulses for PulseMs from `now` (service), the margin only.
    void triggerPulse(uint32_t now);
    static constexpr uint32_t PulseMs = 500, PulseBeatMs = 125; // Taller, normal, taller, normal.
    const plot::TriggerMark &triggerMark() const { return triggerMark_; } // On show (tests).
    void triggerFocus(bool focused);
    // The GEN or Zoom & Pan note. FFT views keep their headings clear of it.
    void note(const char *text, uint32_t color);
    int noteRoom() const; // Text width, excluding padding.
    // The frequency counter overlay in the top left corner; empty hides it.
    void counter(const char *text, uint32_t color);
    const char *note() const { return note_ && !lv_obj_is_hidden(note_) ? lv_label_get_text(note_) : ""; } // On show.
    void service(uint32_t now);
#if !defined(OPENOSC_LITE)
    bool captureReference(unsigned channel);
    void clearReference();
#endif
    void clearHistory();
#if !defined(OPENOSC_LITE)
    uint8_t *lendHistory(bool enable) { return model_.lendHistory(enable); }
#endif
    void inlineScales(bool enabled) { inlineScales_ = enabled; }
    void bottomInset(uint8_t height);
    // The plot inside the object (PlotFrame margins), in screen coordinates.
    lv_area_t plotArea() const;
    // Columns reduced ahead of the projection (ColumnCache); used when they match the frame.
    void columnCache(const plot::ColumnCache *cache) { cache_ = cache; }

private:
    static void draw(lv_event_t *event);
    // LVGL's cover check: the painter fills the whole frame opaque on every draw, so an area wholly
    // inside the object, drawn at full opacity without radius, transform or blending, needs nothing
    // under it (its parents' backgrounds are skipped). Anything else keeps LVGL's own answer.
    static void cover(lv_event_t *event);
    static void geometry(lv_event_t *event);
    void placeLabels();
    void sizeNote();
    void triggerMark(plot::TriggerMark mark); // Repaints the right margin when it changes.
#if !defined(OPENOSC_LITE)
    // A waterfall's new rows and its sweep marker alone (GitHub #571); false: repaint everything.
    bool invalidateRows(const plot::WaterfallHistory::Change &change);
#endif
    lv_obj_t *object_ = nullptr, *note_ = nullptr, *counter_ = nullptr;
    plot::Model model_;
    plot::Palette palette_;
    uint32_t fadeAt_ = 0, frozenAt_ = 0, pulseAt_ = 0;
    bool pulsing_ = false; // A pulse in progress since pulseAt_.
    plot::TriggerMark triggerMark_;
    bool held_ = false, inlineScales_ = true;
    uint8_t bottomInset_ = 0;
    const plot::ColumnCache *cache_ = nullptr;
};
} // namespace openosc
