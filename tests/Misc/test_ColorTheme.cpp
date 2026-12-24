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

#include "test_ColorTheme.h"
#include <QApplication>
#include <QLabel>
#include <QSettings>
#include <QStyle>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QToolTip>
#include "Common/SettingsNames.h"
#include "Gui/ColorTheme.h"
#include "UiUtils/Color.h"
#include "UiUtils/IconLoader.h"

using Gui::ColorTheme;

namespace {

/** @short Change the theme and wait until everything settles down */
void switchTo(const ColorTheme theme)
{
    Gui::changeColorTheme(theme);
    QTest::qWait(60);
}

/** @short Average lightness of everything which is not transparent */
qreal iconLightness(const QIcon &icon, const QIcon::Mode mode = QIcon::Normal)
{
    const QImage image = icon.pixmap(QSize(22, 22), 1.0, mode).toImage().convertToFormat(QImage::Format_ARGB32);
    qreal sum = 0;
    qreal weight = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            sum += c.lightnessF() * c.alphaF();
            weight += c.alphaF();
        }
    }
    return weight > 0 ? sum / weight : -1;
}

}

void ColorThemeTest::initTestCase()
{
    Q_INIT_RESOURCE(icons);
    Gui::initColorTheme(ColorTheme::System);
}

void ColorThemeTest::cleanup()
{
    switchTo(ColorTheme::System);
}

void ColorThemeTest::testSettings()
{
    QTemporaryDir dir;
    QSettings s(dir.filePath(QStringLiteral("test.ini")), QSettings::IniFormat);
    QCOMPARE(Gui::colorThemeFromSettings(s), ColorTheme::System);
    for (const auto theme : {ColorTheme::Dark, ColorTheme::Light, ColorTheme::System}) {
        s.setValue(Common::SettingsNames::guiColorTheme, Gui::colorThemeToString(theme));
        QCOMPARE(Gui::colorThemeFromSettings(s), theme);
    }
    s.setValue(Common::SettingsNames::guiColorTheme, QStringLiteral("no such theme"));
    QCOMPARE(Gui::colorThemeFromSettings(s), ColorTheme::System);
}

void ColorThemeTest::testSwitching()
{
    const auto style = QApplication::style()->name();
    for (const auto theme : {ColorTheme::Dark, ColorTheme::Light, ColorTheme::Dark, ColorTheme::Dark, ColorTheme::Light}) {
        switchTo(theme);
        const bool dark = theme == ColorTheme::Dark;
        const auto p = QApplication::palette();
        QCOMPARE(UiUtils::isDark(p), dark);
        QCOMPARE(p.color(QPalette::Base).lightnessF() < p.color(QPalette::Text).lightnessF(), dark);
        QCOMPARE(p.color(QPalette::Button).lightnessF() < p.color(QPalette::ButtonText).lightnessF(), dark);
        QCOMPARE(p.color(QPalette::ToolTipBase).lightnessF() < p.color(QPalette::ToolTipText).lightnessF(), dark);
        const auto toolTip = QToolTip::palette();
        QCOMPARE(toolTip.color(QPalette::ToolTipBase).lightnessF() < toolTip.color(QPalette::ToolTipText).lightnessF(), dark);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        // Do not interfere with platforms which can do that on their own
        if (QApplication::styleHints()->colorScheme() == (dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light))
            QCOMPARE(QApplication::style()->name(), style);
#endif
    }
    Q_UNUSED(style);
}

void ColorThemeTest::testSystemThemeRestored()
{
    const auto palette = QApplication::palette();
    const auto toolTip = QToolTip::palette();
    const auto style = QApplication::style()->name();
    switchTo(ColorTheme::Dark);
    QVERIFY(QApplication::palette() != palette);
    switchTo(ColorTheme::System);
    QCOMPARE(QApplication::palette(), palette);
    QCOMPARE(QToolTip::palette(), toolTip);
    QCOMPARE(QApplication::style()->name(), style);
}

/** @short Those which already exist, and even if they use custom colors for something else */
void ColorThemeTest::testWidgetsFollowTheme()
{
    QWidget w;
    QLabel label(&w);
    QPalette p;
    p.setColor(QPalette::Base, Qt::red);
    label.setPalette(p);
    switchTo(ColorTheme::Dark);
    QVERIFY(UiUtils::isDark(w.palette()));
    QVERIFY(UiUtils::isDark(label.palette()));
    QCOMPARE(label.palette().color(QPalette::Base), QColor(Qt::red));
    switchTo(ColorTheme::Light);
    QVERIFY(!UiUtils::isDark(w.palette()));
    QVERIFY(!UiUtils::isDark(label.palette()));
}

void ColorThemeTest::testIcons()
{
    switchTo(ColorTheme::Light);
    const auto lines = UiUtils::loadIcon(QStringLiteral("edit-find"));
    const auto colorful = UiUtils::loadIcon(QStringLiteral("emblem-error"));
    const auto lightColorful = colorful.pixmap(22, 22).toImage();
    const auto lightLines = lines.pixmap(22, 22).toImage();
    QVERIFY(iconLightness(lines) >= 0);
    QVERIFY(iconLightness(lines) < 0.4);

    // the very same instance has to adapt
    switchTo(ColorTheme::Dark);
    QVERIFY(iconLightness(lines) > 0.8);
    QCOMPARE(lines.pixmap(22, 22).size(), lightLines.size());
    QVERIFY(iconLightness(lines, QIcon::Disabled) >= 0);
    QVERIFY(iconLightness(lines, QIcon::Disabled) < iconLightness(lines));
    QCOMPARE(colorful.pixmap(22, 22).toImage(), lightColorful);

    switchTo(ColorTheme::Light);
    QCOMPARE(lines.pixmap(22, 22).toImage(), lightLines);

    QVERIFY(UiUtils::loadIcon(QStringLiteral("no-such-icon")).isNull());
}

void ColorThemeTest::testReadableOnDark()
{
    QFETCH(QColor, color);
    QFETCH(QColor, background);
    QFETCH(bool, changed);
    const auto res = UiUtils::readableOnDark(color, background);
    QCOMPARE(res != color, changed);
    if (changed)
        QVERIFY(res.lightnessF() > color.lightnessF());
}

void ColorThemeTest::testReadableOnDark_data()
{
    QTest::addColumn<QColor>("color");
    QTest::addColumn<QColor>("background");
    QTest::addColumn<bool>("changed");
    const QColor dark(0x20, 0x20, 0x20);
    QTest::newRow("blue-on-dark") << QColor(Qt::blue) << dark << true;
    QTest::newRow("black-on-dark") << QColor(Qt::black) << dark << true;
    QTest::newRow("yellow-on-dark") << QColor(Qt::yellow) << dark << false;
    QTest::newRow("blue-on-white") << QColor(Qt::blue) << QColor(Qt::white) << false;
    QTest::newRow("yellow-on-white") << QColor(Qt::yellow) << QColor(Qt::white) << false;
    QTest::newRow("invalid") << QColor() << dark << false;
}

QTEST_MAIN(ColorThemeTest)
