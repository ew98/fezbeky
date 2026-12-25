// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

namespace fezbeky
{

// Reads a folder's path as a person types it. The only place that knows what "~" means.
class FolderPath
{
public:
    // With "~" or "~/" at the start replaced by the home folder. "~name" is another user's home in
    // a terminal, which isn't supported, so it stays as it is.
    static QString expanded(const QString& typed);
    // The full, tidy path of the folder typed; empty if there is none. Spaces around it only count
    // if the folder's name has them.
    static QString existing(const QString& typed);
    // The folder that holds this path or, if that is gone, the next one above that is there.
    static QString nearestParent(const QString& path);
};

} // namespace fezbeky
