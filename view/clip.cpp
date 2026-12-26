#include "artwork.h"

#include <bit>
#include <QBuffer>
#include <QElapsedTimer>
#include <QImageReader>
#include <QLibrary>
#include <QScopeGuard>
#include <QtEndian>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace view
{
namespace
{
// A CLIP container stores its preview as an image blob inside the CHNKSQLi
// database. Keep the database in memory, including for encrypted archives.
QByteArray previewDatabase ( QIODevice& device, const Cancel& cancel )
{
    auto header = device.read ( 24 );
    if ( header.size () != 24 || !header.startsWith ( "CSFCHUNK" ) )
        return {};
    qint64 pos = 24;
    for ( int i = 0; i < 100000 && pos <= device.size () - 16; ++i )
    {
        if ( cancelled ( cancel ) || !device.seek ( pos ) )
            return {};
        auto chunk = device.read ( 16 );
        if ( chunk.size () != 16 || !chunk.startsWith ( "CHNK" ) )
            return {};
        const auto length = qFromBigEndian<quint64> ( chunk.constData () + 8 );
        pos += 16;
        if ( length > quint64 ( device.size () - pos ) )
            return {};
        if ( chunk.startsWith ( "CHNKSQLi" ) )
        {
            if ( length < 100 || length > 192 * 1024 * 1024
                 || device.peek ( 16 ) != QByteArray ( "SQLite format 3\0", 16 ) )
                return {};
            auto bytes = device.read ( qint64 ( length ) );
            if ( bytes.size () == qsizetype ( length ) )
                return bytes;
            return {};
        }
        pos += qint64 ( length );
    }
    return {};
}
QString sqlitePath ()
{
#ifdef Q_OS_WIN
    wchar_t dir[ MAX_PATH + 1 ]{};
    auto    size = GetSystemDirectoryW ( dir, MAX_PATH + 1 );
    if ( !size || size > MAX_PATH )
        return {};
    return QString::fromWCharArray ( dir, int ( size ) ) + "/winsqlite3.dll";
#else
    return "libsqlite3.so.0";
#endif
}
struct sqlite3;
struct sqlite3_stmt;
struct Sqlite
{
    QLibrary module{ sqlitePath () };
    template <class T>
    T get ( const char* name )
    {
        return std::bit_cast<T> ( module.resolve ( name ) );
    }
    using ExecCallback                       = int ( * ) ( void*, int, char**, char** );
    using Progress                           = int ( * ) ( void* );
    int ( *open ) ( const char*, sqlite3** ) = get<decltype ( open )> ( "sqlite3_open" );
    int ( *close ) ( sqlite3* )              = get<decltype ( close )> ( "sqlite3_close" );
    int ( *deserialize ) ( sqlite3*, const char*, unsigned char*, qint64, qint64, unsigned ) =
        get<decltype ( deserialize )> ( "sqlite3_deserialize" );
    int ( *exec ) ( sqlite3*, const char*, ExecCallback, void*, char** ) = get<decltype ( exec )> ( "sqlite3_exec" );
    int ( *limit ) ( sqlite3*, int, int )                                = get<decltype ( limit )> ( "sqlite3_limit" );
    void ( *progress ) ( sqlite3*, int, Progress, void* ) = get<decltype ( progress )> ( "sqlite3_progress_handler" );
    int ( *prepare ) ( sqlite3*, const char*, int, sqlite3_stmt**, const char** ) = get<decltype ( prepare )> (
        "sqlite3_prepare_v2"
    );
    int ( *step ) ( sqlite3_stmt* )              = get<decltype ( step )> ( "sqlite3_step" );
    int ( *columns ) ( sqlite3_stmt* )           = get<decltype ( columns )> ( "sqlite3_column_count" );
    const void* ( *blob ) ( sqlite3_stmt*, int ) = get<decltype ( blob )> ( "sqlite3_column_blob" );
    int ( *size ) ( sqlite3_stmt*, int )         = get<decltype ( size )> ( "sqlite3_column_bytes" );
    int ( *finalize ) ( sqlite3_stmt* )          = get<decltype ( finalize )> ( "sqlite3_finalize" );
    bool ready () const
    {
        return open && close && deserialize && exec && limit && progress && prepare && step && columns && blob && size
            && finalize;
    }
};
struct Query
{
    Cancel        cancel;
    QElapsedTimer time;
    static int    stop ( void* ptr )
    {
        auto q = static_cast<Query*> ( ptr );
        return cancelled ( q->cancel ) || q->time.elapsed () > 1500;
    }
};
QImage decodePreview ( const char* blob, int bytes, int thumbSide )
{
    if ( bytes < 20 || bytes > 64 * 1024 * 1024 )
        return {};
    auto data = QByteArray::fromRawData ( blob, bytes );
    if ( !data.startsWith ( "\x89PNG\r\n\x1a\n" ) && !data.startsWith ( "\xff\xd8\xff" ) )
        return {};
    QBuffer buffer ( &data );
    if ( !buffer.open ( QIODevice::ReadOnly ) )
        return {};
    QImageReader reader ( &buffer );
    auto         size = reader.size ();
    if ( !size.isValid () || qint64 ( size.width () ) * size.height () > 64 * 1024 * 1024 )
        return {};
    if ( thumbSide > 0 && qMax ( size.width (), size.height () ) > thumbSide )
        reader.setScaledSize (
            size.scaled ( thumbSide, thumbSide, Qt::KeepAspectRatio ).expandedTo ( QSize ( 1, 1 ) )
        );
    return reader.read ();
}
} // namespace

QImage clipPreview ( QIODevice& device, int thumbSide, const Cancel& cancel, QString& error )
{
    error       = "没有找到可读取的 CLIP 画布预览。";
    auto buffer = previewDatabase ( device, cancel );
    if ( buffer.isEmpty () || cancelled ( cancel ) )
        return {};
    static const Sqlite api;
    if ( !api.ready () )
    {
        error = "读取 CLIP 画布预览需要支持内存数据库的 SQLite。";
        return {};
    }
    sqlite3* db = nullptr;
    Query    query{ cancel, {} };
    auto     close = qScopeGuard (
        [ & ]
        {
            if ( db )
                api.close ( db );
        }
    );
    if ( api.open ( ":memory:", &db ) != 0 )
        return {};
    constexpr unsigned readOnly = 4;
    if ( api.deserialize (
             db,
             "main",
             reinterpret_cast<unsigned char*> ( buffer.data () ),
             buffer.size (),
             buffer.size (),
             readOnly
         )
         != 0 )
        return {};
    api.limit ( db, 0, 64 * 1024 * 1024 ); // SQLITE_LIMIT_LENGTH
    api.limit ( db, 2, 256 );              // SQLITE_LIMIT_COLUMN
    query.time.start ();
    api.progress ( db, 1000, Query::stop, &query );
    if ( api.exec (
             db,
             "PRAGMA trusted_schema=OFF; PRAGMA query_only=ON; PRAGMA temp_store=MEMORY;",
             nullptr,
             nullptr,
             nullptr
         )
         != 0 )
        return {};
    sqlite3_stmt* stmt    = nullptr;
    auto          dispose = qScopeGuard (
        [ & ]
        {
            if ( stmt )
                api.finalize ( stmt );
        }
    );
    if ( api.prepare ( db, "SELECT * FROM CanvasPreview LIMIT 8", -1, &stmt, nullptr ) != 0 )
        return {};
    constexpr int row = 100;
    while ( !cancelled ( cancel ) && api.step ( stmt ) == row )
    {
        for ( int col = 0; col < api.columns ( stmt ); ++col )
        {
            auto blob = static_cast<const char*> ( api.blob ( stmt, col ) );
            if ( !blob )
                continue;
            auto image = decodePreview ( blob, api.size ( stmt, col ), thumbSide );
            if ( !image.isNull () )
            {
                error.clear ();
                return image;
            }
        }
    }
    return {};
}
} // namespace view
