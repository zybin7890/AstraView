// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include <avif/avif.h>
#include <QColorSpace>
#include <QImage>
#include <memory>

class NativeAvif {
    std::unique_ptr<avifDecoder,decltype(&avifDecoderDestroy)> decoder{avifDecoderCreate(),avifDecoderDestroy};
    avifCropRect crop{};
public:
    bool parse(const QByteArray &bytes, QSize &size, int &orientation)
    {
        if (!decoder) return false;
        decoder->codecChoice = AVIF_CODEC_CHOICE_DAV1D;
        decoder->maxThreads = 2;
        decoder->imageSizeLimit = 128u << 20;
        decoder->imageDimensionLimit = 65535;
        decoder->ignoreXMP = decoder->ignoreExif = AVIF_TRUE;
        if (avifDecoderSetIOMemory(decoder.get(),reinterpret_cast<const uint8_t *>(bytes.constData()),
                                   bytes.size()) != AVIF_RESULT_OK
            || avifDecoderParse(decoder.get()) != AVIF_RESULT_OK) return false;

        const auto &im = *decoder->image;
        crop = {0,0,im.width,im.height};
        if ((im.transformFlags & AVIF_TRANSFORM_CLAP)
            && !avifCropRectFromCleanApertureBox(&crop,&im.clap,im.width,im.height,&decoder->diag)) return false;
        if (!crop.width || !crop.height) return false;
        size = QSize(crop.width,crop.height);
        // HEIF rotates counterclockwise before mirroring. Qt mirrors before rotating.
        constexpr int rotations[] = {0,7,3,4};
        int angle = (im.transformFlags & AVIF_TRANSFORM_IROT) ? im.irot.angle & 3 : 0;
        orientation = rotations[angle];
        if (im.transformFlags & AVIF_TRANSFORM_IMIR)
            orientation ^= (im.imir.axis ^ (angle & 1)) ? 1 : 2;
        return true;
    }

    QImage::Format outputFormat() const
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        // Bit depth alone does not indicate HDR. Untagged 10/12-bit SDR stays on
        // the same colour-managed path as any other standard-range image.
        const auto transfer=decoder->image->transferCharacteristics;
        if(transfer==AVIF_TRANSFER_CHARACTERISTICS_PQ || transfer==AVIF_TRANSFER_CHARACTERISTICS_HLG)
            return QImage::Format_RGBA64;
#endif
        return QImage::Format_ARGB32;
    }

    bool read(QImage &out)
    {
        if (avifDecoderNextImage(decoder.get()) != AVIF_RESULT_OK) return false;
        const auto &src = *decoder->image;
        if (out.format()!=outputFormat()) return false;
        std::unique_ptr<avifImage,decltype(&avifImageDestroy)> view{avifImageCreateEmpty(),avifImageDestroy};
        if (!view || avifImageSetViewRect(view.get(),&src,&crop) != AVIF_RESULT_OK) return false;
        if (avifImageScale(view.get(),out.width(),out.height(),&decoder->diag) != AVIF_RESULT_OK) return false;
        avifRGBImage rgb{};
        avifRGBImageSetDefaults(&rgb,view.get());
        const bool wide=out.format()==QImage::Format_RGBA64;
        rgb.format = wide ? AVIF_RGB_FORMAT_RGBA : AVIF_RGB_FORMAT_BGRA;
        rgb.depth = wide ? 16 : 8;
        rgb.pixels = out.bits();
        rgb.rowBytes = uint32_t(out.bytesPerLine());
        if (avifImageYUVToRGB(view.get(),&rgb) != AVIF_RESULT_OK) return false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (wide) {
            using P=QColorSpace::Primaries;
            using T=QColorSpace::TransferFunction;
            P primaries=P::SRgb;
            switch(src.colorPrimaries) {
            case AVIF_COLOR_PRIMARIES_BT709: break;
            case AVIF_COLOR_PRIMARIES_SMPTE432: primaries=P::DciP3D65;break;
            case AVIF_COLOR_PRIMARIES_BT2020: primaries=P::Bt2020;break;
            default:
                if(src.matrixCoefficients==AVIF_MATRIX_COEFFICIENTS_BT2020_NCL ||
                   src.matrixCoefficients==AVIF_MATRIX_COEFFICIENTS_BT2020_CL)
                    primaries=P::Bt2020;
                out.setText("AvifAssumedPrimaries","1");
            }
            const auto transfer=src.transferCharacteristics==AVIF_TRANSFER_CHARACTERISTICS_PQ?T::St2084:T::Hlg;
            out.setColorSpace(QColorSpace(primaries,transfer));
            out.setText("AvifSourceDepth",QString::number(src.depth));
            if(src.clli.maxCLL)out.setText("AvifMaxCLL",QString::number(src.clli.maxCLL));
            if(src.clli.maxPALL)out.setText("AvifMaxFALL",QString::number(src.clli.maxPALL));
            return true;
        }
#endif
        QColorSpace color;
        if (src.icc.size && src.icc.size <= (4u << 20))
            color = QColorSpace::fromIccProfile(QByteArray(reinterpret_cast<const char *>(src.icc.data),src.icc.size));
        if (!color.isValid() || color.colorModel() != QColorSpace::ColorModel::Rgb) {
            const bool p3 = src.colorPrimaries == AVIF_COLOR_PRIMARIES_SMPTE432
                         && src.transferCharacteristics == AVIF_TRANSFER_CHARACTERISTICS_SRGB;
            color = p3 ? QColorSpace::DisplayP3 : QColorSpace::SRgb;
        }
        out.setColorSpace(color);
        return true;
    }
};

