#pragma once

#include <array>
#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QSize>

namespace bpg
{
inline constexpr int MaxBytes    = 64 * 1024 * 1024;
inline constexpr int MaxPixels   = 20 * 1024 * 1024;
inline constexpr int MaxSide     = 16384;
inline constexpr int MaxNalBytes = 32 * 1024 * 1024;
inline constexpr int MaxFrames   = 4096;

inline bool validSize ( QSize size )
{
    return !size.isEmpty () && size.width () <= MaxSide && size.height () <= MaxSide
        && qint64 ( size.width () ) * size.height () <= MaxPixels;
}

struct Frame
{
    std::array<QList<QByteArrayView>, 2> units; // colour, then auxiliary
    int                                  delay = 0;
};

struct File
{
    // Own the NAL storage for the entire lifetime of the frame index.
    QByteArray                storage;
    QList<Frame>              frames;
    std::array<QByteArray, 2> sps;
    QByteArray                profile;
    QSize                     size;
    int                       chroma = 0, depth = 8, matrix = 0, repeats = 0;
    bool                      auxiliary = false, alpha = false, premultiplied = false;
    bool                      limited = false, cosited = false;

    bool parse ( QByteArray input );
};

QByteArray vps ();
} // namespace bpg
