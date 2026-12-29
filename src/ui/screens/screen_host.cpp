#include "openosc/ui/screens/screen_host.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/ui/components/meter_reading.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace openosc::ui {
void ScreenHost::status(TextRef text, StatusTone tone) {
    auto *pill = elements_.get(ElementId::Status);
    const auto *face = lv_obj_get_style_text_font(pill, LV_PART_MAIN);
    // The pill's fit is kept while its text, language and face stay (a state repeated every frame or
    // reading): a face other than the one chosen last (activate, build, a theme) starts it again.
    const bool fitted = statusFace_ && face == statusFace_;
    const bool same = fitted && statusRevision_ == i18n::revision() && text.id == statusId_ &&
                      (text.localized() || !std::strcmp(lv_label_get_text(pill), text.raw));
    if (!same) {
        if (!fitted) { statusNominal_ = face; lv_obj_set_width(pill, LV_SIZE_CONTENT); } // activate() sets a fixed box.
        fitStatus(pill, text);
    }
    if (tone == tone_) return;
    tone_ = tone;
    static constexpr struct { uint32_t background, text; } colors[] = {
        {0x334155, 0xe2e8f0}, {0x22c55e, 0x052e16}, {0xfbbf24, 0x1c1400}, {0xef4444, 0xffffff}};
    lv_obj_set_style_bg_color(pill, lv_color_hex(colors[unsigned(tone)].background), 0);
    lv_obj_set_style_text_color(pill, lv_color_hex(colors[unsigned(tone)].text), 0);
}
// The pill's text in its nominal face, else a shorter version, else the condensed face.
void ScreenHost::fitStatus(lv_obj_t *pill, TextRef text) {
    const auto *nominal = statusNominal_;
    statusId_ = text.id;
    statusRevision_ = i18n::revision();
    const auto candidates = TextCandidates::of(text);
    auto policy = TextPolicy::faces(nominal, nominal == Elements::font(12) || nominal == Elements::font(11) ? Elements::font(11) : nominal);
    policy.critical = true; // A state or an error: never cut.
    const int room = StatusBarLayout::MaximumStatus - 2 * StatusBarLayout::PillPadding;
    const int height = lv_font_get_line_height(nominal);
    const auto choice = TextFit::choose(candidates, policy, room, height);
    TextDiagnostics::report("StatusBar.pill", candidates, policy, choice, room, height);
    elements_.text(ElementId::Status, choice.text);
    if (choice.font != lv_obj_get_style_text_font(pill, LV_PART_MAIN)) lv_obj_set_style_text_font(pill, choice.font, 0);
    statusFace_ = choice.font;
    statusWidth_ = std::min(choice.width + 2 * StatusBarLayout::PillPadding, StatusBarLayout::MaximumStatus);
#if defined(OPENOSC_LITE)
    statusRight_ = statusX_ + statusWidth_;
#else
    placeQc();
#endif
}
#if !defined(OPENOSC_LITE)
// The QC pill: right after the state pill (a gap of StatusBarLayout::Gap), at its height.
void ScreenHost::placeQc() {
    statusRight_ = statusX_ + statusWidth_;
    if (!qc_) return;
    const bool shown = qcText_[0] && mode_ == MeasurementMode::Multimeter;
    if (lv_obj_is_hidden(qc_) == shown) lv_obj_set_hidden(qc_, !shown);
    if (!shown) return;
    const int x = statusRight_ + StatusBarLayout::Gap;
    lv_obj_set_pos(qc_, x, 1);
    statusRight_ = x + qcWidth_;
}
void ScreenHost::qc(const char *text, uint32_t background, uint32_t ink) {
    text = text && mode_ == MeasurementMode::Multimeter ? text : "";
    if (!*text) {
        if (qc_) lv_obj_delete(qc_);
        qc_ = nullptr;
        qcText_[0] = 0;
        placeQc();
        return;
    }
    if (!qc_) {
        qc_ = lv_label_create(chrome_); // The QC pill, after the state pill (qc()).
        lv_obj_set_style_pad_hor(qc_, StatusBarLayout::PillPadding, 0);
        lv_obj_set_style_radius(qc_, StatusBarLayout::PillRadius, 0);
        lv_obj_set_style_bg_opa(qc_, LV_OPA_COVER, 0);
        lv_obj_set_style_text_align(qc_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_hidden(qc_, true);
    } else if (!std::strcmp(text, qcText_) && background == qcBackground_ && ink == qcInk_) return;
    utf8::copy(qcText_, sizeof qcText_, text);
    qcBackground_ = background; qcInk_ = ink;
    auto *pill = elements_.get(ElementId::Status);
    const auto *face = statusNominal_ ? statusNominal_ : lv_obj_get_style_text_font(pill, LV_PART_MAIN); // The state pill's face.
    if (lv_obj_get_style_text_font(qc_, LV_PART_MAIN) != face) lv_obj_set_style_text_font(qc_, face, 0);
    lv_label_set_text(qc_, qcText_);
    lv_point_t size;
    lv_text_get_size(&size, qcText_, face, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    qcWidth_ = size.x + 2 * StatusBarLayout::PillPadding;
    lv_obj_set_size(qc_, qcWidth_, StatusBarLayout::PillHeight);
    lv_obj_set_style_bg_color(qc_, lv_color_hex(background), 0);
    lv_obj_set_style_text_color(qc_, lv_color_hex(ink), 0);
    placeQc();
}
#endif
void ScreenHost::statusX(int x) {
    if (x == statusX_) return;
    statusX_ = x;
#if defined(OPENOSC_LITE)
    statusRight_ = statusX_ + statusWidth_;
#else
    placeQc();
#endif
    if (root_) placeStatus();
}
void ScreenHost::placeStatus() {
    lv_obj_set_pos(elements_.get(ElementId::Status), statusX_, mode_ == MeasurementMode::Oscilloscope ? 0 : 1);
}
ScreenHost::Shell ScreenHost::shell() const {
    Shell shell;
    if (!root_ || !active_) return shell;
    shell.active = true;
    shell.tone = tone_;
    shell.id = statusId_;
    utf8::copy(shell.text, sizeof shell.text, lv_label_get_text(elements_.get(ElementId::Status)));
    return shell;
}
void ScreenHost::restore(const Shell &shell) {
    if (!root_ || !shell.active) return;
    activate(mode_);
    if (shell.tone != StatusTone(255)) status(shell.id != TextId::Count ? TextRef(shell.id) : TextRef(shell.text), shell.tone);
}
void ScreenHost::build(lv_obj_t *parent, const Theme &theme) {
    clear();
    active_ = false;
    theme_ = &theme;
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, 320, 240);
    lv_obj_set_scrollable(root_, false);
    lv_obj_add_event_cb(root_, [](lv_event_t *event) {
        static_cast<ScreenHost *>(lv_event_get_user_data(event))->root_ = nullptr;
    }, LV_EVENT_DELETE, this);
    meterPanel_ = lv_obj_create(root_); // First: below everything the theme places.
    lv_obj_remove_style_all(meterPanel_);
    lv_obj_set_scrollable(meterPanel_, false);
    lv_obj_set_style_bg_opa(meterPanel_, LV_OPA_COVER, 0);
    for (unsigned i = 0; i < ElementCount; ++i) {
        const auto id = static_cast<ElementId>(i);
        lv_obj_t *object;
        switch (id) {
        case ElementId::Waveform: object = waveform_.create(root_); break;
        case ElementId::Parameters: object = parameters_.create(root_); break;
        case ElementId::Preview: object = preview_.create(root_); break;
        case ElementId::Icon: object = lv_image_create(root_); break;
        default: object = Elements::label(root_, ""); break;
        }
        elements_.bind(id, object);
    }
    chrome_ = lv_obj_create(root_);
    lv_obj_remove_style_all(chrome_);
    lv_obj_set_size(chrome_, StatusBarLayout::Width, StatusBarLayout::Height);
    lv_obj_set_scrollable(chrome_, false);
    lv_obj_set_style_bg_opa(chrome_, LV_OPA_COVER, 0);
    chromeBackground(theme.background);
    auto *pill = elements_.get(ElementId::Status);
    lv_obj_set_parent(pill, chrome_);
    lv_obj_set_style_pad_hor(pill, StatusBarLayout::PillPadding, 0);
    lv_obj_set_style_max_width(pill, StatusBarLayout::MaximumStatus, 0); // Clipped before the FPS column.
    lv_obj_set_style_radius(pill, StatusBarLayout::PillRadius, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    tone_ = StatusTone(255);
    statusFace_ = nullptr; // A new pill: fitted again.
#if !defined(OPENOSC_LITE)
    qc_ = nullptr;
    qcText_[0] = 0; qcWidth_ = 0;
#endif
    // Its meta group on the panel (the sign row); the AC frequency on the screen, after the elements:
    // over the trend's plot, which may reach under it.
    meterSummary_.create(elements_.get(ElementId::Measurements), meterPanel_, root_);
    scopeFooter_.create(elements_.get(ElementId::Measurements), theme);
#if !defined(OPENOSC_LITE)
    meterTrend_.create(elements_.get(ElementId::Measurements), theme);
#endif
    auto *dial = dial_.create(root_); // The dial first: the function sign is drawn over its empty corner.
    functionIcon_.create(root_);
    // The DMM's jacks line over the dial too (analog: at its top right, the frequency drawn under it).
    lv_obj_move_to_index(elements_.get(ElementId::Details), int32_t(lv_obj_get_index(dial)));
    meterCards_.create(parameters_);
    generatorSummary_.create(root_, theme);
#if !defined(OPENOSC_LITE)
    decodeTable_.create(root_); // Two objects for the decoder, hidden until it shows.
    decodeStrip_.create(root_);
#endif
    waveform_.inlineScales(theme.layout == LayoutPreset::Legacy);
    waveform_.colors(theme);
    waveform_.configure(theme.plot);
#if !defined(OPENOSC_LITE)
    waveform_.filters(theme.filters);
#endif
    waveform_.clear();
}
void ScreenHost::activate(MeasurementMode mode) {
    mode_ = mode; // First: theme() follows the mode.
#if !defined(OPENOSC_LITE)
    if (mode != MeasurementMode::Multimeter) qc("", 0, 0); // The QC pill is the DMM's.
#endif
    active_ = true;
    tone_ = StatusTone(255); // Applying the theme below resets the pill colours,
    statusFace_ = nullptr;   // its box and its face: fitted again.
    overlay_ = false;
#if !defined(OPENOSC_LITE)
    meterTrend_.visible(false);
#endif
    meterSummary_.visible(mode == MeasurementMode::Multimeter); // Every preset has the same DMM body.
    scopeFooter_.visible(mode == MeasurementMode::Oscilloscope); // Every preset, Legacy too: six readouts.
    // The DMM shows these itself (MeterScreen); every other screen has none.
    lv_obj_set_hidden(meterPanel_, true);
    functionIcon_.visible(false);
    dial_.visible(false);
    generatorSummary_.hide();
    meterCards_.visible(false);
#if !defined(OPENOSC_LITE)
    decodeTable_.hide(); decodeStrip_.hide(); // The Scope places them again (placeScope).
#endif
    if (mode != MeasurementMode::Oscilloscope) parameters_.untinted(); // Channel colours are the Scope's cards' alone.
    const auto &theme = this->theme();
    // The body behind the blocks (the small gaps between them) in this screen's background.
    lv_obj_set_style_bg_color(root_, lv_color_hex(theme.background), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    elements_.apply(theme.elements[unsigned(mode)]);
    // apply() raises every element (its z order): the DMM's AC frequency goes back over them, over the
    // trend's plot in the measurements block.
    lv_obj_move_foreground(meterSummary_.secondary());
#if !defined(OPENOSC_LITE)
    lv_obj_move_foreground(meterSummary_.dbm());
#endif
    auto *reading = elements_.get(ElementId::Reading);
    MeterReading::release(reading);
    lv_obj_remove_local_style_prop(reading, LV_STYLE_TEXT_ALIGN, 0);
    // Status is part of the instrument shell, never a hideable body element.
    auto *status = elements_.get(ElementId::Status);
    const bool scope = mode == MeasurementMode::Oscilloscope;
    lv_obj_set_height(chrome_, scope ? StatusBarLayout::ScopeHeight : StatusBarLayout::Height);
    lv_obj_set_size(status, StatusBarLayout::MaximumStatus, scope ? StatusBarLayout::ScopeHeight - 1 : StatusBarLayout::PillHeight);
    lv_obj_set_style_pad_top(status, scope ? 1 : 2, 0);
    placeStatus();
    lv_obj_set_style_text_font(status, Elements::font(12), 0);
    lv_obj_set_hidden(status, false);
    lv_obj_move_foreground(chrome_);
    // One soft-key bar on every screen: the theme's y (the DMM and the Scope place it by their order).
    buttons(theme.elements[unsigned(mode)][unsigned(ElementId::Parameters)].y);
    paintScope();
    if (mode == MeasurementMode::Oscilloscope) placeScope();
    if (mode == MeasurementMode::Generator) placeGenerator();
    parameters_.palette(theme, theme.elements[unsigned(mode)][unsigned(ElementId::Parameters)]);
    lv_obj_set_hidden(root_, false);
}
void ScreenHost::scopeTheme(const Theme *theme, const ScopeLook *look, bool apply) {
    scopeTheme_ = theme; // Its contents may have changed at the same address: applied again.
    scopeLook_ = look;
    if (!apply) return;
    // Shown: the shell takes the colours at once, as on activation (the elements' colours and fonts,
    // the order's places, the waveform, footer and soft keys); the record and the texts stay.
    if (!root_ || mode_ != MeasurementMode::Oscilloscope || overlay_) return;
    restore(shell()); // The pill as it was (activate resets its box, font and colours).
}
void ScreenHost::chromeBackground(uint32_t color) { lv_obj_set_style_bg_color(chrome_, lv_color_hex(color), 0); }
void ScreenHost::paintScope() {
    const auto &t = theme();
    chromeBackground(t.background);
    waveform_.colors(t);
    if (scopeLook_ && mode_ == MeasurementMode::Oscilloscope)
        waveform_.roles(scopeLook_->color(ScopeRole::Trigger), scopeLook_->color(ScopeRole::TagText), scopeLook_->color(ScopeRole::Readout));
    else waveform_.roles(plot::Palette::FollowSource, plot::Palette::Contrast, t.foreground);
    scopeFooter_.theme(t);
#if !defined(OPENOSC_LITE)
    decodeTable_.colors(t); decodeStrip_.colors(t);
#endif
}
void ScreenHost::buttons(int y, int height) {
    auto *bar = elements_.get(ElementId::Parameters);
    lv_obj_set_pos(bar, ScreenLayout::ButtonsX, y);
    lv_obj_set_size(bar, ScreenLayout::ButtonsWidth, height);
    parameters_.edge(y + height >= ScreenLayout::Bottom); // On the screen's bottom edge: square bottom corners.
}
void ScreenHost::scopeArrangement(const ScopeArrangement &order) {
    if (!order.valid() || order == scopeOrder_) return;
    scopeOrder_ = order;
    if (root_ && mode_ == MeasurementMode::Oscilloscope && !overlay_) placeScope();
}
// The order's spans for the three Scope blocks. Every preset takes them: the soft keys,
// readouts and the full plot are shown in Compact and Legacy too (their old top line, one-line
// readouts and narrower plot gave way; Legacy keeps its inline plot scales). The theme's colours,
// fonts and the waveform's x and width stay.
void ScreenHost::placeScope() {
    scopeSquare_ = waveform_.options().usesSquareGrid();
    ScreenLayout::scope(scopeOrder_, true, scopeSpans_);
    const auto *t = theme().elements[unsigned(MeasurementMode::Oscilloscope)];
    const auto &readouts = scopeSpans_[unsigned(ScopeBlock::Measurements)], &plot = scopeSpans_[unsigned(ScopeBlock::Waveform)];
    const auto &keys = scopeSpans_[unsigned(ScopeBlock::Buttons)];
    auto *measurements = elements_.get(ElementId::Measurements), *waveform = elements_.get(ElementId::Waveform);
    const auto &w = t[unsigned(ElementId::Waveform)];
    lv_obj_set_hidden(elements_.get(ElementId::Details), true); // Compact's scale line: the Scale and Position zones say it.
    lv_obj_set_hidden(elements_.get(ElementId::Parameters), false);
#if !defined(OPENOSC_LITE)
    if (decoderShown_ && decoderView_ != decoding::View::Annotations) { // The decoder's own layout (§4.2).
        const bool split = decoderView_ == decoding::View::Split;
        lv_obj_set_hidden(measurements, true);
        if (split) {
            lv_obj_set_pos(waveform, w.x, ScreenLayout::Top);
            lv_obj_set_size(waveform, w.width, ScreenLayout::SplitWaveform);
        }
        lv_obj_set_hidden(waveform, !split);
        decodeTable_.place(split ? ScreenLayout::Top + ScreenLayout::SplitWaveform : ScreenLayout::Top,
                           split ? ScreenLayout::SplitTable : ScreenLayout::DecoderOnlyTable);
        decodeStrip_.hide();
        waveform_.bottomInset(0);
        buttons(ScreenLayout::MenuKeysY);
        return;
    }
    decodeTable_.hide();
#endif
    // The readouts row is the footer's: the full 320 px of its two panels (a theme's narrower box,
    // Legacy's x 10 / 300, would push the second channel's panel off the screen).
    lv_obj_set_pos(measurements, 0, readouts.y);
    lv_obj_set_size(measurements, StatusBarLayout::Width, readouts.height);
    lv_obj_set_hidden(measurements, false);
    lv_obj_set_pos(waveform, w.x, plot.y);
    lv_obj_set_size(waveform, w.width, plot.height);
    lv_obj_set_hidden(waveform, false);
    buttons(keys.y, keys.height);
#if !defined(OPENOSC_LITE)
    // Wave + annotations: the strip over the plot's bottom rows, in the plot's columns.
    const auto &options = waveform_.options();
    const bool timeAxis = options.mode == plot::Mode::Time || options.mode == plot::Mode::SpectrumOverlay;
    const lv_area_t frame{w.x, plot.y, w.x + w.width - 1, plot.y + plot.height - 1};
    const auto area = plot::Painter::plotArea(frame, options);
    if (decoderShown_ && timeAxis && lv_area_get_height(&area) >= ScreenLayout::AnnotationStrip && lv_area_get_width(&area) > 0) {
        decodeStrip_.place(area.x1, area.y2 + 1 - ScreenLayout::AnnotationStrip,
                           lv_area_get_width(&area), ScreenLayout::AnnotationStrip);
        waveform_.bottomInset(ScreenLayout::AnnotationStrip);
    } else {
        decodeStrip_.hide();
        waveform_.bottomInset(0);
    }
#endif
}
#if !defined(OPENOSC_LITE)
void ScreenHost::decoder(bool shown, decoding::View view) {
    const auto &options = waveform_.options();
    const bool wantStrip = shown && view == decoding::View::Annotations &&
        (options.mode == plot::Mode::Time || options.mode == plot::Mode::SpectrumOverlay);
    if (shown == decoderShown_ && view == decoderView_ &&
        (!shown || view != decoding::View::Annotations ||
         (scopeSquare_ == options.usesSquareGrid() && decodeStrip_.visible() == wantStrip))) return;
    decoderShown_ = shown; decoderView_ = view;
    if (root_ && mode_ == MeasurementMode::Oscilloscope && !overlay_) placeScope();
}
#endif
void ScreenHost::generatorArrangement(const GeneratorArrangement &order) {
    if (!order.valid() || order == generatorOrder_) return;
    generatorOrder_ = order;
    if (root_ && mode_ == MeasurementMode::Generator && !overlay_) placeGenerator();
}
// The generator's blocks at the order's spans, in every preset (Legacy shows the preview and the
// keys too): the frequency block's title, digits, unit and Applied rows at fixed offsets in it, each
// within it; the preview the whole preview block. A theme's x, widths, fonts and colours stay; its
// y and the keys' theme y give way to the order.
void ScreenHost::placeGenerator() {
    ScreenLayout::generator(generatorOrder_, generatorSpans_);
    const auto *t = theme().elements[unsigned(MeasurementMode::Generator)];
    const auto &frequency = generatorSpans_[unsigned(GeneratorBlock::Frequency)], &preview = generatorSpans_[unsigned(GeneratorBlock::Preview)];
    const auto place = [&](ElementId id, int y, int height) {
        auto *object = elements_.get(id);
        const auto &style = t[unsigned(id)];
        lv_obj_set_pos(object, style.x, y);
        lv_obj_set_size(object, style.width, height);
        lv_obj_set_hidden(object, false);
    };
    const auto in = [&](ElementId id, int offset) { // The theme's height, never past the block's end.
        const int y = frequency.y + offset;
        place(id, y, std::min<int>(t[unsigned(id)].height, frequency.bottom() + 1 - y));
    };
    in(ElementId::Details, ScreenLayout::GeneratorTitle);
    in(ElementId::Reading, ScreenLayout::GeneratorDigits);
    const auto *digits = lv_obj_get_style_text_font(elements_.get(ElementId::Reading), LV_PART_MAIN);
    const auto *unit = lv_obj_get_style_text_font(elements_.get(ElementId::Unit), LV_PART_MAIN);
    const int y = Elements::unitY(ScreenLayout::GeneratorDigits, digits, unit);
    in(ElementId::Unit, std::clamp(y, 0, ScreenLayout::GeneratorApplied - int(unit->line_height)));
    in(ElementId::Measurements, ScreenLayout::GeneratorApplied);
    generatorSummary_.place(frequency.y + ScreenLayout::GeneratorSummary);
    place(ElementId::Preview, preview.y, preview.height);
    buttons(generatorSpans_[unsigned(GeneratorBlock::Buttons)].y);
    lv_obj_set_hidden(elements_.get(ElementId::Parameters), false);
}
void ScreenHost::overlay(bool parameters) {
    overlay_ = true;
    lv_obj_set_hidden(meterPanel_, true); // A menu over the DMM: no dial work underneath it.
    meterSummary_.visible(false); // Its frequency is not on the panel (MeterScreen shows it again).
    functionIcon_.visible(false);
    dial_.visible(false);
    generatorSummary_.hide();
    for (unsigned i = 0; i < ElementCount; ++i) {
        const auto id = ElementId(i);
        lv_obj_set_hidden(elements_.get(id), id != ElementId::Status && !(parameters && id == ElementId::Parameters));
    }
#if !defined(OPENOSC_LITE)
    decodeTable_.hide(); decodeStrip_.hide();
#endif
    if (parameters) buttons(ScreenLayout::MenuKeysY); // Over a menu: the same bar, at the bottom over the keys.
}
} // namespace openosc::ui
