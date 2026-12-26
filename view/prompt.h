// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include <QByteArrayView>
#include <QList>
#include <QString>

class QIODevice;

namespace view
{
struct PromptStage
{
    QString                        title, positive, negative;
    QList<QPair<QString, QString>> fields;
    bool                           undirected = false;
    QString                        asText () const;
};
struct PromptData
{
    QString            source, raw;
    QList<PromptStage> stages;
    bool               empty () const
    {
        return stages.isEmpty ();
    }
    qsizetype bytes () const;
};

// A read-only pass over embedded metadata. Image text is never evaluated.
PromptData readPrompts ( QIODevice& file, QByteArrayView header );
PromptData comfyPrompts ( const QString& json, bool workflow );
QString    promptComment ( QByteArrayView tiff );
} // namespace view
