// SPDX-License-Identifier: MIT
#pragma once

#include "core/AppSettings.hpp"

#include <QtQml/qqmlregistration.h>

namespace fezbeky
{

// Names for QML for classes from the libraries below ui, which know nothing about QML. A class
// marked with QML_ELEMENT in a library would build, but QML wouldn't find it.
struct AppSettingsForQml
{
    Q_GADGET
    QML_FOREIGN(fezbeky::AppSettings)
    QML_NAMED_ELEMENT(AppSettings)
    QML_UNCREATABLE("Provided by the app")
};

} // namespace fezbeky
