#include "openosc/ui/components/meter_style.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/plugin/abi.h"
#include "openosc/ui/components/elements.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/components/tube_digits.hpp"
#endif
#include "openosc/ui/fonts.hpp"
#include <algorithm>
#include <cstring>

namespace openosc::ui {
namespace {
// What each element is drawn in without an override (the summary's texts inherit ink).
struct BaseColors { uint32_t roles[MeterAppearance::Roles]; };
BaseColors baseColors(const MeterPalette &p, uint32_t digits, uint32_t highlight) {
    return {{p.background, digits, p.accent, p.accent,   // Background, Reading, Unit, Function
             p.ink, p.ink, p.ink, p.needle,              // Arc, Ticks, ScaleNumbers, Needle
             p.muted, p.ink, p.ink, p.ink,               // StatNames, Minimum, Maximum, Average
             p.ink, p.ink, p.accent, p.muted, p.accent,  // Range, Secondary, Mode, Details, Bar
             highlight, p.muted, p.ink,                  // CardActive, CardInactive, CardText
             highlight}};                                // CardSelection
}
} // namespace
const char *MeterStyles::faceName(unsigned face) { // The typefaces' own names, and the segment display's.
#if defined(OPENOSC_LITE)
    static constexpr TextId names[] = {TextId::FaceIbm, TextId::FaceMono, TextId::FaceSegment};
#else
    static constexpr TextId names[] = {TextId::FaceIbm, TextId::FaceMono, TextId::FaceSegment, TextId::FacePanaplex, TextId::FaceNixie};
#endif
    return tr(names[face < Faces ? face : unsigned(Ibm)]);
}
const char *MeterStyles::paletteName(unsigned scheme) {
    static constexpr TextId names[] = {TextId::PaletteDark, TextId::PaletteAmber, TextId::PalettePaper};
    return tr(names[scheme < Schemes ? scheme : unsigned(Dark)]);
}
MeterPalette MeterStyles::palette(unsigned scheme, const Theme &theme) {
    switch (scheme) {
    case Amber: return {0x0c0905, 0xffb238, 0xa0702c, 0xffd27a, 0x3a2a12, 0xff7a3d, 0xff5a4f, 0x1f1405};
    case Paper: return {0xe9e3d3, 0x1c1c1a, 0x645d50, 0x1f4e8c, 0xb5ab95, 0xc0262d, 0xc0262d, 0xd8d0be};
    default: return {theme.background, theme.foreground, theme.muted, theme.accent, theme.grid, 0xf87171, 0xf87171, theme.panel};
    }
}
bool MeterLook::operator==(const MeterLook &b) const {
    return !std::memcmp(&palette, &b.palette, sizeof palette) && !std::memcmp(colors, b.colors, sizeof colors) &&
           !std::memcmp(fonts, b.fonts, sizeof fonts) && face == b.face && arcWidth == b.arcWidth && tickWidth == b.tickWidth &&
           needleWidth == b.needleWidth;
}
const lv_font_t *MeterLook::text(MeterRole role, unsigned size) const { return MeterStyles::text(fonts[unsigned(role)], size); }
const lv_font_t *MeterStyles::text(unsigned family, unsigned size) {
    if (family != MeterAppearanceCatalog::TextMono) return Elements::font(size);
    switch (size) {
    case 14: return &openosc_mono_14;
    case 24: return &openosc_mono_24;
    case 32: return &openosc_numeric_32;
    case 40: return &openosc_numeric_40;
    default: return &openosc_mono_12;
    }
}
MeterLook MeterStyles::look(unsigned scheme, unsigned face, const MeterAppearance &appearance, const Theme &theme, uint32_t parameters) {
    MeterLook look;
    const auto p = look.palette = palette(scheme, theme);
    const auto reading = appearance[MeterRole::Reading].font; // Default: the legacy face (Digits).
    look.face = reading != MeterRoleStyle::Inherit ? reading : face < Faces ? face : unsigned(Ibm);
#if defined(OPENOSC_LITE)
    const uint32_t digits = p.ink;
#else
    // The gas-discharge faces glow amber over the Dark base colours.
    const uint32_t digits = scheme == Dark && (look.face == Panaplex || look.face == Nixie) ? TubeDigits::Neon : p.ink;
#endif
    using R = MeterRole;
    const auto base = baseColors(p, digits, colorsShell(scheme) ? p.accent : parameters);
    for (unsigned i = 0; i < MeterAppearance::Roles; ++i) {
        look.colors[i] = appearance.roles[i].colorValue().resolve(base.roles[i]);
    }
    using C = MeterAppearanceCatalog;
    for (unsigned i = 0; i < MeterAppearance::Roles; ++i) {
        const auto font = appearance.roles[i].font;
        look.fonts[i] = font == MeterRoleStyle::Inherit ? uint8_t(C::TextIbm) : font; // Text: IBM by default, as before.
    }
    look.fonts[unsigned(R::Reading)] = uint8_t(look.face);
    const auto bold = [&](R role) { return appearance[role].style == C::Bold; };
    look.arcWidth = bold(R::Arc) ? 4 : 2;
    look.tickWidth = bold(R::Ticks) ? 2 : 1;
    look.needleWidth = bold(R::Needle) ? 6 : 5; // The needle's body; its tip is a point.
    return look;
}
#if OPENOSC_PLUGINS
const MeterPalette &MeterStyles::indicator(unsigned kind) {
    static constexpr MeterPalette yellow{0xffdc00, 0x000000, 0x4d4200, 0x10316b, 0xb89e00, 0xb00020, 0xb00020},
                                  white{0xf4f6f8, 0x000000, 0x4b5563, 0x0b4f8a, 0xb4bcc6, 0xb00020, 0xb00020};
    return kind == OSC_INDICATOR_WHITE ? white : yellow;
}
void MeterStyles::indicate(MeterLook &look, unsigned kind) {
    const auto cards = look.palette.panel;
    look.palette = indicator(kind);
    look.palette.panel = cards;
    const auto base = baseColors(look.palette, look.palette.ink, 0);
    std::copy(base.roles, base.roles + unsigned(MeterRole::CardActive), look.colors);
}
uint32_t MeterStyles::readable(uint32_t color, uint32_t background) {
    const auto luma = [](uint32_t c) { return ((c >> 16 & 255) * 299 + (c >> 8 & 255) * 587 + (c & 255) * 114) / 1000; };
    const auto light = [&] { return luma(color) * 5 > luma(background) * 2; };
    if (light()) color -= std::min({color >> 16 & 255, color >> 8 & 255, color & 255}) / 2 * 0x010101; // Half of its white.
    for (unsigned step = 0; step < 8 && light(); ++step) color -= color >> 2 & 0x3f3f3f; // A quarter off.
    return color;
}
#endif
ReadingFonts MeterStyles::reading(unsigned face, unsigned size) {
    struct Sized { unsigned size; const lv_font_t *font; };
    // 72 and 80: the large reading (Primary without bar graph and statistics).
    static const Sized faces[Faces][4] = {{{80, &openosc_ibm_80}, {72, &openosc_ibm_72}, {64, &openosc_ibm_64}, {52, &openosc_ibm_52}},
                                          {{80, &openosc_mono_80}, {72, &openosc_mono_72}, {64, &openosc_mono_64}, {56, &openosc_numeric_56}},
#if defined(OPENOSC_LITE)
                                          {{80, &openosc_segment_80}, {72, &openosc_segment_72}, {64, &openosc_segment_64}, {52, &openosc_segment_52}}};
#else
                                          {{80, &openosc_segment_80}, {72, &openosc_segment_72}, {64, &openosc_segment_64}, {52, &openosc_segment_52}},
                                          {{72, &TubeDigits::PanaplexLarge}, {52, &TubeDigits::PanaplexSmall}},
                                          {{72, &TubeDigits::NixieLarge}, {52, &TubeDigits::NixieSmall}}};
#endif
    static const Sized shared[] = {{40, &openosc_numeric_40}, {32, &openosc_numeric_32}, {24, &openosc_ui_24},
                                   {14, &openosc_ui_14}, {12, &openosc_ui_12}};
    ReadingFonts result;
    const auto add = [&](const Sized &entry) {
        if (entry.font && entry.size <= size && result.count < ReadingFonts::Capacity) result.fonts[result.count++] = entry.font;
    };
    for (const auto &entry : faces[face < Faces ? face : unsigned(Ibm)]) add(entry);
    for (const auto &entry : shared) add(entry);
    if (!result.count) result.fonts[result.count++] = &openosc_ui_12;
    return result;
}
} // namespace openosc::ui
