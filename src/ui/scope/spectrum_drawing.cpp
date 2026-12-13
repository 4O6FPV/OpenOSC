#include "openosc/ui/scope/painter.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/scope/display_scale.hpp"
#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include <algorithm>
#include <cstdio>

namespace openosc::plot {
namespace {
__attribute__((noinline)) void drawScaledSpectrum(lv_layer_t *layer, const lv_area_t &area, const Trace &fft,
                                                  unsigned width, int fromHeight, int toHeight, uint32_t color,
                                                  Statistics &statistics) {
    const int fromSpan = fromHeight - 1, toSpan = toHeight - 1;
    Path path(layer, area, color, LV_OPA_COVER, 1, statistics);
    for (unsigned x = 0; x < width; ++x) {
        const int y = fft.columns[x].last;
        if (y == Missing) path.gap();
        else path.vertex(x, (y * toSpan + fromSpan / 2) / fromSpan);
    }
}
} // namespace

void Painter::unavailable() {
    const int width=model_.viewport().width,height=model_.viewport().height;
    const auto policy=ui::TextPolicy::faces(ui::Elements::font(12),ui::Elements::font(11));
    const auto message=ui::TextFit::choose(ui::TextCandidates::of(TextId::PlotFftUnavailable),policy,width-8,LabelBox::Height);
    const int rows = height - noteHeight_;
    if (message.fits() && rows >= LabelBox::Height)
        text(message.text,4,noteHeight_ + std::min(18,rows-LabelBox::Height),palette_.readout,message.width+2,true,message.face ? 11 : 12);
}
int Painter::spectrumCaption(const char *prefix, char *label, size_t capacity, int room, unsigned &size) const {
    constexpr const char *windows[]={"Rect","Hann","Hamming","Blackman"};
    const auto &options=model_.options().spectrum;
    const unsigned channelNumber=palette_.view.number(options.channel), count=model_.spectrum().count;
    const char *coupling=DisplayScale::coupling(model_.metadata().channels[options.channel]);
    std::snprintf(label,capacity,"%sCH%u %s %s N%u",prefix,channelNumber,coupling,windows[unsigned(options.window)],count);
    // The square plot in a decoder split is narrower than the full FFT caption at 12 px.
    size=12;
    int w=ui::Elements::textWidth(label)+2;
    if (w>room) {
        size=11;
        w=ui::Elements::textWidth(label,size)+2;
        if (w>room) {
            std::snprintf(label,capacity,"%sCH%u %s N%u",prefix,channelNumber,coupling,count);
            w=ui::Elements::textWidth(label,size)+2;
        }
    }
    return w<=room ? w : 0;
}
void Painter::spectrum() {
    const auto &result=model_.spectrum();
    const auto &options=model_.options().spectrum;
    const bool overlay = model_.options().mode == Mode::SpectrumOverlay;
    const int width = model_.viewport().width, fullHeight = model_.viewport().height;
    const int height = fullHeight - (overlay ? bottomInset_ : 0);
    if (!result.valid) { unavailable(); return; }
    const auto color=palette_.channel(options.channel);
    const uint32_t traceClr = overlay ? palette_.math : color;
    if (height > 1 && height < fullHeight) {
        if (model_.storage().fft.enabled)
            drawScaledSpectrum(layer_, area_, model_.storage().fft, width, fullHeight, height, traceClr, model_.statistics());
    } else {
        trace(model_.storage().fft, traceClr, 255, 1, Style::Vectors);
    }
    if (width<140 || height-noteHeight_<60) return;
    char label[64],value[32];
    unsigned labelSize=12;
    int w=spectrumCaption("FFT ",label,sizeof label,width-6,labelSize);
    if (!w) w=ui::Elements::textWidth(label,labelSize)+2; // The short caption, as before.
    char low[24],high[24];
    Format::quantity(model_.spectrumFrequency(0),"Hz",low,sizeof low);
    Format::quantity(model_.spectrumFrequency(1000),"Hz",high,sizeof high);
    const int lw=ui::Elements::textWidth(low)+2,hw=ui::Elements::textWidth(high)+2;
    const bool dbfs=options.scale==scope::SpectrumScale::Dbfs;
    if (!dbfs) {
        const auto &channel=model_.metadata().channels[options.channel];
        const double factor=channel.calibrated ? channel.voltsPerCode*channel.probeNumerator/channel.probeDenominator : 1;
        Format::quantity(result.maximum/.85*factor,channel.calibrated ? "Vpk" : "cnt",value,sizeof value,3);
    }
    char thd[36];
    const unsigned thdSize = width < 180 ? 11 : 12;
    const auto &plot = model_.options();
    const bool thdAtFoot = plot.mode == Mode::Spectrum ||
        (plot.averaging == 1 && (plot.cursors.time || plot.cursors.voltage));
    int tw = 0;
    if (options.thd) {
        const auto measurement = model_.spectrumThd();
        if (measurement.valid()) {
            char percent[20];
            Decimal::fixed(measurement.percent, 2, percent, sizeof percent);
            if (measurement.highestHarmonic == 2)
                std::snprintf(thd, sizeof thd, "THD %s%% H2", percent);
            else
                std::snprintf(thd, sizeof thd, "THD %s%% H2-H%u", percent, unsigned(measurement.highestHarmonic));
        } else {
            std::snprintf(thd, sizeof thd, "THD --");
        }
        tw = ui::Elements::textWidth(thd, thdSize) + 2;
    }
    // The top line: the frequency span on the sides and the FFT caption between them.
    spectrumLabels_=SpectrumLabels::of(width,height,w,lw,hw,dbfs,dbfs ? 0 : ui::Elements::textWidth(value)+2,noteHeight_,tw,thdAtFoot);
    const auto &l=spectrumLabels_;
    text(label,l.caption.x,l.caption.y,color,w,true,labelSize);
    text(low,l.low.x,l.low.y,palette_.readout,lw,true);
    text(high,l.high.x,l.high.y,palette_.readout,hw,true);
    // Scale ends as bare numbers, see-through; the level cursors' tags keep clear of them (cursors()).
    text(dbfs ? "0" : value,l.top.x,l.top.y,palette_.readout,l.top.width,false);
    if (dbfs) text("-80",l.bottom.x,l.bottom.y,palette_.readout,l.bottom.width,false);
    if (tw) text(thd,l.thd.x,l.thd.y,palette_.readout,tw,true,thdSize);
    if (model_.options().mode==Mode::Spectrum && (model_.options().cursors.time || model_.options().cursors.voltage)) cursors();
}
} // namespace openosc::plot
