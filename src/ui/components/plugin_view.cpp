#if OPENOSC_PLUGINS
#include "openosc/ui/components/plugin_view.hpp"
#include "openosc/plugin/extension.hpp"
#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/screens/screen_layout.hpp"
#include "openosc/ui/text_direction.hpp"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace openosc::ui {
namespace {
constexpr int Top = ScreenLayout::Top, Bottom = ScreenLayout::MenuKeysY;
constexpr int PictureWidth = PluginFrame::Width * 3 / 2, PictureHeight = PluginFrame::Height * 3 / 2;
constexpr int PictureX = 2, PictureY = Top + (Bottom - Top - PictureHeight) / 2;
constexpr int ColumnX = PictureX + PictureWidth + 4, ColumnWidth = 320 - ColumnX - 2;
static_assert(PictureY >= Top && PictureY + PictureHeight <= Bottom, "The picture stands between the status bar and the keys");
static_assert(PluginFrame::Width * 2 == 320 && PluginFrame::Height * 2 == 240, "Whole: the picture is the screen");
constexpr int LineHeight = 16; // Over the whole picture.
constexpr const char *Armed = "ARMED"; // English, as the plugin's own texts beside it.

constexpr std::array<uint16_t, 256> palette() {
    std::array<uint16_t, 256> colors{};
    for (unsigned code = 0; code < 256; ++code) { // Each level of 3 or 2 bits spread over the 5 or 6 of RGB565.
        const unsigned r = code >> 5, g = code >> 2 & 7, b = code & 3;
        colors[code] = uint16_t((r << 2 | r >> 1) << 11 | (g << 3 | g) << 5 | (b << 3 | b << 1 | b >> 1));
    }
    return colors;
}
constexpr auto Palette = palette();
static_assert(Palette[0] == 0 && Palette[255] == 0xFFFF);

// One synchronous software task, as the waterfall's: no LVGL task a pixel or a row.
struct PictureTask {
    lv_draw_sw_callback_dsc_t descriptor{};
    const uint8_t *pixels;
    plugin::StreamFrame stream;
    explicit PictureTask(const PluginFrame &frame) : pixels(frame.pixels), stream(frame.stream) {}
    static void render(lv_draw_task_t *task, const lv_draw_sw_callback_dsc_t *descriptor) {
        const auto &self = *reinterpret_cast<const PictureTask *>(descriptor);
        auto *layer = task->target_layer;
        auto *buffer = layer->draw_buf;
        if (!buffer || buffer->header.cf != LV_COLOR_FORMAT_RGB565) return;
        const auto &area = task->area, &bounds = layer->buf_area, &clip = task->clip_area;
        const int width = lv_area_get_width(&area), height = lv_area_get_height(&area);
        const int left = std::max<int>(std::max<int>(clip.x1, bounds.x1) - area.x1, 0);
        const int right = std::min<int>(std::min<int>(clip.x2, bounds.x2) - area.x1, width - 1);
        const int top = std::max<int>(std::max<int>(clip.y1, bounds.y1) - area.y1, 0);
        const int bottom = std::min<int>(std::min<int>(clip.y2, bounds.y2) - area.y1, height - 1);
        if (left > right || top > bottom) return;
        auto *line = static_cast<uint8_t *>(lv_draw_buf_goto_xy(buffer, uint32_t(area.x1 + left - bounds.x1), uint32_t(area.y1 + top - bounds.y1)));
        if (self.stream.history) {
            // Fit is exactly 1:1. Full enlarges the same image without changing its aspect ratio.
            for (int y = top; y <= bottom; ++y, line += buffer->header.stride) {
                const auto *row = self.stream.row(y * OSC_STREAM_HEIGHT / height);
                if (width == OSC_STREAM_WIDTH) std::memcpy(line, row + left * 2, (right - left + 1) * 2);
                else for (int x = left; x <= right; ++x)
                    std::memcpy(line + (x - left) * 2, row + (x * OSC_STREAM_WIDTH / width) * 2, 2);
            }
            return;
        }
        const uint32_t step = (uint32_t(PluginFrame::Width) << 16) / uint32_t(width); // Source columns, 16.16.
        for (int y = top; y <= bottom; ++y, line += buffer->header.stride) {
            const uint8_t *row = self.pixels + y * PluginFrame::Height / height * PluginFrame::Width;
            auto *pixels = reinterpret_cast<uint16_t *>(line);
            uint32_t x = uint32_t(left) * step + step / 2; // A pixel's centre: never past the last column.
            for (int i = left; i <= right; ++i, x += step) *pixels++ = Palette[row[x >> 16]];
        }
    }
};
void fill(lv_layer_t *layer, const lv_area_t &area, uint32_t color) {
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_color = lv_color_hex(color);
    lv_draw_rect(layer, &rect, &area);
}
// `text` from `y` down in the box, over several lines when `height` has room for them.
void label(lv_layer_t *layer, TextRef text, int x, int y, int width, int height, uint32_t color, unsigned size,
           lv_text_align_t align = LV_TEXT_ALIGN_LEFT) {
    if (text.empty()) return;
    auto policy = TextPolicy::faces(Elements::font(size), Elements::font(size > 14 ? 14 : 11), true);
    policy.wrap = height >= 2 * lv_font_get_line_height(policy.fonts[policy.fontCount - 1]);
    const auto fit = TextFit::choose(TextCandidates::of(text), policy, width, height);
    lv_draw_label_dsc_t d;
    TextDirection::init(d);
    d.font = fit.font;
    d.color = lv_color_hex(color);
    d.text = fit.text;
    d.text_local = 1;
    d.align = align;
    if (!policy.wrap) d.flag = LV_TEXT_FLAG_EXPAND; // One line, also when it is too long.
    // Cut at the box: a plugin's line may be longer than its place.
    const lv_area_t area{x, y, x + width - 1, y + height - 1}, saved = layer->_clip_area;
    if (lv_area_intersect(&layer->_clip_area, &saved, &area)) lv_draw_label(layer, &d, &area);
    layer->_clip_area = saved;
}
// Read only validated, committed host data. Never enter the interpreter in a draw callback.
void drawPanel(lv_layer_t *layer, const plugin::Extension &ext, const lv_area_t &area, int width, int height) {
    const auto px = [&](int x) { return area.x1 + x * width / PluginFrame::Width; };
    const auto py = [&](int y) { return area.y1 + y * height / PluginFrame::Height; };
    const auto saved = layer->_clip_area;
    if (lv_area_intersect(&layer->_clip_area, &saved, &area)) {
        for (unsigned i = 0; i < ext.widgetCount(); ++i) {
            const auto &w = ext.widget(i);
            const int x = px(w.x), y = py(w.y), x2 = px(w.x2), y2 = py(w.y2);
            if (w.kind == OSC_WIDGET_TEXT)
                label(layer, w.text, x, y, area.x2 - x + 1, 18, w.rgb, 14);
            else if (w.kind == OSC_WIDGET_BOX)
                fill(layer, {std::min(x, x2), std::min(y, y2), std::max(x, x2), std::max(y, y2)}, w.rgb);
            else {
                lv_draw_line_dsc_t line;
                lv_draw_line_dsc_init(&line);
                line.color = lv_color_hex(w.rgb);
                line.p1 = {lv_value_precise_t(x), lv_value_precise_t(y)};
                line.p2 = {lv_value_precise_t(x2), lv_value_precise_t(y2)};
                lv_draw_line(layer, &line);
            }
        }
    }
    layer->_clip_area = saved;
}
} // namespace

void PluginView::open(const Theme &theme) {
    theme_ = &theme;
    if (root_) return;
    root_ = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(root_);
    lv_obj_set_scrollable(root_, false);
    lv_obj_set_style_bg_color(root_, lv_color_hex(theme.background), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(root_, draw, LV_EVENT_DRAW_MAIN, this);
}
void PluginView::close() {
    if (root_) lv_obj_delete(root_);
    root_ = nullptr;
}
void PluginView::show(const PluginFrame &frame) {
    if (!root_) return;
    frame_ = frame;
    lv_obj_set_pos(root_, 0, frame.whole ? 0 : Top);
    lv_obj_set_size(root_, 320, frame.whole ? 240 : Bottom - Top);
    lv_obj_invalidate(root_);
}
void PluginView::draw(lv_event_t *event) {
    const auto &self = *static_cast<const PluginView *>(lv_event_get_user_data(event));
    auto *layer = lv_event_get_layer(event);
    if (self.frame_.streaming) {
        const bool full = self.frame_.whole;
        constexpr int Height = OSC_STREAM_HEIGHT, Width = OSC_STREAM_WIDTH;
        static_assert(Bottom - Top >= Height + 28);
        const int height = full ? (Height * 320 + Width / 2) / Width : Height;
        self.picture(layer, full ? 0 : (320 - Width) / 2, full ? (240 - height) / 2 : Top, full ? 320 : Width, height);
        self.line(layer);
    } else if (self.frame_.whole) {
        self.picture(layer, 0, 0, 320, 240);
        self.line(layer);
    } else {
        self.picture(layer, PictureX, PictureY, PictureWidth, PictureHeight);
        self.column(layer);
    }
}
void PluginView::picture(lv_layer_t *layer, int x, int y, int width, int height) const {
    const lv_area_t area{x, y, x + width - 1, y + height - 1};
    if ((frame_.pixels || frame_.stream.history) && layer->color_format == LV_COLOR_FORMAT_RGB565) {
        PictureTask task(frame_);
        task.descriptor.base.dsc_size = sizeof task;
        task.descriptor.render = PictureTask::render;
        lv_draw_sw_callback(layer, &area, &task.descriptor);
        return;
    }
    fill(layer, area, theme_->panel);
    if (frame_.extension) {
        auto *ext = frame_.extension();
        if (ext && ext->widgetCount()) drawPanel(layer, *ext, area, width, height);
        else {
            label(layer, frame_.name, x + 4, y + height / 2 - 24, width - 8, 18, theme_->foreground, 14, LV_TEXT_ALIGN_CENTER);
            label(layer, frame_.status, x + 4, y + height / 2, width - 8, 40, theme_->muted, 14, LV_TEXT_ALIGN_CENTER);
        }
        return;
    }
    label(layer, TextId::NoDataValue, x + 4, y + height / 2 - 9, width - 8, 18, theme_->muted, 14, LV_TEXT_ALIGN_CENTER);
}
// The name, the numbers with their names, then the plugin's own line on what is left.
void PluginView::column(lv_layer_t *layer) const {
    constexpr int Name = 28, Label = 14, Value = 18, Gap = 5;
    int y = PictureY;
    label(layer, frame_.name, ColumnX, y, ColumnWidth, Name, theme_->accent, 12);
    y += Name + Gap;
    for (unsigned i = 0; i < frame_.count && i < PluginFrame::Readouts; ++i) {
        const auto &readout = frame_.readouts[i];
        label(layer, readout.label, ColumnX, y, ColumnWidth, Label, theme_->muted, 12);
        label(layer, readout.value, ColumnX, y + Label, ColumnWidth, Value, theme_->foreground, 14);
        y += Label + Value + Gap;
    }
    int bottom = PictureY + PictureHeight;
    if (frame_.allowed) { // At the bottom: it may act by itself now.
        label(layer, frame_.allowed, ColumnX, bottom -= Label, ColumnWidth, Label, theme_->foreground, 12);
        label(layer, Armed, ColumnX, bottom -= Label, ColumnWidth, Label, theme_->generator, 12);
    }
    label(layer, frame_.status, ColumnX, y, ColumnWidth, bottom - y, theme_->muted, 12);
}
// Over the whole picture: the numbers with their names, the plugin's line after them, or below when it has no room there.
void PluginView::line(lv_layer_t *layer) const {
    constexpr int Left = 4, Right = 316, Gap = 4, Next = 12;
    const auto *font = Elements::font(12);
    const int bottom = frame_.whole ? 240 : Bottom;
    const int lineHeight = frame_.whole ? LineHeight : 14;
    const int armY = frame_.whole ? 0 : Top;
    if (frame_.allowed) { // In the corner above.
        const int word = TextFit::width(Armed, font), made = TextFit::width(frame_.allowed, font);
        const int x = Right - made - (made ? Gap : 0) - word;
        fill(layer, {x - Gap, armY, 319, armY + LineHeight - 1}, theme_->background);
        label(layer, Armed, x, armY + 1, word + 1, LineHeight - 1, theme_->generator, 12);
        label(layer, frame_.allowed, Right - made, armY + 1, made + 1, LineHeight - 1, theme_->foreground, 12);
    }
    if (!frame_.count && !*frame_.status) return;
    const auto end = [&](unsigned count) { // Where the first `count` numbers end.
        int x = Left;
        for (unsigned i = 0; i < count; ++i) x += TextFit::width(frame_.readouts[i].label, font) + Gap + TextFit::width(frame_.readouts[i].value, font) + Next;
        return x;
    };
    const unsigned count = std::min(frame_.count, PluginFrame::Readouts);
    const int numbers = end(count);
    const bool below = count && TextFit::width(frame_.status, font) > Right - numbers;
    const int y = bottom - lineHeight * (below ? 2 : 1);
    const auto text = [&](const char *value, int x, int line, uint32_t color, lv_text_align_t align) {
        if (x < Right) label(layer, value, x, line + 1, Right - x, lineHeight - 1, color, 12, align);
    };
    fill(layer, {0, y, 319, bottom - 1}, theme_->background);
    for (unsigned i = 0; i < count; ++i) {
        const int x = end(i);
        text(frame_.readouts[i].label, x, y, theme_->muted, LV_TEXT_ALIGN_LEFT);
        text(frame_.readouts[i].value, x + TextFit::width(frame_.readouts[i].label, font) + Gap, y, theme_->foreground, LV_TEXT_ALIGN_LEFT);
    }
    text(frame_.status, below ? Left : numbers, bottom - lineHeight, theme_->muted, below || !count ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT);
}
} // namespace openosc::ui
#endif
