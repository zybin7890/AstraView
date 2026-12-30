// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
#pragma once
#include <memory>
#include <QImage>

class NativeHeif
{
public:
    NativeHeif ();
    ~NativeHeif ();
    bool parse ( QIODevice* device, const QByteArray& data, QSize& size, int& orientation );
    bool read ( QIODevice* device, QImage& out, QSize target ) const;

private:
    QByteArray gainMetadata ();
    QImage     readGain () const;
    struct State;
    std::unique_ptr<State> state;
};
