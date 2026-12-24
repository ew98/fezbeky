// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>

#include <memory>
#include <optional>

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

    // Empty if it has no value now.
    static std::optional<double> number(mpv_handle* mpv, const char* name)
    {
        double value = 0;
        if (mpv_get_property(mpv, name, MPV_FORMAT_DOUBLE, &value) < 0)
        {
            return {};
        }
        return value;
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
