#pragma once

#include "bpgfile.h"

#include <libde265/de265.h>
#include <memory>
#include <QImage>

namespace bpg
{
class Decoder
{
public:
    bool read ( const File& file, int index, QImage& out );

private:
    struct Release
    {
        void operator() ( de265_decoder_context* ctx ) const
        {
            de265_free_decoder ( ctx );
        }
    };
    using Context = std::unique_ptr<de265_decoder_context, Release>;
    std::array<Context, 2> layers;
    int                    next = 0;
};
} // namespace bpg
