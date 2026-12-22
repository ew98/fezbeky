// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <filesystem>

namespace fezbeky
{

// The log folder, for the Settings screen.
class LogFolder : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the app")
    Q_PROPERTY(QString path READ path CONSTANT)

public:
    explicit LogFolder(const std::filesystem::path& folder, QObject* parent = nullptr);

    QString path() const;
    // Shows the folder in the file manager. Returns false if none could be asked.
    Q_INVOKABLE bool open() const;
    Q_INVOKABLE void clear();

private:
    QString path_;
};

} // namespace fezbeky
