/* Copyright (C) 2026 Dmytro Bogovych

   This file is part of the Trojita Qt IMAP e-mail client,
   http://trojita.flaska.net/

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation; either version 2 of
   the License or (at your option) version 3 or any later version
   accepted by the membership of KDE e.V. (or its successor approved
   by the membership of KDE e.V.), which shall act as a proxy
   defined in Section 14 of version 3 of the license.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "ColorTheme.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleHints>
#include <QTimer>
#include <QToolTip>
#include "Common/SettingsNames.h"
#include "UiUtils/Color.h"

namespace Gui
{

namespace {

/** @short A complete palette for platforms where Qt cannot switch the colors on its own */
QPalette builtinPalette(const bool dark)
{
    const QColor window(dark ? 0x2a2e32 : 0xeff0f1);
    const QColor base(dark ? 0x1b1e20 : 0xffffff);
    const QColor text(dark ? 0xfcfcfc : 0x232629);
    const QColor button(dark ? 0x31363b : 0xfcfcfc);
    const QColor disabledText(dark ? 0x7f8386 : 0x9a9c9e);
    const QColor highlight(dark ? 0x2a78a8 : 0x2980b9);

    // This constructor derives Light, Midlight, Mid, Dark and Shadow from the button and window colors
    QPalette p(button, window);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, dark ? QColor(0x232629) : QColor(0xf7f7f7));
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, button);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, dark ? QColor(0xff8080) : QColor(0xffffff));
    p.setColor(QPalette::Highlight, highlight);
    p.setColor(QPalette::HighlightedText, QColor(0xffffff));
    p.setColor(QPalette::Link, dark ? QColor(0x4fb4f0) : QColor(0x2071a8));
    p.setColor(QPalette::LinkVisited, dark ? QColor(0xb58fd0) : QColor(0x7f4f9b));
    p.setColor(QPalette::ToolTipBase, dark ? button : QColor(0xffffdc));
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, disabledText);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    p.setColor(QPalette::Accent, highlight);
#endif
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText})
        p.setColor(QPalette::Disabled, role, disabledText);
    p.setColor(QPalette::Disabled, QPalette::Highlight, dark ? QColor(0x3b4045) : QColor(0xd5d7d9));
    return p;
}

bool iconThemeExists(const QString &name)
{
    const auto paths = QIcon::themeSearchPaths();
    for (const auto &path : paths) {
        if (QFileInfo::exists(QDir(path).filePath(name + QLatin1String("/index.theme"))))
            return true;
    }
    return false;
}

/** @short Breeze, the default theme of KDE, has separate icons for light and dark backgrounds */
void updateIconTheme(const ColorTheme theme, const bool dark)
{
    // An empty name restores the platform's default
    QIcon::setThemeName(QString());
    if (theme == ColorTheme::System)
        return;
    const QString current = QIcon::themeName();
    if (current != QLatin1String("breeze") && current != QLatin1String("breeze-dark"))
        return;
    const QString wanted = dark ? QStringLiteral("breeze-dark") : QStringLiteral("breeze");
    if (current != wanted && iconThemeExists(wanted))
        QIcon::setThemeName(wanted);
}

ColorTheme currentTheme = ColorTheme::System;

/** @short Ask the platform to change its colors

This might be asynchronous, and nothing tells us when it is not supported at all.
*/
void requestNativeColors()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    switch (currentTheme) {
    case ColorTheme::System:
        qApp->styleHints()->unsetColorScheme();
        break;
    case ColorTheme::Light:
        qApp->styleHints()->setColorScheme(Qt::ColorScheme::Light);
        break;
    case ColorTheme::Dark:
        qApp->styleHints()->setColorScheme(Qt::ColorScheme::Dark);
        break;
    }
#endif
}

/** @short Check what the platform came up with, and provide whatever is missing */
void updateColors()
{
    static const QString originalStyle = qApp->style()->name();
    static const QPalette originalToolTipPalette = QToolTip::palette();
    static bool hasBuiltinPalette = false;

    // Drop our own changes, otherwise it would not be possible to see the colors of the platform
    qApp->setPalette(QPalette());

    // Older Qt cannot do that at all, and in newer versions it is a no-op on platforms without a suitable theme plugin
    const bool needsBuiltinPalette = currentTheme != ColorTheme::System
            && UiUtils::isDark(qApp->palette()) != (currentTheme == ColorTheme::Dark);
    if (needsBuiltinPalette != hasBuiltinPalette) {
        // Native styles tend to ignore custom palettes, at least partially
        const QString style = needsBuiltinPalette ? QStringLiteral("fusion") : originalStyle;
        if (qApp->style()->name().compare(style, Qt::CaseInsensitive) != 0)
            qApp->setStyle(style);
        hasBuiltinPalette = needsBuiltinPalette;
    }
    if (needsBuiltinPalette)
        qApp->setPalette(builtinPalette(currentTheme == ColorTheme::Dark));

    const bool dark = UiUtils::isDark(qApp->palette());
    if (dark && qApp->palette().color(QPalette::ToolTipBase).lightnessF() > 0.5) {
        // Qt's dark palettes still use bright yellow here, and we use these colors for more than just tooltips
        QPalette p;
        p.setColor(QPalette::ToolTipBase, qApp->palette().color(QPalette::Button));
        p.setColor(QPalette::ToolTipText, qApp->palette().color(QPalette::ButtonText));
        qApp->setPalette(p);
    }
    // Tooltips do not follow the application's palette
    QToolTip::setPalette(dark || needsBuiltinPalette ? qApp->palette() : originalToolTipPalette);

    updateIconTheme(currentTheme, dark);
}

}

ColorTheme colorThemeFromSettings(const QSettings &settings)
{
    const QString name = settings.value(Common::SettingsNames::guiColorTheme).toString();
    for (const auto theme : {ColorTheme::Light, ColorTheme::Dark}) {
        if (name == colorThemeToString(theme))
            return theme;
    }
    return ColorTheme::System;
}

/** @short Persistent identification of the theme for use in the settings */
QString colorThemeToString(const ColorTheme theme)
{
    switch (theme) {
    case ColorTheme::System:
        break;
    case ColorTheme::Light:
        return QStringLiteral("light");
    case ColorTheme::Dark:
        return QStringLiteral("dark");
    }
    return QStringLiteral("system");
}

/** @short Set up colors of the application; to be called before creating any widgets */
void initColorTheme(const ColorTheme theme)
{
    currentTheme = theme;
    requestNativeColors();
    // Let the change happen now so that the windows are shown with proper colors from the very beginning
    qApp->processEvents();
    updateColors();

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // The desktop might switch between light and dark at any time. The palette is only updated after this signal.
    QObject::connect(qApp->styleHints(), &QStyleHints::colorSchemeChanged, qApp, &updateColors, Qt::QueuedConnection);
#endif
}

/** @short Change colors of the whole application, including all windows which are already open

The change is asynchronous. The delay is there to give the platform a chance to react. If it takes longer than that, then our
own colors are used in the meanwhile.
*/
void changeColorTheme(const ColorTheme theme)
{
    currentTheme = theme;
    requestNativeColors();
    QTimer::singleShot(20, qApp, &updateColors);
}

}
