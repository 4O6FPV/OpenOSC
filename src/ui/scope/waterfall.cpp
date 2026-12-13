#include "openosc/ui/scope/waterfall.hpp"
#include <algorithm>
#include <cstring>

namespace openosc::plot {
WaterfallHistory::WaterfallHistory(uint8_t *bytes, size_t size) : bytes_(bytes),
    header_(bytes && size >= sizeof(Header) ? bytes + size - sizeof(Header) : nullptr) {}

uint8_t WaterfallHistory::level(float normalized) {
    if (!(normalized > 0)) return 0; // NaN as well.
    if (normalized >= 1) return Levels - 1;
    return uint8_t(normalized * float(Levels - 1) + .5f);
}
unsigned WaterfallHistory::width() const { return read<uint16_t>(offsetof(Header, width)); }
unsigned WaterfallHistory::height() const { return read<uint16_t>(offsetof(Header, height)); }
unsigned WaterfallHistory::count() const { return read<uint16_t>(offsetof(Header, count)); }
unsigned WaterfallHistory::head() const { return read<uint16_t>(offsetof(Header, head)); }
unsigned WaterfallHistory::fit(unsigned width, unsigned height) const {
    if (!header_ || !width || width > UINT16_MAX) return 0;
    return unsigned(std::min<size_t>({height, size_t(header_ - bytes_) / width, UINT16_MAX}));
}
bool WaterfallHistory::wants(const Key &key, unsigned width, unsigned height) const {
    height = fit(width, height);
    if (!height) return false;
    const auto h = read<Header>(0);
    return !h.count || h.sequence != key.sequence || h.timestampUs != key.timestampUs ||
           h.bins != key.bins || h.binHz != key.binHz || h.width != width || h.height != height;
}
uint8_t *WaterfallHistory::append(const Key &key, unsigned width, unsigned height) {
    height = fit(width, height);
    if (!height) return nullptr;
    auto h = read<Header>(0);
    if (h.width != width || h.height != height || h.bins != key.bins || h.binHz != key.binHz) {
        // An empty history draws no old rows. Let the new sweep overwrite their bytes.
        h = {};
        h.width = uint16_t(width);
        h.height = uint16_t(height);
        h.bins = key.bins;
        h.binHz = key.binHz;
    }
    if (!h.count) h.whole = 1; // The first row replaces the empty plot and its labels.
    if (!h.pendingRows) h.pendingFirst = h.head;
    if (h.pendingRows < h.height) ++h.pendingRows;
    else h.whole = 1;
    uint8_t *row = bytes_ + size_t(h.head) * width;
    h.head = uint16_t((h.head + 1) % h.height);
    if (h.count < h.height) ++h.count;
    h.sequence = key.sequence;
    h.timestampUs = key.timestampUs;
    std::memcpy(header_, &h, sizeof h);
    return row;
}
const uint8_t *WaterfallHistory::row(unsigned y) const {
    return y < count() ? bytes_ + size_t(y) * width() : nullptr;
}
void WaterfallHistory::clear() {
    if (!header_) return;
    std::memset(bytes_, 0, size_t(header_ - bytes_) + sizeof(Header));
    redraw();
}
void WaterfallHistory::redraw() {
    if (header_) header_[offsetof(Header, whole)] = 1;
}
WaterfallHistory::Change WaterfallHistory::take() {
    if (!header_) return {};
    auto h = read<Header>(0);
    const Change change{h.whole != 0, h.pendingFirst, h.pendingRows};
    h.whole = 0;
    h.pendingFirst = h.pendingRows = 0;
    std::memcpy(header_, &h, sizeof h);
    return change;
}
} // namespace openosc::plot
