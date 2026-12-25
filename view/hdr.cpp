// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#include "hdr.h"
#include <QColorSpace>
#include <QtCore/qfloat16.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace view::hdr {
namespace {
using Transfer=QColorSpace::TransferFunction;
using Primaries=QColorSpace::Primaries;
struct Rgb { float r,g,b; };
struct Matrix {
    Rgb rows[3];
    Rgb transform(Rgb v) const {
        auto dot=[=](const Rgb &a){return v.r*a.r+v.g*a.g+v.b*a.b;};
        return {dot(rows[0]),dot(rows[1]),dot(rows[2])};
    }
};
Matrix toRec709(Primaries p) {
    // D65 RGB to XYZ, followed by XYZ to linear sRGB, with no gamut clipping.
    if(p==Primaries::Bt2020)
        return {{{1.660491f,-.587641f,-.072850f},
                 {-.124550f,1.132900f,-.008350f},
                 {-.018151f,-.100579f,1.118730f}}};
    if(p==Primaries::DciP3D65)
        return {{{1.224940f,-.224940f,0.f},
                 {-.042057f,1.042057f,0.f},
                 {-.019638f,-.078636f,1.098274f}}};
    return {{{1,0,0},{0,1,0},{0,0,1}}};
}
double pqLuminance(double code) {
    // BT.2100 PQ EOTF. This result is absolute luminance in cd/m².
    constexpr double m1=2610./16384.,m2=2523./32.;
    constexpr double c1=3424./4096.,c2=2413./128.,c3=2392./128.;
    const double p=std::pow(code,1./m2);
    return 10000.*std::pow(std::max(p-c1,0.)/(c2-c3*p),1./m1);
}
double hlgScene(double code) {
    // BT.2100 HLG inverse OETF. The display OOTF must use the complete RGB triplet.
    constexpr double a=.17883277,b=.28466892,c=.55991073;
    return code<=.5?code*code/3.:(std::exp((code-c)/a)+b)/12.;
}
struct Tables {
    std::array<float,65536> pq,hlg;
    std::array<quint16,65536> srgb;
    Tables() {
        for(int i=0;i<65536;++i) {
            const double x=i/65535.;
            pq[i]=float(pqLuminance(x));
            hlg[i]=float(hlgScene(x));
            const auto encoded=x<=.0031308?12.92*x:1.055*std::pow(x,1./2.4)-.055;
            srgb[i]=quint16(std::lround(encoded*65535.));
        }
    }
    quint16 encode(float x) const {
        if(x<=.0031308f)return quint16(std::max(x,0.f)*(12.92f*65535.f)+.5f);
        return srgb[std::min(65535,int(x*65535.f+.5f))];
    }
};
float luminance(Rgb c) {
    return c.r*.212639f+c.g*.715169f+c.b*.072192f;
}
Rgb mapSdr(Rgb v,float y,float scale) {
    if(y<=0)return {};
    // A linear toe with a smooth highlight shoulder. Map luminance only, then
    // reduce chroma towards the mapped neutral until all channels are in gamut.
    const float x=y*scale;
    const float mapped=x<=.5f?x:1.f-.25f/x;
    const float gain=mapped/y;
    v={v.r*gain,v.g*gain,v.b*gain};
    float chroma=1.f;
    const float lo=std::min({v.r,v.g,v.b}),hi=std::max({v.r,v.g,v.b});
    if(lo<0)chroma=mapped/(mapped-lo);
    if(hi>1)chroma=std::min(chroma,(1.f-mapped)/(hi-mapped));
    auto fit=[=](float channel){return mapped+(channel-mapped)*chroma;};
    return {fit(v.r),fit(v.g),fit(v.b)};
}
}
bool supported(const QImage &encoded) {
    if(encoded.format()!=QImage::Format_RGBA64)return false;
    auto tf=encoded.colorSpace().transferFunction();
    return tf==Transfer::St2084 || tf==Transfer::Hlg;
}
QString description(const QImage &encoded) {
    auto cs=encoded.colorSpace();
    const auto space=cs.primaries()==Primaries::Bt2020?"BT.2020":
                     cs.primaries()==Primaries::DciP3D65?"P3-D65":"BT.709";
    const auto tf=cs.transferFunction()==Transfer::St2084?"PQ":"HLG";
    const auto bits=encoded.text("AvifSourceDepth");
    return QString("%1 · %2%3%4").arg(tf,space,encoded.text("AvifAssumedPrimaries").isEmpty()?"":"（推定）",
                                    bits.isEmpty()?QString():" · "+bits+" 位");
}
QImage convert(const QImage &encoded,Mapping options,Output target,const std::atomic_bool *cancel) {
    if(!supported(encoded) || (cancel && cancel->load(std::memory_order_relaxed)))return {};
    static const Tables tables;
    auto cs=encoded.colorSpace();
    const bool pq=cs.transferFunction()==Transfer::St2084;
    const auto &linear=pq?tables.pq:tables.hlg;
    const auto matrix=toRec709(cs.primaries());
    const auto exposure=std::exp2(float(std::clamp(options.exposureTenths,-30,30))*.1f);
    const auto scale=exposure/float(std::clamp(options.referenceWhite,80,400));
    const bool native=target==Output::ScRgb;
    QImage image(encoded.size(),native?QImage::Format_RGBA16FPx4:QImage::Format_RGBA64);
    if(image.isNull())return {};
    image.setColorSpace(native?QColorSpace::SRgbLinear:QColorSpace::SRgb);
    for(int y=0;y<encoded.height();++y) {
        if(cancel && cancel->load(std::memory_order_relaxed))return {};
        auto in=reinterpret_cast<const QRgba64 *>(encoded.constScanLine(y));
        auto row=image.scanLine(y);
        for(int x=0;x<encoded.width();++x) {
            const auto pixel=in[x];
            auto v=matrix.transform({linear[pixel.red()],linear[pixel.green()],linear[pixel.blue()]});
            auto nits=luminance(v);
            if(!pq) {
                // Reference HLG display: 1000 cd/m² white, zero black, system gamma 1.2.
                const float gain=1000.f*std::pow(std::max(nits,0.f),.2f);
                v={v.r*gain,v.g*gain,v.b*gain};nits*=gain;
            }
            if(native) {
                // Windows scRGB 1.0 is 80 cd/m². Composite alpha on black and
                // retain negative components and super-white linear light.
                auto dest=reinterpret_cast<qfloat16 *>(row)+4*x;
                const auto factor=(exposure/(80.f*65535.f))*pixel.alpha();
                dest[0]=qfloat16(v.r*factor);dest[1]=qfloat16(v.g*factor);
                dest[2]=qfloat16(v.b*factor);dest[3]=qfloat16(1.f);
            } else {
                const auto m=mapSdr(v,nits,scale);
                reinterpret_cast<QRgba64 *>(row)[x]=QRgba64::fromRgba64(
                    tables.encode(m.r),tables.encode(m.g),tables.encode(m.b),pixel.alpha());
            }
        }
    }
    return image;
}
} // namespace view::hdr
