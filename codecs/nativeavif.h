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

    bool read(QImage &out)
    {
        if (avifDecoderNextImage(decoder.get()) != AVIF_RESULT_OK) return false;
        const auto &src = *decoder->image;
        std::unique_ptr<avifImage,decltype(&avifImageDestroy)> view{avifImageCreateEmpty(),avifImageDestroy};
        if (!view || avifImageSetViewRect(view.get(),&src,&crop) != AVIF_RESULT_OK) return false;
        if (avifImageScale(view.get(),out.width(),out.height(),&decoder->diag) != AVIF_RESULT_OK) return false;
        avifRGBImage rgb{};
        avifRGBImageSetDefaults(&rgb,view.get());
        rgb.format = AVIF_RGB_FORMAT_BGRA;
        rgb.depth = 8;
        rgb.pixels = out.bits();
        rgb.rowBytes = uint32_t(out.bytesPerLine());
        if (avifImageYUVToRGB(view.get(),&rgb) != AVIF_RESULT_OK) return false;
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

