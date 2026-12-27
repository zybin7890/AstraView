#pragma once
#include "prompt.h"

#include <atomic>
#include <memory>
#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QList>
#include <QStringList>
#ifdef ASTRA_VIEW_GAINMAP
#include "gainmap.h"
#include "hdr.h"
#endif

namespace view
{

using Cancel = std::shared_ptr<std::atomic_bool>;
inline bool cancelled ( const Cancel& cancel )
{
    return cancel && cancel->load ();
}
class ArchivePassword final
{
public:
    explicit ArchivePassword ( const QString& value );
    ~ArchivePassword ();
    ArchivePassword ( const ArchivePassword& )            = delete;
    ArchivePassword& operator= ( const ArchivePassword& ) = delete;
    QByteArray       bytes;
    quint64          session;
};
using Secret    = std::shared_ptr<const ArchivePassword>;
using Passwords = QHash<QString, Secret>;

struct Entry
{
    QString   path;
    QString   member;
    qint64    bytes = 0;
    QDateTime modified;
    QImage    memory;
    Secret    password = {};
    int       page     = 0;
    bool      inArchive () const
    {
        return !member.isEmpty ();
    }
    bool clipboard () const
    {
        return !memory.isNull ();
    }
    QString label () const;
    QString location () const;
    QString key () const;
};

enum class Sort
{
    Name,
    Date,
    Size,
    Type,
    Created
};
struct Collection
{
    QList<Entry> entries;
    QString      selectedKey;
    QString      error;
    QString      lockedArchive;
    bool         cancelled = false;
    int          currentIndex () const;
};

using Details = QList<QPair<QString, QString>>;
struct Photo
{
    QImage image;
#ifdef ASTRA_VIEW_GAINMAP
    hdr::GainMap gain;
    QImage       hdrSource;
    hdr::Mapping mapping;
#endif
    QString    format, profile, error;
    Details    meta;
    PromptData prompts;
    QByteArray compressed, exif;
    int        frames = 1, page = 0;
    int        floatChannels = 0, rawOrientation = 1;
    bool       animated = false;
    int        cost () const;
};

QString     codecPath ();
QStringList imageExtensions ();
QStringList archiveExtensions ();
QStringList writeFormats ();
QString     displaySize ( qint64 bytes );
bool        supported ( const QString& path );
bool        archiveFile ( const QString& path );
QString     dialogFilter ();
void        sortEntries ( QList<Entry>& entries, Sort sort, bool descending );
Collection  scan (
    const QStringList& paths,
    bool               recursive = false,
    const Cancel&      cancel    = {},
    const Passwords&   passwords = {}
);
Photo readFloatOriginal ( const Entry&, const Cancel& cancel = {} );
Photo readPhoto (
    const Entry&,
    bool          manageColor = true,
    int           thumbSide   = 0,
    const Cancel& cancel      = {},
    bool          autoRotate  = true
);
Details    readExif ( const QByteArray& header );
QByteArray exifPayload ( const QByteArray& header );
int        exifOrientation ( QByteArrayView header );
QString    exifCoordinates ( QByteArrayView header );
QByteArray mergeExif ( const QByteArray& encoded, const QByteArray& exif, const QSize& size );

} // namespace view
