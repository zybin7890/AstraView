// SPDX-License-Identifier: LicenseRef-MIT-NC-No-Rust
#pragma once
#include <memory>
#include <QImage>

class NativeHeif
{
public:
    NativeHeif ();
    ~NativeHeif ();
    bool       parse ( const QByteArray& data, QSize& size, int& orientation );
    bool       read ( QImage& out, QSize target ) const;
    QByteArray exif;

private:
    struct State;
    std::unique_ptr<State> state;
};
