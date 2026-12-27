#include "source.h"

#include "artwork.h"
#include "floattiff.h"
#include "rasters.h"

#include <algorithm>
#include <QBuffer>
#include <QColorSpace>
#include <QCoreApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QImageReader>
#include <QImageWriter>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QtPlugin>

Q_IMPORT_PLUGIN ( AstraRasterFormats )
#ifdef Q_OS_LINUX
#include "../codecs/dds.h"
#include "../codecs/raw/nativeraw.h"

#include <QTransform>
Q_IMPORT_PLUGIN ( AstraBpgPlugin )
Q_IMPORT_PLUGIN ( AstraJxrPlugin )
#ifdef ASTRA_VIEW_HEIF_GAIN
#include "../codecs/heif/brand.h"
Q_IMPORT_PLUGIN ( AstraHeifPlugin )
#endif
#endif

namespace view
{
ArchivePassword::ArchivePassword ( const QString& value )
    : bytes ( value.toUtf8 () )
{
    static std::atomic<quint64> counter{};
    session = ++counter;
}
ArchivePassword::~ArchivePassword ()
{
    if ( !bytes.isEmpty () )
    {
        volatile char* p = bytes.data ();
        for ( qsizetype i = 0; i < bytes.size (); ++i )
            p[ i ] = 0;
    }
}

QString Entry::label () const
{
    if ( clipboard () )
        return QStringLiteral ( "剪贴板.png" );
    return QFileInfo ( QDir::fromNativeSeparators ( inArchive () ? member : path ) ).fileName ();
}
QString Entry::location () const
{
    if ( clipboard () )
        return QStringLiteral ( "剪贴板" );
    return QDir::toNativeSeparators ( path ) + ( inArchive () ? QStringLiteral ( "  ›  " ) + member : QString{} );
}
QString Entry::key () const
{
    return path + QChar ( 0 ) + member + QChar ( 0 ) + QString::number ( bytes ) + QChar ( 0 )
         + QString::number ( modified.toMSecsSinceEpoch () ) + QChar ( 0 ) + QString::number ( memory.cacheKey () )
         + QChar ( 0 ) + QString::number ( password ? password->session : 0 ) + QChar ( 0 ) + QString::number ( page );
}
int Photo::cost () const
{
    auto bytes = image.sizeInBytes () + compressed.size () + exif.size () + prompts.bytes ();
#ifdef ASTRA_VIEW_GAINMAP
    bytes += hdrSource.sizeInBytes () + gain.cost ( image );
#endif
    return qMax ( 1, int ( bytes / 1024 ) );
}
int Collection::currentIndex () const
{
    if ( entries.isEmpty () )
        return -1;
    if ( !selectedKey.isEmpty () )
    {
        for ( int i = 0; i < entries.size (); ++i )
            if ( entries[ i ].key () == selectedKey )
                return i;
    }
    return 0;
}

QString codecPath ()
{
#ifdef Q_OS_WIN
    const QString bundled = QCoreApplication::applicationDirPath () + "/7z.exe";
    if ( QFileInfo::exists ( bundled ) )
        return bundled;
    return QStandardPaths::findExecutable (
        "7z.exe",
        { qEnvironmentVariable ( "ProgramFiles" ) + "/7-Zip", qEnvironmentVariable ( "ProgramW6432" ) + "/7-Zip" }
    );
#else
    auto codec = QStandardPaths::findExecutable ( "7zz" );
    return codec.isEmpty () ? QStandardPaths::findExecutable ( "7z" ) : codec;
#endif
}

#ifdef Q_OS_LINUX
static const QStringList cameraFormats{
    "cr2",
    "cr3",
    "nef",
    "nrw",
    "arw",
    "sr2",
    "srf",
    "dng",
    "orf",
    "raf",
    "rw2",
    "pef",
    "srw",
    "raw",
    "rwl",
    "3fr",
    "erf",
    "kdc",
    "dcr",
    "mos",
    "mrw",
    "crw"
};
#endif
QStringList imageExtensions ()
{
    static const QStringList extensions = []
    {
        QStringList out;
        for ( const auto& name : QImageReader::supportedImageFormats () )
            out << QString::fromLatin1 ( name ).toLower ();
        if ( out.contains ( "jpeg" ) )
            out << "jpg" << "jpe" << "jfif";
        if ( out.contains ( "tiff" ) )
            out << "tif";
        if ( out.contains ( "heif" ) )
            out << "heic";
        if ( out.contains ( "png" ) )
            out << "apng";
#ifdef Q_OS_LINUX
        out << "dds" << cameraFormats;
#ifdef ASTRA_VIEW_HEIF_GAIN
        out.removeAll ( "astra-heif" );
#endif
#endif
        out << "psd" << "psb" << "clip";
        out.removeDuplicates ();
        out.sort ();
        return out;
    }();
    return extensions;
}
QStringList archiveExtensions ()
{
    return { "zip", "cbz", "7z", "cb7", "rar", "cbr", "tar", "cbt" };
}
QStringList writeFormats ()
{
    QStringList out;
    const auto  supported = QImageWriter::supportedImageFormats ();
    for ( const auto& fmt : { "png", "jpg", "webp", "tiff", "bmp", "avif", "heif" } )
        if ( supported.contains ( fmt ) )
            out << fmt;
    return out;
}
bool supported ( const QString& path )
{
    return imageExtensions ().contains ( QFileInfo ( path ).suffix ().toLower () );
}
bool archiveFile ( const QString& path )
{
    return archiveExtensions ().contains ( QFileInfo ( path ).suffix ().toLower () );
}
QString dialogFilter ()
{
    const auto images   = imageExtensions ().join ( " *." );
    const auto archives = archiveExtensions ().join ( " *." );
    return QString ( "图片与压缩包 (*.%1 *.%2);;图片 (*.%1);;压缩包 (*.%2);;所有文件 (*)" ).arg ( images, archives );
}
QString displaySize ( qint64 size )
{
    if ( size < 0 )
        return QStringLiteral ( "未知" );
    return QLocale::c ().formattedDataSize ( size, 1, QLocale::DataSizeTraditionalFormat );
}

namespace
{
constexpr qint64 maxMemberSize = 192LL * 1024 * 1024;
struct CodecResult
{
    QByteArray bytes;
    QString    error;
    bool       locked = false;
};
CodecResult runCodec ( const QStringList& args, qint64 limit, const Cancel& cancel, const Secret& password = {} )
{
    const auto exe = codecPath ();
    if ( exe.isEmpty () )
        return { {}, "压缩包阅读需要 7-Zip，请检查安装。" };
    QProcess proc;
    if ( !password )
        proc.setStandardInputFile ( QProcess::nullDevice () );
    proc.setWorkingDirectory ( QCoreApplication::applicationDirPath () );
    proc.start ( exe, args, password ? QIODevice::ReadWrite : QIODevice::ReadOnly );
    if ( !proc.waitForStarted ( 4000 ) )
        return { {}, "无法启动 7-Zip。" };
    if ( password )
    {
        // The codec requests the password on its private stdin. No shell, arguments or temp files.
        proc.write ( password->bytes.constData (), password->bytes.size () );
        proc.write ( "\n", 1 );
        proc.closeWriteChannel ();
    }
    QElapsedTimer elapsed;
    elapsed.start ();
    QByteArray result;
    bool       authPrompt = false;
    auto       inspect    = [ & ] ( const QByteArray& diagnostic )
    {
        if ( diagnostic.contains ( "Enter password" ) || diagnostic.contains ( "Wrong password" )
             || diagnostic.contains ( "encrypted archive" ) || diagnostic.contains ( "encrypted file" ) )
            authPrompt = true;
    };
    while ( proc.state () != QProcess::NotRunning )
    {
        proc.waitForReadyRead ( 30 );
        inspect ( proc.readAllStandardError () );
        result.append ( proc.readAllStandardOutput () );
        if ( cancelled ( cancel ) || result.size () > limit || elapsed.elapsed () > 30000 )
        {
            proc.kill ();
            proc.waitForFinished ( 1000 );
            return { {}, cancelled ( cancel ) ? "已取消" : "压缩包读取超时或数据过大。" };
        }
    }
    result.append ( proc.readAllStandardOutput () );
    inspect ( proc.readAllStandardError () );
    if ( proc.exitStatus () != QProcess::NormalExit || proc.exitCode () != 0 || result.size () > limit )
    {
        if ( args.first () == "l" )
            inspect ( result );
        if ( authPrompt )
            return { {}, password ? "密码不正确或加密文件已损坏。" : "此压缩包需要密码。", true };
        return { {}, "无法读取压缩包，可能已损坏或格式不受支持。" };
    }
    return { std::move ( result ), {} };
}
void listArchive ( Collection& out, const QFileInfo& file, const Cancel& cancel, const Passwords& passwords )
{
    const QString path     = file.absoluteFilePath ();
    const auto    password = passwords.value ( path );
    auto          result =
        runCodec ( { "l", "-slt", "-ba", "-sccUTF-8", "-bsp0", "--", path }, 16LL * 1024 * 1024, cancel, password );
    if ( result.locked && out.lockedArchive.isEmpty () && ( !passwords.contains ( path ) || password ) )
        out.lockedArchive = path;
    if ( !result.error.isEmpty () )
    {
        out.error = result.error;
        return;
    }
    QString         member;
    QDateTime       date;
    qint64          size      = -1;
    bool            skip      = false;
    bool            encrypted = false, verified = false;
    const qsizetype initialCount = out.entries.size ();
    qsizetype       start        = 0;
    auto&           data         = result.bytes;
    data.append ( "\n\n" );
    while ( start < data.size () )
    {
        if ( cancelled ( cancel ) )
            return;
        auto end = data.indexOf ( '\n', start );
        if ( end < 0 )
            break;
        auto line = QString::fromUtf8 ( data.constData () + start, end - start );
        if ( line.endsWith ( '\r' ) )
            line.chop ( 1 );
        start = end + 1;
        if ( line.isEmpty () )
        {
            // No member ever becomes a disk path. Reject list-file syntax and ambiguous data.
            if ( !skip && size >= 0 && size <= maxMemberSize && !member.isEmpty () && !member.startsWith ( '@' )
                 && !member.contains ( QChar ( 0 ) ) && supported ( member ) )
            {
                if ( encrypted && !password )
                {
                    if ( !passwords.contains ( path ) && out.lockedArchive.isEmpty () )
                        out.lockedArchive = path;
                    out.error = "已跳过需要密码的图片。";
                }
                else
                {
                    if ( encrypted && !verified )
                    {
                        const auto check = runCodec (
                            { "t", "-spd", "-ssc", "-sccUTF-8", "-bso2", "-bse2", "-bsp0", "--", path, member },
                            65536,
                            cancel,
                            password
                        );
                        if ( !check.error.isEmpty () )
                        {
                            if ( check.locked && out.lockedArchive.isEmpty () )
                                out.lockedArchive = path;
                            out.entries.resize ( initialCount );
                            out.error = check.error;
                            return;
                        }
                        verified = true;
                    }
                    out.entries.push_back (
                        { path, member, size, date.isValid () ? date : file.lastModified (), {}, password }
                    );
                }
            }
            skip      = false;
            encrypted = false;
            size      = -1;
            member.clear ();
            date = {};
        }
        else if ( line.startsWith ( "Path = " ) )
        {
            if ( !member.isEmpty () )
                skip = true;
            member = line.mid ( 7 );
        }
        else if ( line == "Folder = +" || line.startsWith ( "Symbolic Link = " ) || line.startsWith ( "Hard Link = " ) )
        {
            skip = true;
        }
        else if ( line == "Encrypted = +" )
        {
            encrypted = true;
        }
        else if ( line.startsWith ( "Size = " ) )
        {
            bool ok = false;
            size    = line.mid ( 7 ).toLongLong ( &ok );
            if ( !ok )
                skip = true;
        }
        else if ( line.startsWith ( "Modified = " ) )
        {
            date = QDateTime::fromString ( line.mid ( 11, 19 ), "yyyy-MM-dd HH:mm:ss" );
        }
    }
}
int naturalCompare ( QStringView a, QStringView b )
{
    // Numeric filenames use natural order even on Linux systems using the C locale.
    qsizetype i = 0, j = 0;
    while ( i < a.size () && j < b.size () )
    {
        if ( a[ i ].isDigit () && b[ j ].isDigit () )
        {
            qsizetype ia = i, jb = j;
            while ( i < a.size () && a[ i ].isDigit () )
                ++i;
            while ( j < b.size () && b[ j ].isDigit () )
                ++j;
            while ( ia < i && a[ ia ] == '0' )
                ++ia;
            while ( jb < j && b[ jb ] == '0' )
                ++jb;
            if ( i - ia != j - jb )
                return i - ia < j - jb ? -1 : 1;
            const auto cmp = a.mid ( ia, i - ia ).compare ( b.mid ( jb, j - jb ) );
            if ( cmp != 0 )
                return cmp;
        }
        else
        {
            auto ac = a[ i++ ].toCaseFolded (), bc = b[ j++ ].toCaseFolded ();
            if ( ac != bc )
                return ac < bc ? -1 : 1;
        }
    }
    if ( i != a.size () || j != b.size () )
        return i == a.size () ? -1 : 1;
    return a.compare ( b );
}
} // namespace

void sortEntries ( QList<Entry>& entries, Sort sort, bool descending )
{
    QHash<QString, QDateTime> created;
    if ( sort == Sort::Created )
        for ( const auto& e : std::as_const ( entries ) )
            if ( !created.contains ( e.path ) )
                created.insert ( e.path, QFileInfo ( e.path ).birthTime () );
    std::stable_sort (
        entries.begin (),
        entries.end (),
        [ & ] ( const Entry& a, const Entry& b )
        {
            const auto& an  = a.inArchive () ? a.member : a.path;
            const auto& bn  = b.inArchive () ? b.member : b.path;
            auto        cmp = [] ( const auto& lhs, const auto& rhs )
            {
                return lhs < rhs ? -1 : lhs > rhs ? 1 : 0;
            };
            int order = 0;
            switch ( sort )
            {
            case Sort::Name:
                break;
            case Sort::Date:
                order = cmp ( a.modified, b.modified );
                break;
            case Sort::Size:
                order = cmp ( a.bytes, b.bytes );
                break;
            case Sort::Created:
                order = cmp ( created.value ( a.path ), created.value ( b.path ) );
                break;
            case Sort::Type:
                order =
                    QString::compare ( QFileInfo ( an ).suffix (), QFileInfo ( bn ).suffix (), Qt::CaseInsensitive );
                break;
            }
            if ( !order && ( a.inArchive () || b.inArchive () ) )
                order = naturalCompare ( a.path, b.path );
            if ( !order )
                order = naturalCompare ( an, bn );
            return descending ? order > 0 : order < 0;
        }
    );
}

Collection scan ( const QStringList& paths, bool recursive, const Cancel& cancel, const Passwords& passwords )
{
    Collection    out;
    QSet<QString> seen;
    auto          append = [ & ] ( const QFileInfo& info, bool selected )
    {
        const auto path = info.absoluteFilePath ();
        if ( seen.contains ( path ) )
            return;
        seen.insert ( path );
        const Entry entry{ path, {}, info.size (), info.lastModified (), {} };
        if ( selected )
            out.selectedKey = entry.key ();
        out.entries.push_back ( entry );
    };
    for ( auto& input : paths )
    {
        if ( cancelled ( cancel ) )
        {
            out.cancelled = true;
            break;
        }
        auto info = QFileInfo ( input );
        if ( !info.exists () )
        {
            out.error = "找不到文件或文件夹。";
            continue;
        }
        const bool folder = info.isDir ();
        if ( !folder && archiveFile ( input ) )
        {
            listArchive ( out, info, cancel, passwords );
            continue;
        }
        if ( !folder && !info.isFile () )
            continue;
        if ( !folder && ( paths.size () > 1 || !supported ( input ) ) )
        {
            if ( supported ( input ) || QImageReader ( info.absoluteFilePath () ).canRead () )
                append ( info, false );
            else
                out.error = "无法识别图片格式。";
            continue;
        }
        if ( !folder )
            append ( info, true );
        QDirIterator it (
            folder ? info.absoluteFilePath () : info.absolutePath (),
            QDir::Files | QDir::Readable,
            recursive && folder ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags
        );
        while ( it.hasNext () )
        {
            if ( cancelled ( cancel ) )
            {
                out.cancelled = true;
                break;
            }
            auto next = it.nextFileInfo ();
            if ( supported ( next.fileName () ) )
                append ( next, false );
        }
    }
    if ( out.entries.isEmpty () && out.error.isEmpty () )
        out.error = "这里没有可显示的图片。";
    return out;
}

static void normalizeColor ( Photo& out, bool manageColor )
{
    out.image.setDevicePixelRatio ( 1.0 );
    const auto color = out.image.colorSpace ();
    out.profile      = color.description ();
    if ( manageColor && color.isValid () && color != QColorSpace::SRgb )
    {
        auto srgb = out.image.convertedToColorSpace ( QColorSpace::SRgb );
        if ( !srgb.isNull () )
            out.image = std::move ( srgb );
    }
}
#ifdef ASTRA_VIEW_GAINMAP
static Photo displayHdr ( Photo out, int thumbSide, const Cancel& cancel )
{
    auto encoded = std::move ( out.image );
    encoded.setDevicePixelRatio ( 1.0 );
    out.image = hdr::convert ( encoded, out.mapping, hdr::Output::Sdr, cancel.get () );
    if ( out.image.isNull () )
    {
        out.error = cancelled ( cancel ) ? "已取消" : "无法为 HDR 图片分配显示内存。";
        return out;
    }
    if ( !thumbSide )
    {
        out.profile = hdr::description ( encoded );
        out.meta.emplaceBack ( "HDR 输入", out.profile );
        out.meta.emplaceBack ( "显示转换", "SDR · sRGB" );
        out.hdrSource = std::move ( encoded );
    }
    return out;
}
#endif
static Photo loadPhoto (
    const Entry&  entry,
    bool          manageColor,
    int           thumbSide,
    const Cancel& cancel,
    bool          autoRotate,
    bool          floatOriginal
)
{
    Photo out;
    if ( cancelled ( cancel ) )
        return out;
    if ( entry.clipboard () )
    {
        out.image = entry.memory;
        if ( thumbSide > 0 )
            out.image = out.image.scaled ( thumbSide, thumbSide, Qt::KeepAspectRatio, Qt::SmoothTransformation );
        out.profile = out.image.colorSpace ().description ();
        out.format  = "剪贴板";
        return out;
    }
    QFile      file ( entry.path );
    QBuffer    stream;
    QIODevice* device = &file;
    if ( entry.inArchive () )
    {
        auto data = runCodec (
            { "x",
                "-so",
                "-spd",
                "-ssc",
                "-y",
                "-sccUTF-8",
                "-bso2",
                "-bse2",
                "-bsp0",
                "--",
                entry.path,
                entry.member },
            maxMemberSize,
            cancel,
            entry.password
        );
        if ( !data.error.isEmpty () )
        {
            out.error = data.error;
#ifdef Q_OS_LINUX
            const auto extension = QFileInfo ( entry.path ).suffix ().toLower ();
            if ( !data.locked && !cancelled ( cancel ) && ( extension == "rar" || extension == "cbr" ) )
                out.error += "  Debian 的压缩 RAR / CBR 文件可能需要 7zip-rar。";
#endif
            return out;
        }
        if ( data.bytes.size () != entry.bytes )
        {
            out.error = "压缩包内同名文件或数据长度有误。";
            return out;
        }
        stream.setData ( data.bytes );
        device = &stream;
    }
    if ( !device->open ( QIODevice::ReadOnly ) )
    {
        out.error = "无法打开文件，可能已被移动或正在使用。";
        return out;
    }
    auto       signature = device->peek ( 8 );
    const auto suffix    = QFileInfo ( entry.label () ).suffix ().toLower ();
    if ( suffix == "tif" || suffix == "tiff" )
    {
        if ( !entry.page && ( signature.startsWith ( "II" ) || signature.startsWith ( "MM" ) )
             && readFloatTiff ( *device, out, floatOriginal, autoRotate, thumbSide, cancel ) )
            return out;
        if ( floatOriginal || !device->seek ( 0 ) )
        {
            out.error = "需要单页、未压缩的 32 位浮点 TIFF。";
            return out;
        }
    }
    else if (
        floatOriginal && ( suffix != "dng" || !( signature.startsWith ( "II" ) || signature.startsWith ( "MM" ) ) )
    )
    {
        out.error = "需要浮点 DNG 或 32 位浮点 TIFF。";
        return out;
    }

    if ( signature == "CSFCHUNK" || signature.startsWith ( "8BPS" ) )
    {
        const bool clip = signature == "CSFCHUNK";
        out.format      = clip ? "CLIP" : signature.mid ( 4, 2 ) == QByteArray ( "\x00\x02", 2 ) ? "PSB" : "PSD";
        out.image       = clip ? clipPreview ( *device, thumbSide, cancel, out.error )
                               : photoshopComposite ( *device, thumbSide, cancel, out.error );
        if ( !out.image.isNull () )
        {
            normalizeColor ( out, manageColor );
            out.meta.emplaceBack ( "图像内容", clip ? "嵌入的画布预览" : "合成图像" );
        }
        return out;
    }
    // Qt may prefer the system QOI plugin over our static handler. Use our
    // strict run length and end marker checks consistently for files and CBZ.
    if ( signature.startsWith ( "qoif" ) )
    {
        std::unique_ptr<QImageIOHandler> reader ( qoiReader () );
        reader->setDevice ( device );
        out.format = "QOI";
        if ( !reader->read ( &out.image ) )
        {
            out.error = "QOI 图片损坏或无法分配图像内存。";
            return out;
        }
        if ( thumbSide > 0 && qMax ( out.image.width (), out.image.height () ) > thumbSide )
            out.image = out.image.scaled ( thumbSide, thumbSide, Qt::KeepAspectRatio, Qt::SmoothTransformation );
        normalizeColor ( out, manageColor );
        return out;
    }
#ifdef Q_OS_LINUX
    // KImageFormats also advertises DDS, but may truncate RGB565 or reject
    // BC6H/BC7. Use one decoder for ordinary files and in-memory archive members.
    if ( signature.startsWith ( "DDS " ) )
    {
        out.format          = "DDS";
        const qint64 length = device->size ();
        if ( length < 128 || length > ( 256LL << 20 ) )
        {
            out.error = "DDS 文件头不完整或文件超过 256 MiB。";
            return out;
        }
        const auto data = entry.inArchive () ? stream.data () : device->read ( length );
        if ( cancelled ( cancel ) )
            return {};
        Dds dds;
        if ( data.size () != length || dds.parse ( data ).isEmpty () || !dds.read ( data, out.image ) )
        {
            out.error = "DDS 图片损坏、格式不支持或无法分配图像内存。";
            return out;
        }
        if ( thumbSide > 0 && qMax ( out.image.width (), out.image.height () ) > thumbSide )
            out.image = out.image.scaled ( thumbSide, thumbSide, Qt::KeepAspectRatio, Qt::SmoothTransformation );
#ifdef ASTRA_VIEW_GAINMAP
        if ( dds.isBc6 () )
            return displayHdr ( std::move ( out ), thumbSide, cancel );
#endif
        normalizeColor ( out, manageColor );
        return out;
    }
#endif
    QByteArray header = thumbSide > 0 ? QByteArray{} : device->peek ( 512 * 1024 );
#ifdef ASTRA_VIEW_GAINMAP
    const bool jpeg = !entry.page && signature.startsWith ( "\xff\xd8" );
    if ( jpeg && thumbSide > 0 && autoRotate )
        header = device->peek ( 64 * 1024 );
    const bool checkGain = jpeg
                        && ( header.contains ( QByteArrayView ( "MPF\0", 4 ) )
                             || header.contains ( "http://ns.adobe.com/hdr-gain-map/1.0/" ) );
#endif
    // Archive members are byte streams. Give name-sensitive handlers (RAW, TGA)
    // the same extension hint that a QFile supplies, while keeping sniffing on.
    auto hint = suffix.toLatin1 ();
#ifdef Q_OS_LINUX
#ifdef ASTRA_VIEW_HEIF_GAIN
    // KImageFormats also advertises HEIF but does not expose auxiliary
    // planes. Select our reader by content on both QFile and QBuffer.
    const auto brand = signature.mid ( 4 ) == "ftyp" ? isoPhotoBrand ( device ) : QByteArray{};
    if ( brand == "heic" || brand == "heif" )
        hint = "astra-heif";
#endif
    if ( signature.startsWith ( "BPG\xfb" ) )
        hint = "bpg";
    // The system Qt RAW plugin applies its own orientation and automatic
    // brightening. Prefer our camera settings for files and archive members.
    if ( cameraFormats.contains ( QString::fromLatin1 ( hint ) ) )
    {
        const auto length = device->size ();
        if ( length <= 0 || length > ( 256LL << 20 ) )
        {
            out.error = "RAW 图片为空或文件超过 256 MiB。";
            return out;
        }
        auto bytes = entry.inArchive () ? stream.data () : device->read ( length );
        if ( cancelled ( cancel ) )
            return {};
        if ( bytes.size () != length )
        {
            out.error = "读取 RAW 图片失败。";
            return out;
        }
        int   orientation = 0;
        QSize size;
        bool  unsupported = false;
        if ( NativeRaw::probe ( bytes, size, orientation, out.floatChannels, &unsupported ) )
        {
            out.format   = QString::fromLatin1 ( hint ).toUpper ();
            QSize target = size;
            if ( thumbSide > 0 && qMax ( size.width (), size.height () ) > thumbSide )
                target = size.scaled ( thumbSide, thumbSide, Qt::KeepAspectRatio ).expandedTo ( QSize ( 1, 1 ) );
            bool enhanced = false;
            if ( !NativeRaw::read ( bytes, size, target, out.image, floatOriginal, enhanced ) )
            {
                out.error = "RAW 图片损坏、内存不足或不支持此压缩方式。";
                return out;
            }
            if ( cancelled ( cancel ) )
                return {};
            if ( floatOriginal )
            {
                constexpr int exif[] = { 1, 2, 4, 3, 6, 7, 5, 8 };
                out.rawOrientation   = exif[ orientation & 7 ];
                return out;
            }
            if ( autoRotate && orientation )
            {
                QTransform transform;
                if ( orientation & QImageIOHandler::TransformationRotate90 )
                    transform.rotate ( 90 );
                transform.scale (
                    orientation & QImageIOHandler::TransformationMirror ? -1 : 1,
                    orientation & QImageIOHandler::TransformationFlip ? -1 : 1
                );
                out.image = out.image.transformed ( transform );
                if ( out.image.isNull () )
                {
                    out.error = "无法为旋转后的 RAW 图片分配内存。";
                    return out;
                }
            }
            if ( !thumbSide )
            {
                out.meta = readExif ( header );
                out.exif = exifPayload ( header );
                if ( enhanced )
                    out.meta.emplaceBack ( "DNG 图层", "JPEG XL 增强图" );
                if ( out.floatChannels )
                    out.meta.emplaceBack (
                        "浮点 DNG",
                        QString ( "%1 通道，可另存为原值 TIFF" ).arg ( out.floatChannels )
                    );
            }
            normalizeColor ( out, manageColor );
            return out;
        }
        // Only unknown formats may fall through. A damaged strip or rejected
        // allocation must not be retried by another handler without our limits.
        if ( floatOriginal || !unsupported || !device->seek ( 0 ) )
        {
            out.error = "RAW 图片损坏或超出解码限制。";
            return out;
        }
    }
#endif
    // Qt's built-in PNG handler takes precedence for the .png suffix. Only
    // redirect real animation streams, without touching static PNG metadata.
    if ( signature == pngSignature )
        hint = hasAnimationControl ( device ) ? QByteArray ( "apng" ) : QByteArray ( "png" );
    // HEIF metadata may live outside the header, in a separate Exif item.
    if ( !thumbSide && signature.mid ( 4 ) == "ftyp" )
    {
        device->setProperty ( "astraHeifExif", QByteArray{} );
#ifdef ASTRA_VIEW_HEIF_GAIN
        if ( !entry.page )
            device->setProperty ( "astraHeifGainXmp", QByteArray{} );
#endif
    }
    if ( !thumbSide && hint == "dng" )
    {
        device->setProperty ( "astraDngChannels", 0 );
        device->setProperty ( "astraDngEnhanced", false );
    }
    if ( floatOriginal )
        device->setProperty ( "astraDngOriginal", true );
    QImageReader reader ( device, hint );
    reader.setAutoTransform ( autoRotate );
    if ( !reader.canRead () )
    {
        if ( hint == "apng" && !( out.image = pngPoster ( device, thumbSide ) ).isNull () )
        {
            out.format = "PNG";
            normalizeColor ( out, manageColor );
            return out;
        }
        out.error = "无法解码这张图片。请检查文件格式或图像插件。";
        return out;
    }
    out.floatChannels = device->property ( "astraDngChannels" ).toInt ();
    if ( floatOriginal )
    {
        if ( !out.floatChannels )
        {
            out.error = "该文件不含可读取的浮点 DNG 样本。";
            return out;
        }
        constexpr int exif[] = { 1, 2, 4, 3, 6, 7, 5, 8 };
        out.rawOrientation   = exif[ int ( reader.transformation () ) & 7 ];
        out.image            = reader.read ();
        if ( out.image.isNull () || out.image.format () != QImage::Format_RGBX32FPx4 )
            out.error = "无法读取 DNG 浮点原值，文件损坏或所需内存超过限制。";
        else
            out.format = "DNG";
        return out;
    }
    if ( !thumbSide )
    {
        // The Qt TIFF handler seeks while probing dimensions. Query pages first.
        out.page     = entry.page;
        out.frames   = qBound ( 1, reader.imageCount (), 1000000 );
        out.animated = reader.supportsAnimation () && out.frames > 1;
    }
    if ( entry.page > 0 && !reader.jumpToImage ( entry.page ) )
    {
        out.error = "无法读取指定页面。";
        return out;
    }
    const auto size = reader.size ();
    if ( size.isValid () && qint64 ( size.width () ) * size.height () > 128LL * 1024 * 1024 )
    {
        out.error = "图片分辨率过大，无法安全载入。";
        return out;
    }
    if ( thumbSide > 0 && size.isValid () && qMax ( size.width (), size.height () ) > thumbSide )
    {
        auto target = size.scaled ( thumbSide, thumbSide, Qt::KeepAspectRatio ).expandedTo ( QSize ( 1, 1 ) );
        reader.setScaledSize ( target );
    }
    out.format = QString::fromLatin1 ( reader.format () ).toUpper ();
#if defined( Q_OS_LINUX ) && defined( ASTRA_VIEW_HEIF_GAIN )
    if ( hint == "astra-heif" )
        out.format = QString::fromLatin1 ( brand ).toUpper ();
#endif
    if ( out.format == "AVIFS" )
        out.format = "AVIF"; // Qt echoes the file extension hint.
    if ( !thumbSide )
    {
        if ( out.animated && entry.inArchive () )
            out.compressed = stream.data ();
        out.meta = readExif ( header );
        if ( out.floatChannels )
            out.meta.emplaceBack ( "浮点 DNG", QString ( "%1 通道，可另存为原值 TIFF" ).arg ( out.floatChannels ) );
        out.exif = exifPayload ( header );
        if ( auto tiff = device->property ( "astraHeifExif" ).toByteArray (); !tiff.isEmpty () )
        {
            out.exif = std::move ( tiff );
            out.meta = readExif ( out.exif );
        }
        out.prompts = readPrompts ( *device, header );
    }
    if ( cancelled ( cancel ) )
        return {};
#ifdef ASTRA_VIEW_GAINMAP
    QTransform gainTransform;
    bool       rotateBase = false;
    bool       rotateGain = checkGain && autoRotate;
#ifdef ASTRA_VIEW_HEIF_GAIN
    if ( const auto xmp = device->property ( "astraHeifGainXmp" ).toByteArray (); !xmp.isEmpty () )
    {
        out.gain = hdr::heifMetadata ( xmp, out.exif );
        if ( out.gain.heic )
        {
            device->setProperty ( "astraHeifGain", QImage{} );
            rotateGain = autoRotate;
        }
    }
#endif
    if ( rotateGain )
    {
        using H          = QImageIOHandler;
        auto orientation = reader.transformation ();
        if ( !orientation && checkGain )
        {
            // Qt JPEG concatenates APP1 segments. XMP before Exif can mask the
            // orientation; read just the primary Exif IFD in that case.
            constexpr H::Transformation transforms[] = {
                H::TransformationNone,
                H::TransformationNone,
                H::TransformationMirror,
                H::TransformationRotate180,
                H::TransformationFlip,
                H::TransformationFlipAndRotate90,
                H::TransformationRotate90,
                H::TransformationMirrorAndRotate90,
                H::TransformationRotate270
            };
            orientation = transforms[ exifOrientation ( header ) ];
            rotateBase  = bool ( orientation );
        }
        if ( orientation & H::TransformationRotate90 )
            gainTransform.rotate ( 90 );
        gainTransform.scale (
            orientation & H::TransformationMirror ? -1 : 1,
            orientation & H::TransformationFlip ? -1 : 1
        );
    }
#endif
    out.image = reader.read ();
    if ( device->property ( "astraDngEnhanced" ).toBool () )
        out.meta.emplaceBack ( "DNG 图层", "JPEG XL 增强图" );
    if ( out.image.isNull () && hint == "apng" )
    {
        out.image    = pngPoster ( device, thumbSide );
        out.format   = "PNG";
        out.animated = false;
        out.frames   = 1;
        out.compressed.clear ();
    }
    if ( out.image.isNull () )
    {
        out.error = "图片损坏、内存不足或解码器无法处理此文件。";
        return out;
    }
#ifdef ASTRA_VIEW_HDR
    if ( out.format == "AVIF" && hdr::supported ( out.image ) )
        return displayHdr ( std::move ( out ), thumbSide, cancel );
#endif
#ifdef ASTRA_VIEW_GAINMAP
    if ( out.format == "DDS" && hdr::supported ( out.image ) )
        return displayHdr ( std::move ( out ), thumbSide, cancel );
    if ( rotateBase )
    {
        out.image = out.image.transformed ( gainTransform );
        if ( out.image.isNull () )
        {
            out.error = "无法为旋转后的 JPEG 图片分配内存。";
            return out;
        }
    }
    if ( checkGain && !thumbSide )
    {
        out.image.setDevicePixelRatio ( 1.0 );
        out.gain = hdr::readGainMap ( *device, header, out.image, gainTransform, cancel.get () );
        if ( cancelled ( cancel ) )
            return {};
    }
#ifdef ASTRA_VIEW_HEIF_GAIN
    if ( out.gain.heic )
    {
        if ( cancelled ( cancel ) )
            return {};
        hdr::attachHeifSamples (
            out.gain,
            device->property ( "astraHeifGain" ).value<QImage> (),
            out.image,
            gainTransform
        );
    }
#endif
#endif
    normalizeColor ( out, manageColor );
#ifdef ASTRA_VIEW_GAINMAP
    if ( out.gain.valid () )
    {
        out.gain.sdr = out.image;
        out.meta.emplaceBack ( "HDR 输入", out.gain.title () + " · " + out.gain.description () );
    }
#endif
    return out;
}

Photo readPhoto ( const Entry& entry, bool manageColor, int thumbSide, const Cancel& cancel, bool autoRotate )
{
    return loadPhoto ( entry, manageColor, thumbSide, cancel, autoRotate, false );
}

Photo readFloatOriginal ( const Entry& entry, const Cancel& cancel )
{
    if ( entry.clipboard () )
    {
        Photo p;
        p.error = "剪贴板中没有原始浮点文件。";
        return p;
    }
    return loadPhoto ( entry, false, 0, cancel, false, true );
}
} // namespace view
