// Container syntax and HEVC defaults from https://bellard.org/bpg/bpg_spec.txt §3.
// Only parameter sets constructed here determine the decoder's picture dimensions.
#include "bpgfile.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <utility>

namespace bpg
{
namespace
{
struct Invalid
{
};
void require ( bool condition )
{
    if ( !condition )
        throw Invalid{};
}

struct Cursor
{
    QByteArrayView rest;
    QByteArrayView take ( quint32 size )
    {
        require ( size <= rest.size () );
        auto view = rest.first ( size );
        rest      = rest.sliced ( size );
        return view;
    }
    unsigned byte ()
    {
        return quint8 ( take ( 1 )[ 0 ] );
    }
    quint32 number ( quint32 limit = UINT32_MAX )
    {
        quint64 value = 0;
        for ( int i = 0; i < 5; ++i )
        {
            const unsigned b = byte ();
            require ( i != 0 || b != 0x80 );
            value = ( value << 7 ) | ( b & 127 );
            require ( value <= limit );
            if ( !( b & 128 ) )
                return quint32 ( value );
        }
        throw Invalid{};
    }
    QByteArrayView block ( quint32 limit = MaxBytes )
    {
        return take ( number ( limit ) );
    }
};

struct Bits
{
    QByteArrayView data;
    int            position = 0;
    unsigned       read ( int n )
    {
        require ( position + n <= data.size () * 8 );
        unsigned value = 0;
        while ( n-- )
        {
            value = ( value << 1 ) | ( ( quint8 ( data[ position / 8 ] ) >> ( 7 - position % 8 ) ) & 1 );
            ++position;
        }
        return value;
    }
    unsigned ue ()
    {
        int zeros = 0;
        while ( !read ( 1 ) )
            require ( ++zeros <= 4 );
        return ( ( 1u << zeros ) - 1 ) + read ( zeros );
    }
};

struct Writer
{
    QByteArray raw;
    int        bit = 0;
    void       u ( unsigned value, int width = 1 )
    {
        while ( width-- )
        {
            if ( !bit )
                raw.append ( '\0' );
            raw.back () |= char ( ( ( value >> width ) & 1u ) << ( 7 - bit ) );
            bit = ( bit + 1 ) % 8;
        }
    }
    void ue ( unsigned value )
    {
        u ( value + 1, 2 * int ( std::bit_width ( value + 1 ) ) - 1 );
    }
    void profile ()
    {
        // HEVC range extensions, progressive, frame-only, one temporal layer.
        u ( 4, 8 );
        u ( 1u << 27, 32 );
        u ( 0xb0, 8 );
        u ( 0, 32 );
        u ( 0, 8 );
        u ( 255, 8 );
    }
    void ordering ()
    {
        // Exactly one preceding reference and no presentation reordering.
        u ( 0 );
        ue ( 1 );
        ue ( 0 );
        ue ( 0 );
    }
    QByteArray nal ( int type )
    {
        u ( 1 ); // rbsp_stop_one_bit, remaining bits in the final byte are zero
        QByteArray bytes;
        bytes.append ( char ( type << 1 ) ).append ( char ( 1 ) );
        int zeros = 0;
        for ( char c : std::as_const ( raw ) )
        {
            if ( zeros == 2 && quint8 ( c ) <= 3 )
            {
                bytes.append ( char ( 3 ) );
                zeros = 0;
            }
            bytes.append ( c );
            zeros = c ? 0 : zeros + 1;
        }
        return bytes;
    }
};

QByteArray makeSps ( Cursor& cursor, QSize size, unsigned chroma, unsigned depth )
{
    Bits       header{ cursor.block ( 64 ) };
    const auto minCb = header.ue () + 3, cbDiff = header.ue ();
    const auto minTb = header.ue () + 2, tbDiff = header.ue ();
    const auto hierarchy = header.ue ();
    const auto maxCb     = minCb + cbDiff;
    require (
        maxCb >= 4 && maxCb <= 6 && minTb < minCb && minTb + tbDiff <= std::min ( 5u, maxCb )
        && hierarchy <= maxCb - minTb
    );
    const int cb     = 1 << minCb;
    const int width  = ( size.width () + cb - 1 ) & -cb;
    const int height = ( size.height () + cb - 1 ) & -cb;
    require ( validSize ( { width, height } ) );

    Writer w;
    w.u ( 1, 8 ); // VPS 0, one temporal layer with temporal nesting
    w.profile ();
    w.ue ( 0 );
    w.ue ( chroma );
    if ( chroma == 3 )
        w.u ( 0 );
    w.ue ( width );
    w.ue ( height );
    w.u ( 0 ); // crop to the original canvas during conversion
    w.ue ( depth - 8 );
    w.ue ( depth - 8 );
    w.ue ( 4 );
    w.ordering ();
    w.ue ( minCb - 3 );
    w.ue ( cbDiff );
    w.ue ( minTb - 2 );
    w.ue ( tbDiff );
    w.ue ( hierarchy );
    w.ue ( hierarchy );
    w.u ( 0 );
    w.u ( 1 );                 // scaling list off, asymmetric motion partitioning on
    w.u ( header.read ( 1 ) ); // SAO
    const auto pcm = header.read ( 1 );
    w.u ( pcm );
    if ( pcm )
    {
        const auto luma = header.read ( 4 ), colour = header.read ( 4 );
        const auto block = header.ue (), diff = header.ue ();
        require ( luma < depth && colour < depth && block + 3 >= minCb && block + diff + 3 <= maxCb );
        w.u ( luma, 4 );
        w.u ( colour, 4 );
        w.ue ( block );
        w.ue ( diff );
        w.u ( header.read ( 1 ) );
    }
    w.ue ( 0 );
    w.u ( 0 );
    w.u ( 1 ); // short/long term reference sets absent, temporal MVP enabled
    w.u ( header.read ( 1 ) );
    w.u ( 0 ); // strong smoothing, no VUI
    const auto extension = header.read ( 1 );
    w.u ( extension );
    if ( extension )
    {
        const auto flags = header.read ( 8 );
        require ( !( flags & 0x7f ) );
        w.u ( flags, 8 );
        if ( flags )
        {
            const auto range = header.read ( 9 );
            require ( !( range & 0x35 ) ); // options forbidden by BPG §3.3
            w.u ( range, 9 );
        }
    }
    const int padding = int ( header.data.size () * 8 ) - header.position;
    require ( padding < 8 && header.read ( padding ) == 0 );
    return w.nal ( 33 );
}

struct Timing
{
    int numerator = 0, denominator = 0;
    int interval ( unsigned count ) const
    {
        if ( !denominator )
            return 0;
        const qint64 ms = ( qint64 ( 1000 ) * numerator * count + denominator / 2 ) / denominator;
        return int ( std::clamp<qint64> ( ms, 1, std::numeric_limits<int>::max () ) );
    }
};

void extensions ( Cursor block, File& file, Timing& timing )
{
    int records = 0;
    while ( !block.rest.empty () )
    {
        require ( ++records <= 4096 );
        const auto tag = block.number ();
        Cursor     payload{ block.block () };
        if ( tag == 2 && payload.rest.size () <= 1024 * 1024 && file.profile.isEmpty () )
        {
            file.profile = payload.rest.toByteArray ();
        }
        else if ( tag == 5 )
        {
            require ( timing.denominator == 0 );
            file.repeats       = int ( payload.number ( 65535 ) ) - 1; // Qt counts repeats, BPG counts plays
            timing.numerator   = int ( payload.number ( 65535 ) );
            timing.denominator = int ( payload.number ( 65535 ) );
            require ( timing.numerator && timing.denominator );
        }
    }
}

// Parse prefix SEI locally. Never hand arbitrary metadata to the video decoder.
unsigned duration ( QByteArrayView bytes )
{
    require ( bytes.size () <= 1024 * 1024 );
    QByteArray raw;
    raw.reserve ( bytes.size () );
    int zeros = 0;
    for ( const char c : bytes )
    {
        if ( zeros == 2 && c == 3 )
        {
            zeros = 0;
            continue;
        }
        raw.append ( c );
        zeros = c ? 0 : zeros + 1;
    }
    Cursor sei{ raw };
    auto   field = [ & ]
    {
        unsigned value = 0, part;
        do
        {
            part = sei.byte ();
            value += part;
        }
        while ( part == 255 );
        return value;
    };
    unsigned count = 0;
    for ( int i = 0; sei.rest.size () > 1; ++i )
    {
        require ( i < 128 );
        const auto type = field ();
        Cursor     payload{ sei.take ( field () ) };
        if ( type == 257 )
        {
            require ( payload.rest.size () == 2 && !count );
            count = payload.byte () << 8;
            count |= payload.byte ();
            require ( count );
        }
    }
    return count;
}

void index ( File& file, QByteArrayView stream, const Timing& timing )
{
    Frame          frame;
    unsigned       seen = 0, count = 0;
    const unsigned all    = file.auxiliary ? 3 : 1;
    auto           finish = [ & ]
    {
        require ( seen == all && file.frames.size () < MaxFrames );
        require ( file.frames.isEmpty () || timing.denominator );
        require (
            qint64 ( file.size.width () ) * file.size.height () * ( file.frames.size () + 1 ) <= 1024LL * 1024 * 1024
        );
        frame.delay = timing.interval ( count ? count : 1 );
        file.frames.append ( std::move ( frame ) );
        frame = {};
        seen = count = 0;
    };
    const QByteArrayView prefix ( "\0\0\1", 3 );
    for ( int i = 0; !stream.empty (); ++i )
    {
        require ( i < 65536 && stream.size () >= 3 );
        // The first NAL has no start code. Subsequent start codes may have a leading zero.
        const qsizetype next = stream.indexOf ( prefix, 2 );
        auto            nal  = next < 0 ? stream : stream.first ( next );
        stream               = next < 0 ? QByteArrayView{} : stream.sliced ( next + 3 );
        if ( next >= 0 )
            require ( !stream.empty () );
        while ( !nal.empty () && !nal.back () )
            nal.chop ( 1 );
        require ( nal.size () >= 3 && nal.size () <= MaxNalBytes );
        const unsigned first = quint8 ( nal[ 0 ] ), second = quint8 ( nal[ 1 ] );
        require ( !( first & 0x81 ) && ( second == 1 || ( second == 9 && file.auxiliary ) ) );
        const unsigned type = first >> 1, layer = second >> 3, mask = 1u << layer;
        const bool     slice = type <= 9 || ( type >= 16 && type <= 21 );
        const bool     start = slice && ( quint8 ( nal[ 2 ] ) & 0x80 );
        if ( ( seen & mask ) && ( start || type == 34 || type == 39 ) )
            finish ();
        if ( type == 39 && !layer && timing.denominator )
        {
            if ( const auto d = duration ( nal.sliced ( 2 ) ) )
            {
                require ( !count );
                count = d;
            }
        }
        else if ( slice || type == 34 )
        {
            if ( slice )
            {
                require ( start || ( seen & mask ) );
                require ( !file.frames.isEmpty () || type >= 16 );
                seen |= mask;
            }
            auto& list = frame.units[ layer ];
            require ( list.size () < 1024 );
            list.append ( nal );
        }
        else
        {
            require ( type >= 35 && type <= 40 ); // forbid replacement VPS/SPS or private units
        }
    }
    finish ();
    require ( !timing.denominator || file.frames.size () > 1 );
}
} // namespace

QByteArray vps ()
{
    Writer w;
    w.u ( 0x0c01, 16 );
    w.u ( 0xffff, 16 ); // VPS id 0, one layer, temporal nesting
    w.profile ();
    w.ordering ();
    w.u ( 0, 6 );
    w.ue ( 0 );
    w.u ( 0 );
    w.u ( 0 );
    return w.nal ( 32 );
}

bool File::parse ( QByteArray input )
{
    try
    {
        require ( input.size () <= MaxBytes );
        storage = std::move ( input );
        Cursor header{ storage };
        require ( header.take ( 4 ) == QByteArrayView ( "BPG\xfb", 4 ) );
        const unsigned flags = header.byte (), options = header.byte ();
        const unsigned format = flags >> 5;
        alpha                 = flags & 16;
        auxiliary             = alpha || ( options & 4 );
        premultiplied         = alpha && ( options & 4 );
        limited               = options & 2;
        depth                 = 8 + ( flags & 15 );
        matrix                = options >> 4;
        cosited               = format >= 4;
        chroma                = int ( cosited ? format - 3 : format );
        require ( format <= 5 && depth <= 14 && matrix <= 4 && ( chroma || !matrix ) );
        const int width = int ( header.number ( MaxSide ) ), height = int ( header.number ( MaxSide ) );
        size = { width, height };
        require ( validSize ( size ) );
        const unsigned length = header.number ( MaxBytes );
        Timing         timing;
        if ( options & 8 )
            extensions ( Cursor{ header.block ( 8 * 1024 * 1024 ) }, *this, timing );
        require ( bool ( options & 1 ) == bool ( timing.denominator ) );
        Cursor picture{ length ? header.take ( length ) : header.rest };
        if ( auxiliary )
            sps[ 1 ] = makeSps ( picture, size, 0, depth );
        sps[ 0 ] = makeSps ( picture, size, chroma, depth );
        index ( *this, picture.rest, timing );
        return true;
    }
    catch ( Invalid& )
    {
        return false;
    }
}
} // namespace bpg
