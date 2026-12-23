// SPDX-License-Identifier: MIT
#include "trash/FileTrash.hpp"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QVariantMap>

namespace fezbeky
{

QByteArray FileTrash::uri(const std::filesystem::path& file)
{
    // From the raw bytes, so that names that aren't valid UTF-8 work too.
    return "file://" + QByteArray::fromStdString(file.native()).toPercentEncoding("/");
}

void FileTrash::request(const std::vector<std::filesystem::path>& files)
{
    QStringList uris;
    for (const std::filesystem::path& file : files)
    {
        uris.append(QString::fromLatin1(uri(file)));
    }
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.gnome.Nautilus"), QStringLiteral("/org/gnome/Nautilus/FileOperations2"),
        QStringLiteral("org.gnome.Nautilus.FileOperations2"), QStringLiteral("TrashURIs"));
    call << uris << QVariantMap();
    auto* watcher =
        new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, watcher]
            {
                const QDBusPendingReply<> reply = *watcher;
                watcher->deleteLater();
                emit asked(!reply.isError(), reply.error().message());
            });
}

void FileTrash::show()
{
    // Files' own name, which the app may already talk to; Open is how any application is asked to
    // show a location.
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.gnome.Nautilus"), QStringLiteral("/org/gnome/Nautilus"),
        QStringLiteral("org.freedesktop.Application"), QStringLiteral("Open"));
    call << QStringList{QStringLiteral("trash:///")} << QVariantMap();
    auto* watcher =
        new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, watcher]
            {
                const QDBusPendingReply<> reply = *watcher;
                watcher->deleteLater();
                emit shown(!reply.isError(), reply.error().message());
            });
}

} // namespace fezbeky
