// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>

#include <memory>

#include <mpv/client.h>

namespace fezbeky
{

class MpvProperty
{
public:
    // Empty if it has no value now.
    static QByteArray text(mpv_handle* mpv, const char* name)
    {
        const std::unique_ptr<char, Deleter> text(mpv_get_property_string(mpv, name));
        return QByteArray(text.get());
    }

private:
    struct Deleter
    {
        void operator()(char* text) const
        {
            mpv_free(text);
        }
    };
};

} // namespace fezbeky
