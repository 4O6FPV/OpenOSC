#pragma once
#include "openosc/ui/components/generator_preview.hpp"
#include "openosc/ui/components/generator_summary.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/components/parameter_bar.hpp"
#include "openosc/ui/components/meter_summary.hpp"
#include "openosc/ui/components/scope_footer.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/components/meter_trend.hpp"
#endif
#include "openosc/ui/components/analog_dial.hpp"
#include "openosc/ui/components/function_icon.hpp"
#include "openosc/ui/components/meter_cards.hpp"
#include "openosc/ui/components/status_bar_layout.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/components/decode_table.hpp"
#include "openosc/ui/components/decode_strip.hpp"
#endif
#include "openosc/ui/screens/screen_layout.hpp"
#include "openosc/ui/components/scope_styles.hpp"
#include "openosc/ui/waveform.hpp"

namespace openosc::ui {
// A single retained LVGL tree is shared by the three screen presenters.
enum class StatusTone : uint8_t { Neutral, Good, Warning, Alert };
class ScreenHost {
public:
    // The coloured state pill, right of the battery: a localized state takes its shorter versions, then
    // the condensed face, to stay within StatusBarLayout::MaximumStatus.
    void status(TextRef text, StatusTone tone);
    void statusX(int x);
    int statusRight() const { return statusRight_; } // First pixel column right of the pill (and of the QC pill when it shows).
    // The DMM's QC check: a second pill right after the state pill (LIVE, HOLD...), the same height and face,
    // in the verdict's colours, on every DMM view; "" hides it (also every other screen: activate()).
#if !defined(OPENOSC_LITE)
    void qc(const char *text, uint32_t background, uint32_t ink);
#endif
    void clear() { if (root_) lv_obj_delete(root_); }
    // The screen in front and its state pill. A view rebuilt under a menu (a theme, a language)
    // takes them back with restore(): the pill keeps its place, colours and text until the screen
    // activates again (GitHub #336).
    struct Shell {
        bool active = false;
        StatusTone tone = StatusTone(255);
        TextId id = TextId::Count;
        char text[64] = "";
    };
    Shell shell() const;
    void build(lv_obj_t *parent, const Theme &theme);
    void restore(const Shell &shell); // After build() and the theme: activate() with the pill as it was.
    void activate(MeasurementMode mode);
    // The Scope's block order (ScreenLayout::scope): applied at once when the Scope shows, else on
    // its next activation; the same order changes nothing. Only y and heights move: the waveform,
    // its record and the footer are the same objects.
    void scopeArrangement(const ScopeArrangement &order);
    const ScopeArrangement &scopeArrangement() const { return scopeOrder_; }
    const BlockSpan &scopeSpan(ScopeBlock block) const { return scopeSpans_[unsigned(block)]; }
    // The generator's block order (ScreenLayout::generator), the same way: at once when it shows.
    void generatorArrangement(const GeneratorArrangement &order);
    const GeneratorArrangement &generatorArrangement() const { return generatorOrder_; }
    const BlockSpan &generatorSpan(GeneratorBlock block) const { return generatorSpans_[unsigned(block)]; }
    void buttons(int y, int height = ScreenLayout::ButtonsHeight);
    void overlay(bool parameters);
    // The theme in force: on the Scope its appearance's (scopeTheme), elsewhere the base one.
    const Theme &theme() const { return mode_ == MeasurementMode::Oscilloscope && scopeTheme_ ? *scopeTheme_ : *theme_; }
    // The Scope's own colours (ScopeStyles::effective of the base theme): repainted at once when the
    // Scope shows (no object rebuilt: the waveform's record, HOLD, zoom and the readouts stay).
    // `look`: the roles the theme has no field for (Trigger, TagText, Readout on the plot).
    void scopeTheme(const Theme *theme, const ScopeLook *look, bool apply = true); // apply false: only kept (a build: activate() follows).
    // Settings > Keys & tips > Scope shortcuts > Swap CH1/CH2 for the Scope's plot and footer
    // (plot::ChannelView): repainted at once, a held record included; acquisition, options and readouts
    // stay as they are.
    void channelView(const plot::ChannelView &view) { channelView_ = view; waveform_.channelView(view); scopeFooter_.view(view); }
    const plot::ChannelView &channelView() const { return channelView_; }
    StatusTone tone_ = StatusTone(255);
    TextId statusId_ = TextId::Count; // The pill's localized state (Count: a run-time text, kept by its label).
    Elements &elements() { return elements_; }
    ParameterBar &parameters() { return parameters_; }
    WaveformWidget &waveform() { return waveform_; }
    const WaveformWidget &waveform() const { return waveform_; }
    GeneratorSummary &generatorSummary() { return generatorSummary_; }
    GeneratorPreview &preview() { return preview_; }
    MeterSummary &meterSummary() { return meterSummary_; }
    ScopeFooter &scopeFooter() { return scopeFooter_; }
    const ScopeFooter &scopeFooter() const { return scopeFooter_; }
#if !defined(OPENOSC_LITE)
    MeterTrend &meterTrend() { return meterTrend_; }
#endif
    FunctionIcon &functionIcon() { return functionIcon_; }
    MeterCards &meterCards() { return meterCards_; }
    AnalogDial &dial() { return dial_; }
    lv_obj_t *meterPanel() const { return meterPanel_; } // The DMM body's background, behind every element.
    void chromeBackground(uint32_t color);
    bool overlayActive() const { return overlay_; }
#if defined(OPENOSC_LITE)
    bool traceDrawn() const { return !overlay_; }
#else
    // The protocol decoder's view on the Scope (plan §4.1, §4.2): Split and Decoder only take the
    // decoder's own layout for as long as they show (scopeOrder_ is never changed: it returns as it
    // was), Wave + annotations the user's order with the strip over the plot's bottom rows. Applied
    // at once when the Scope shows; the same state changes nothing.
    void decoder(bool shown, decoding::View view);
    bool decoderShown() const { return decoderShown_; }
    // Whether the trace is drawn: no menu over the Scope, and not Decoder only (plan §4.4).
    bool traceDrawn() const { return !overlay_ && !(decoderShown_ && decoderView_ == decoding::View::Table); }
    DecodeTable &decodeTable() { return decodeTable_; }
    DecodeStrip &decodeStrip() { return decodeStrip_; }
    const DecodeTable &decodeTable() const { return decodeTable_; }
    const DecodeStrip &decodeStrip() const { return decodeStrip_; }
#endif

private:
    void fitStatus(lv_obj_t *pill, TextRef text);
    void placeStatus();
    void placeScope(); // The Scope's blocks at their spans for scopeOrder_.
    void placeGenerator(); // The generator's blocks at their spans for generatorOrder_.
    void paintScope(); // The Scope's colours from theme(): waveform, footer, chrome.
    lv_obj_t *root_ = nullptr, *chrome_ = nullptr, *meterPanel_ = nullptr;
#if !defined(OPENOSC_LITE)
    lv_obj_t *qc_ = nullptr; // The QC pill (qc()), in the chrome after the state pill.
    char qcText_[24] = "";
    uint32_t qcBackground_ = 0, qcInk_ = 0;
    int qcWidth_ = 0;
    void placeQc(); // After the state pill; statusRight_ past it when it shows.
#endif
    // The pill's last fit: the face it chose (null: none since activate or build), the face it fits
    // from and the language revision it was measured in.
    const lv_font_t *statusFace_ = nullptr, *statusNominal_ = nullptr;
    uint32_t statusRevision_ = 0;
    int statusX_ = StatusBarLayout::StatusX, statusWidth_ = 0, statusRight_ = 0;
#if defined(OPENOSC_LITE)
    bool overlay_ = false, scopeSquare_ = false, active_ = false;
#else
    bool overlay_ = false, decoderShown_ = false, scopeSquare_ = false, active_ = false; // active_: activate() since build().
    decoding::View decoderView_ = decoding::View::Table;
#endif
    MeasurementMode mode_ = MeasurementMode::Oscilloscope;
    ScopeArrangement scopeOrder_;
    BlockSpan scopeSpans_[ScopeArrangement::Size];
    GeneratorArrangement generatorOrder_;
    BlockSpan generatorSpans_[GeneratorArrangement::Size];
    const Theme *theme_ = nullptr, *scopeTheme_ = nullptr;
    const ScopeLook *scopeLook_ = nullptr;
    plot::ChannelView channelView_;
    Elements elements_;
    ParameterBar parameters_;
    WaveformWidget waveform_;
    GeneratorPreview preview_;
    GeneratorSummary generatorSummary_;
    MeterSummary meterSummary_;
    ScopeFooter scopeFooter_;
#if !defined(OPENOSC_LITE)
    MeterTrend meterTrend_;
#endif
    FunctionIcon functionIcon_;
    MeterCards meterCards_;
    AnalogDial dial_;
#if !defined(OPENOSC_LITE)
    DecodeTable decodeTable_;
    DecodeStrip decodeStrip_;
#endif
};
} // namespace openosc::ui
