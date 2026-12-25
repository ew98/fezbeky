// SPDX-License-Identifier: MIT
#include "ui/GuiProgram.hpp"

#include "core/AppInfo.hpp"
#include "ui/BuildInfo.hpp"
#include "ui/CursorTheme.hpp"

#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>

namespace fezbeky
{

GuiProgram::GuiProgram(int& argc, char** argv) : application_(prepare(argc), argv)
{
    CursorTheme::apply();
    QGuiApplication::setApplicationName(QString::fromLatin1(AppInfo::kName));
    QGuiApplication::setApplicationDisplayName(QString::fromLatin1(AppInfo::kDisplayName));
    QGuiApplication::setApplicationVersion(BuildInfo::version());
    QGuiApplication::setDesktopFileName(QString::fromLatin1(AppInfo::kAppId));
}

int& GuiProgram::prepare(int& argc)
{
    // Shared video frames need OpenGL on both sides.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    // On X11 Qt would pick GLX, which cannot share frames with the player process.
    if (!qEnvironmentVariableIsSet("QT_XCB_GL_INTEGRATION"))
    {
        qputenv("QT_XCB_GL_INTEGRATION", "xcb_egl");
    }
    return argc;
}

QGuiApplication& GuiProgram::application()
{
    return application_;
}

void GuiProgram::showAlreadyOpen()
{
    QQmlApplicationEngine engine;
    engine.loadFromModule("Fezbeky", "AlreadyOpen");
    if (!engine.rootObjects().isEmpty())
    {
        QGuiApplication::exec(); // until its only window is closed
    }
}

} // namespace fezbeky
