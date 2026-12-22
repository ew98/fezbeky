// SPDX-License-Identifier: MIT
#include "ui/CursorTheme.hpp"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>

namespace fezbeky
{

void CursorTheme::apply()
{
    if (qEnvironmentVariableIsEmpty("XCURSOR_THEME"))
    {
        const QString name = setting(QStringLiteral("cursor-theme")).toString();
        // Adwaita comes with every GNOME desktop.
        qputenv("XCURSOR_THEME", name.isEmpty() ? QByteArray("Adwaita") : name.toUtf8());
    }
    if (qEnvironmentVariableIsEmpty("XCURSOR_SIZE"))
    {
        if (const int size = setting(QStringLiteral("cursor-size")).toInt(); size > 0)
        {
            qputenv("XCURSOR_SIZE", QByteArray::number(size));
        }
    }
}

QVariant CursorTheme::setting(const QString& key)
{
    constexpr int kTimeoutMs = 1000;
    QDBusMessage question = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.portal.Desktop"),
        QStringLiteral("/org/freedesktop/portal/desktop"),
        QStringLiteral("org.freedesktop.portal.Settings"), QStringLiteral("Read"));
    question << QStringLiteral("org.gnome.desktop.interface") << key;
    const QDBusMessage answer =
        QDBusConnection::sessionBus().call(question, QDBus::Block, kTimeoutMs);
    if (answer.type() != QDBusMessage::ReplyMessage || answer.arguments().isEmpty())
    {
        return {};
    }
    // Read wraps the value twice.
    QVariant value = answer.arguments().constFirst();
    while (value.canConvert<QDBusVariant>())
    {
        value = value.value<QDBusVariant>().variant();
    }
    return value;
}

} // namespace fezbeky
