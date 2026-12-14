#pragma once

namespace openosc::plot {
// Channel zero tags and the trigger level use the side margins. The time marker overlays
// the top of the plot so all its rows are available to the waveform (#520).
struct PlotFrame {
    static constexpr int Left = 11, Right = 7, Top = 0, Bottom = 0;
    static constexpr int PlotX = 12, PlotWidth = 300; // The stock plot columns on the 320-pixel panel.
    static constexpr int ObjectX = PlotX - Left, ObjectWidth = Left + PlotWidth + Right;
    // Never negative: a custom object smaller than its margins has an empty plot.
    static constexpr int plotWidth(int objectWidth) { return objectWidth > Left + Right ? objectWidth - Left - Right : 0; }
    static constexpr int plotHeight(int objectHeight) {
        const int inset = Top + Bottom;
        return objectHeight > inset ? objectHeight - inset : 0;
    }
    static constexpr int HorizontalDivisions = 10, DefaultVerticalDivisions = 8, SquareVerticalDivisions = 6;
    static constexpr int verticalDivisions(bool square) { return square ? SquareVerticalDivisions : DefaultVerticalDivisions; }
    struct Area { int x, y, width, height; }; // Relative to the space inside the marker margins.
    static constexpr Area fit(int width, int height, bool square) {
        if (!square || width <= 1 || height <= 1) return {0, 0, width, height};
        const int horizontal = (width - 1) / HorizontalDivisions;
        const int vertical = (height - 1) / SquareVerticalDivisions;
        const int pitch = horizontal < vertical ? horizontal : vertical;
        // Include both endpoint pixels of the division span and centre it in the available space.
        if (!pitch) return {0, 0, 0, 0};
        const int w = pitch * HorizontalDivisions + 1, h = pitch * SquareVerticalDivisions + 1;
        return {(width - w) / 2, (height - h) / 2, w, h};
    }
    // A zero tag: a box with the channel digit, Tag pixels high, and a tip to the plot edge.
    static constexpr int TagWidth = 9, TagHeight = 11, TagGap = 1, TipWidth = Left - TagWidth;
    static constexpr int ArrowHeight = 4; // A zero above/below the plot: an arrow beyond its tag.
};
static_assert(PlotFrame::ObjectX >= 0 && PlotFrame::ObjectX + PlotFrame::ObjectWidth <= 320, "Stock object fits the panel");
static_assert(PlotFrame::TipWidth >= 2, "Room for the zero tag's tip");

// Vertical places of the two zero tags in the left margin (plot coordinates). Each tag is centred
// on its channel's zero clamped to the plot; a zero above or below the plot puts its tag at that
// end, leaving room for its arrow; two tags closer than a tag apart move away from each other
// around their middle and stay inside the margin's height; the tips still point at the exact zeros.
struct ZeroTags {
    static void place(const int (&zero)[2], const bool (&shown)[2], int plotHeight, int (&centre)[2]);
    static int mathCentre(int zero, int plotHeight, const bool (&shown)[2], const int (&centre)[2]);
};
} // namespace openosc::plot
