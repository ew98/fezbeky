// SPDX-License-Identifier: MIT
#pragma once

#include "core/LabelKind.hpp"

#include <QObject>
#include <QtQml/qqmlregistration.h>

namespace fezbeky
{

// LabelKind.Tag and LabelKind.Category for QML, which can't see a plain C++ enum.
class LabelKindForQml : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(LabelKind)
    QML_UNCREATABLE("Only its values are used")

public:
    enum Value
    {
        Tag = static_cast<int>(LabelKind::Tag),
        Category = static_cast<int>(LabelKind::Category)
    };
    Q_ENUM(Value)
};

} // namespace fezbeky
