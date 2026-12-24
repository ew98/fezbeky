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

    // The text called `name` in one entry of a list; empty if there is none.
    static QByteArray field(const mpv_node& entry, const char* name)
    {
        if (entry.format == MPV_FORMAT_NODE_MAP)
        {
            const mpv_node_list& fields = *entry.u.list;
            for (int i = 0; i < fields.num; ++i)
            {
                if (qstrcmp(fields.keys[i], name) == 0 &&
                    fields.values[i].format == MPV_FORMAT_STRING)
                {
                    return fields.values[i].u.string;
                }
            }
        }
        return {};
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
