#pragma once
#include "openosc/settings/theme.hpp"
#include "openosc/plugin/stream.hpp"
#include "lvgl.h"
#include <cstdint>

namespace openosc::plugin { class Extension; }
namespace openosc::ui {
// What a Scope plugin's picture shows now. The texts are the owner's and outlive the view.
struct PluginFrame {
    static constexpr int Width = 160, Height = 120; // RGB332, one row after another.
    static constexpr unsigned Readouts = 2;
    struct Readout { char label[12] = "", value[28] = ""; };
    const uint8_t *pixels = nullptr; // nullptr: no picture yet.
    const char *name = "", *status = "";
    const char *allowed = nullptr; // Its actions are let through, and what they made so far. nullptr: they are not.
    Readout readouts[Readouts];
    unsigned count = 0;
    const plugin::Extension *(*extension)() = nullptr;
    plugin::StreamFrame stream;
    bool streaming = false;
    bool whole = false; // The picture on the whole screen, its numbers in a line over it.
};
// The picture of a Scope plugin (docs/PLUGINS.md) over the instrument screen: 240 x 180 with the plugin's
// name, numbers and status beside it, between the status bar and the keys' cards, or 320 x 240 alone.
// Drawn from the plugin host's own bytes straight into the layer: no second picture in memory.
class PluginView {
public:
    ~PluginView() { close(); }
    void open(const Theme &theme);
    void close();
    void forget() { root_ = nullptr; } // Its screen was cleaned (ApplicationView::build).
    bool shown() const { return root_ != nullptr; }
    void show(const PluginFrame &frame);
private:
    static void draw(lv_event_t *event);
    void picture(lv_layer_t *layer, int x, int y, int width, int height) const;
    void column(lv_layer_t *layer) const;
    void line(lv_layer_t *layer) const;
    lv_obj_t *root_ = nullptr;
    const Theme *theme_ = nullptr;
    PluginFrame frame_;
};
} // namespace openosc::ui
