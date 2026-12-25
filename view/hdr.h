// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include <QImage>
#include <atomic>

namespace view::hdr {
struct Mapping {
    int referenceWhite=203; // SDR diffuse white in cd/m²
    int exposureTenths=0;
};
enum class Output { Sdr,ScRgb };
bool supported(const QImage &encoded);
QString description(const QImage &encoded);
QImage convert(const QImage &encoded,Mapping options={},Output target=Output::Sdr,
               const std::atomic_bool *cancel=nullptr);
} // namespace view::hdr
