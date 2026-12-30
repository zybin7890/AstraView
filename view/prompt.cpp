// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#include "prompt.h"

#include <QHash>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QtEndian>
#include <zlib.h>

namespace view
{
QString PromptStage::asText () const
{
    QString text = positive;
    if ( !negative.isEmpty () )
        text += "\nNegative prompt: " + negative;
    QStringList options;
    for ( const auto& [ key, value ] : fields )
    {
        auto token = value;
        if ( value.contains ( ',' ) || value.contains ( '"' ) || value.contains ( '\n' ) )
        {
            const auto quoted = QJsonDocument ( QJsonArray{ value } ).toJson ( QJsonDocument::Compact );
            token             = QString::fromUtf8 ( quoted.constData () + 1, quoted.size () - 2 );
        }
        options.append ( key + ": " + token );
    }
    if ( !options.isEmpty () )
        text += "\n" + options.join ( ", " );
    return text.trimmed ();
}
qsizetype PromptData::bytes () const
{
    auto size = source.size () + raw.size ();
    for ( const auto& s : stages )
    {
        size += s.title.size () + s.positive.size () + s.negative.size ();
        for ( const auto& [ key, value ] : s.fields )
            size += key.size () + value.size ();
    }
    return size * qsizetype ( sizeof ( QChar ) );
}

namespace
{
using Tags                 = QHash<QByteArray, QString>;
constexpr qsizetype budget = 2 * 1024 * 1024;

QByteArray unpack ( QByteArrayView input, qsizetype& remaining )
{
    z_stream stream{};
    if ( inflateInit ( &stream ) != Z_OK )
        return {};
    const auto cleanup = qScopeGuard (
        [ & ]
        {
            inflateEnd ( &stream );
        }
    );
    stream.next_in  = reinterpret_cast<Bytef*> ( const_cast<char*> ( input.data () ) );
    stream.avail_in = uInt ( input.size () );
    QByteArray result;
    Bytef      block[ 16384 ];
    while ( remaining > 0 )
    {
        stream.next_out   = block;
        stream.avail_out  = sizeof ( block );
        int        status = inflate ( &stream, Z_NO_FLUSH );
        const auto got    = qsizetype ( sizeof ( block ) - stream.avail_out );
        remaining -= got;
        if ( remaining < 0 )
            return {};
        result.append ( reinterpret_cast<const char*> ( block ), got );
        if ( status == Z_STREAM_END )
            return stream.avail_in == 0 ? result : QByteArray{};
        if ( status != Z_OK || !got )
            return {};
    }
    return {};
}

// Decode the PNG text chunks directly. A generic image-description field may
// lose line breaks, normalize punctuation or omit text after the image data.
void readText ( Tags& fields, QByteArrayView type, QByteArrayView payload, qsizetype& remaining )
{
    auto divider = payload.indexOf ( '\0' );
    if ( divider <= 0 || divider > 79 )
        return;
    const auto key = payload.first ( divider ).toByteArray ().toLower ();
    if ( key != "parameters" && key != "prompt" && key != "workflow" && key != "software" && key != "comment"
         && key != "description" )
        return;
    auto text       = payload.sliced ( divider + 1 );
    bool compressed = type == "zTXt";
    if ( type == "iTXt" )
    {
        if ( text.size () < 4 || ( text[ 0 ] != 0 && text[ 0 ] != 1 ) || text[ 1 ] != 0 )
            return;
        compressed = text[ 0 ] != 0;
        text       = text.sliced ( 2 );
        for ( int i = 0; i != 2; ++i )
        {
            const auto end = text.indexOf ( '\0' );
            if ( end < 0 )
                return;
            text = text.sliced ( end + 1 );
        }
    }
    else if ( compressed )
    {
        if ( text.isEmpty () || text[ 0 ] != 0 )
            return;
        text = text.sliced ( 1 );
    }
    QByteArray expanded;
    if ( compressed )
    {
        expanded = unpack ( text, remaining );
        text     = expanded;
    }
    else
    {
        remaining -= text.size ();
        if ( remaining < 0 )
            return;
    }
    if ( text.isEmpty () || text.contains ( '\0' ) )
        return;
    // Some nonconforming tEXt writers use UTF-8 even for international text.
    if ( type == "iTXt" && !text.isValidUtf8 () )
        return;
    fields.insert ( key, text.isValidUtf8 () ? QString::fromUtf8 ( text ) : QString::fromLatin1 ( text ) );
}

void chunks ( QIODevice& file, bool png, Tags& fields, QString& comment )
{
    if ( file.isSequential () )
        return;
    const auto saved = file.pos (), size = file.size ();
    if ( saved < 0 || size < 12 )
        return;
    const auto cleanup = qScopeGuard (
        [ & ]
        {
            file.seek ( saved );
        }
    );
    qsizetype compressedBudget = budget, remaining = budget;
    qint64    at = png ? 8 : 12;
    // Seek past IDAT / VP8 rather than reading pixel data into memory again.
    for ( int i = 0; i < 16384 && at <= size - 8 && compressedBudget > 0 && remaining > 0; ++i )
    {
        if ( !file.seek ( at ) )
            break;
        const auto prefix = file.read ( 8 );
        if ( prefix.size () != 8 )
            break;
        const qint64 count = png ? qFromBigEndian<quint32> ( prefix.constData () )
                                 : qFromLittleEndian<quint32> ( prefix.constData () + 4 );
        const auto   type  = QByteArrayView ( prefix ).sliced ( png ? 4 : 0, 4 );
        if ( png && type == "IEND" )
            break;
        const qint64 next = at + 8 + count + ( png ? 4 : ( count & 1 ) );
        if ( next > size )
            break;
        at              = next;
        const bool exif = png ? type == "eXIf" : type == "EXIF";
        const bool text = png && ( type == "tEXt" || type == "iTXt" || type == "zTXt" );
        if ( ( !exif && !text ) || count == 0 || count > compressedBudget )
            continue;
        compressedBudget -= count;
        const auto data = file.read ( count );
        if ( data.size () != count )
            break;
        if ( png )
        {
            const auto suffix = file.read ( 4 );
            auto       crc    = crc32 ( 0, reinterpret_cast<const Bytef*> ( type.data () ), 4 );
            crc               = crc32 ( crc, reinterpret_cast<const Bytef*> ( data.constData () ), uInt ( count ) );
            if ( suffix.size () != 4 || crc != qFromBigEndian<quint32> ( suffix.constData () ) )
                continue;
        }
        if ( text )
            readText ( fields, type, data, remaining );
        else
        {
            auto metadata = QByteArrayView ( data );
            if ( metadata.startsWith ( QByteArrayView ( "Exif\0\0", 6 ) ) )
                metadata = metadata.sliced ( 6 );
            comment = promptComment ( metadata );
        }
    }
}

QList<QPair<QString, QString>> options ( QStringView line )
{
    // A1111 uses JSON-style quoting for values containing embedded commas.
    QList<QPair<QString, QString>> result;
    qsizetype                      start  = 0;
    bool                           quoted = false, escape = false;
    for ( qsizetype pos = 0; pos <= line.size () && result.size () < 128; ++pos )
    {
        if ( pos < line.size () )
        {
            const auto c = line[ pos ];
            if ( escape )
            {
                escape = false;
                continue;
            }
            if ( quoted && c == '\\' )
            {
                escape = true;
                continue;
            }
            if ( c == '"' )
            {
                quoted = !quoted;
                continue;
            }
            if ( c != ',' || quoted )
                continue;
        }
        auto item  = line.sliced ( start, pos - start ).trimmed ();
        start      = pos + 1;
        auto colon = item.indexOf ( ':' );
        if ( colon <= 0 || colon > 80 )
            continue;
        auto key   = item.first ( colon ).trimmed ().toString ();
        auto value = item.sliced ( colon + 1 ).trimmed ().toString ();
        if ( value.startsWith ( '"' ) && value.endsWith ( '"' ) )
        {
            const auto array = QJsonDocument::fromJson ( "[" + value.toUtf8 () + "]" ).array ();
            if ( array.size () == 1 && array.first ().isString () )
                value = array.first ().toString ();
        }
        if ( !key.isEmpty () && !value.isEmpty () )
            result.append ( { key, value } );
    }
    return result;
}

PromptData parameters ( const QString& raw, bool explicitTag )
{
    if ( raw.isEmpty () )
        return {};
    QString text = raw.trimmed ();
    text.replace ( "\r\n", "\n" );
    text.replace ( '\r', '\n' );
    PromptStage                     stage;
    auto                            last = text.lastIndexOf ( '\n' ) + 1;
    static const QRegularExpression start (
        R"(^\h*(?:Steps|Sampler|Seed|CFG scale|Size):)",
        QRegularExpression::CaseInsensitiveOption
    );
    if ( start.match ( text.mid ( last ) ).hasMatch () )
    {
        auto fields = options ( QStringView ( text ).sliced ( last ) );
        if ( fields.size () >= 2 )
        {
            stage.fields = std::move ( fields );
            text.truncate ( last );
        }
    }
    static const QRegularExpression negative (
        R"((?:^|\n)\h*Negative prompt:\h*)",
        QRegularExpression::CaseInsensitiveOption
    );
    auto match = negative.match ( text );
    if ( match.hasMatch () )
    {
        stage.negative = text.mid ( match.capturedEnd () ).trimmed ();
        text.truncate ( match.capturedStart () );
    }
    if ( !explicitTag && stage.fields.isEmpty () )
        return {};
    stage.positive = text.trimmed ();
    if ( stage.positive.isEmpty () && stage.negative.isEmpty () )
        return {};
    return { explicitTag ? "Stable Diffusion · PNG 参数" : "Stable Diffusion · EXIF", raw, { stage } };
}

PromptData novelAi ( const Tags& fields )
{
    if ( !fields.value ( "software" ).startsWith ( "NovelAI", Qt::CaseInsensitive ) )
        return {};
    auto        raw  = fields.value ( "comment" );
    const auto  data = QJsonDocument::fromJson ( raw.toUtf8 () ).object ();
    PromptStage stage;
    stage.positive = data.value ( "prompt" ).toString ( fields.value ( "description" ) );
    stage.negative = data.value ( "uc" ).toString ();
    if ( stage.positive.isEmpty () )
        return {};
    for ( auto key : { "steps", "sampler", "scale", "seed", "width", "height", "noise_schedule" } )
    {
        const auto value = data.value ( key );
        if ( value.isString () || value.isDouble () )
            stage.fields.append ( { key, value.toVariant ().toString () } );
    }
    return { "NovelAI", raw.isEmpty () ? stage.positive : raw, { stage } };
}
} // namespace

PromptData readPrompts ( QIODevice& file, QByteArrayView header )
{
    Tags    fields;
    QString comment;
    if ( header.startsWith ( "\x89PNG\r\n\x1a\n" ) )
        chunks ( file, true, fields, comment );
    else if ( header.size () >= 12 && header.startsWith ( "RIFF" ) && header.sliced ( 8, 4 ) == "WEBP" )
        chunks ( file, false, fields, comment );
    else if ( header.startsWith ( "\xff\xd8" ) )
        comment = promptComment ( header );
    else
        return {};
    if ( auto data = parameters ( fields.value ( "parameters" ), true ); !data.empty () )
        return data;
    for ( bool workflow : { false, true } )
    {
        const auto raw = fields.value ( workflow ? "workflow" : "prompt" );
        if ( raw.isEmpty () )
            continue;
        if ( auto data = comfyPrompts ( raw, workflow ); !data.empty () )
            return data;
    }
    if ( auto data = novelAi ( fields ); !data.empty () )
        return data;
    if ( comment.startsWith ( "prompt:" ) )
        return comfyPrompts ( comment.mid ( 7 ), false );
    return parameters ( comment, false );
}
} // namespace view
