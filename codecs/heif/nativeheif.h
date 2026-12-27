// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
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
