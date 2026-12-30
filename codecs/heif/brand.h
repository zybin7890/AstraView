// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <QIODevice>
#include <QtEndian>

// Called after matching the ftyp signature. A generic MIF1 brand may precede
// the more specific compatible brands of AVIF, HEVC or Canon CR3.
inline QByteArray isoPhotoBrand ( QIODevice* device )
{
    const auto header = device->peek ( 8 );
    if ( header.size () != 8 || !header.endsWith ( "ftyp" ) )
        return {};
    const auto length = qFromBigEndian<quint32> ( header.constData () );
    if ( length < 16 || length > 4096 || length % 4 )
        return {};
    const auto box = device->peek ( length );
    if ( box.size () != length )
        return {};
    QByteArray format;
    for ( int i = 8; i < box.size (); i += 4 )
    {
        if ( i == 12 )
            continue;
        const auto brand = QByteArrayView ( box ).sliced ( i, 4 );
        if ( brand == "avif" || brand == "avis" )
            return "avif";
        if ( brand == "crx " )
            return "cr3";
        if ( brand == "heic" || brand == "heix" || brand == "hevc" || brand == "hevx" )
            format = "heic";
        if ( format.isEmpty () && ( brand == "mif1" || brand == "msf1" ) )
            format = "heif";
    }
    return format;
}
