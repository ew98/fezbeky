// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace fezbeky
{

// The licences of the included libraries, for the Settings screen.
class LicenceNotices : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the app")
    Q_PROPERTY(bool available READ available CONSTANT)

public:
    explicit LicenceNotices(QString file, QObject* parent = nullptr);

    // False in a build that wasn't packaged.
    bool available() const;
    // Line by line, because it is too long to lay out as one text.
    Q_INVOKABLE QStringList lines() const;

private:
    QString file_;
};

} // namespace fezbeky
