/* Copyright (C) 2006 - 2014 Jan Kundrát <jkt@flaska.net>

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

#include "UiUtils/Color.h"
#include <cmath>
#include <QColor>
#include <QPalette>

namespace UiUtils {

namespace {

/** @short Relative luminance as defined by WCAG */
qreal luminance(const QColor &color)
{
    auto linear = [](const qreal c) { return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
}

}

/** @short Return the source color tinted with the tintColor

This is shamelessly stolen from Qt5's qtquick1 module.
*/
QColor tintColor(const QColor &color, const QColor &tintColor)
{
    QColor finalColor;
    int a = tintColor.alpha();
    if (a == 0xff) {
        finalColor = tintColor;
    } else if (a == 0x00) {
        finalColor = color;
    } else {
        qreal a = tintColor.alphaF();
        qreal inv_a = 1.0 - a;

        finalColor.setRgbF(tintColor.redF() * a + color.redF() * inv_a,
                           tintColor.greenF() * a + color.greenF() * inv_a,
                           tintColor.blueF() * a + color.blueF() * inv_a,
                           a + inv_a * color.alphaF());
    }
    return finalColor;
}

/** @short Does this palette use bright text on a dark background? */
bool isDark(const QPalette &palette)
{
    return palette.color(QPalette::Active, QPalette::Window).lightnessF()
            < palette.color(QPalette::Active, QPalette::WindowText).lightnessF();
}

/** @short Make the color brighter if it would be hard to read on a dark background

Colors are returned unchanged when the background is bright.
*/
QColor readableOnDark(const QColor &color, const QColor &background)
{
    const qreal backgroundLuminance = luminance(background);
    if (!color.isValid() || backgroundLuminance > 0.18)
        return color;
    QColor res = color;
    QColor white(Qt::white);
    white.setAlphaF(0.1f);
    // 4.5:1 is what WCAG requires for an ordinary text
    for (int i = 0; i < 30 && (luminance(res) + 0.05) / (backgroundLuminance + 0.05) < 4.5; ++i)
        res = tintColor(res, white);
    return res;
}

}
