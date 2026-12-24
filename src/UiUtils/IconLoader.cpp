/* Copyright (C) 2006 - 2015 Jan Kundrát <jkt@kde.org>
   Copyright (C) 2016 Luís Pereira <luis.artur.pereira@gmail.com>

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

#include "IconLoader.h"
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QPixmapCache>
#include <QSvgRenderer>
#include "UiUtils/Color.h"

namespace UiUtils {

static void cleanup_icon_cache();
namespace {
    struct Cache : public QHash<QString, QIcon>
    {
        Cache()
        {
            qAddPostRoutine(cleanup_icon_cache);
        }
    };

    /** @short Color of the lines in our icons which is supposed to match the color of the text */
    const char lineColor[] = "#4d4d4d";

    /** @short An icon whose dark lines are painted by the color of the text when using a dark palette

    The palette is checked each time, so the icons which are already in use adapt to a changed color theme.
    */
    class AdaptiveIconEngine : public QIconEngine
    {
    public:
        AdaptiveIconEngine(const QIcon &original, const QString &svgFile)
            : m_original(original)
            , m_svgFile(svgFile)
        {
        }

        void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
        {
            if (isDark(QGuiApplication::palette()))
                painter->drawPixmap(rect, brightPixmap(rect.size() * painter->device()->devicePixelRatio(), mode, state));
            else
                m_original.paint(painter, rect, Qt::AlignCenter, mode, state);
        }

        QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
        {
            if (isDark(QGuiApplication::palette()))
                return brightPixmap(m_original.actualSize(size, mode, state), mode, state);
            return m_original.pixmap(size, 1.0, mode, state);
        }

        QSize actualSize(const QSize &size, QIcon::Mode mode, QIcon::State state) override
        {
            return m_original.actualSize(size, mode, state);
        }

        QList<QSize> availableSizes(QIcon::Mode mode, QIcon::State state) override
        {
            return m_original.availableSizes(mode, state);
        }

        QIconEngine *clone() const override
        {
            return new AdaptiveIconEngine(*this);
        }

        bool isNull() override
        {
            return m_original.isNull();
        }

    private:
        QPixmap brightPixmap(const QSize &size, const QIcon::Mode mode, const QIcon::State state) const
        {
            if (size.isEmpty())
                return QPixmap();
            const QString color = QGuiApplication::palette().color(QPalette::Active, QPalette::WindowText).name();
            const QString key = QStringLiteral("trojita-icon-%1-%2-%3x%4").arg(
                        m_svgFile, color, QString::number(size.width()), QString::number(size.height()));
            QPixmap res;
            if (!QPixmapCache::find(key, &res)) {
                QFile file(m_svgFile);
                if (!file.open(QIODevice::ReadOnly))
                    return QPixmap();
                QSvgRenderer renderer(file.readAll().replace(lineColor, color.toLatin1()));
                renderer.setAspectRatioMode(Qt::KeepAspectRatio);
                res = QPixmap(size);
                res.fill(Qt::transparent);
                QPainter painter(&res);
                renderer.render(&painter);
                painter.end();
                QPixmapCache::insert(key, res);
            }
            // Let Qt do the usual effects for disabled and selected icons
            return mode == QIcon::Normal ? res : QIcon(res).pixmap(size, 1.0, mode, state);
        }

        QIcon m_original;
        QString m_svgFile;
    };

    /** @short Make sure that our own icon remains visible on a dark background */
    QIcon adaptiveIcon(const QIcon &original, const QString &svgFile)
    {
        QFile file(svgFile);
        if (!file.open(QIODevice::ReadOnly) || !file.readAll().contains(lineColor))
            return original;
        return QIcon(new AdaptiveIconEngine(original, svgFile));
    }
}

Q_GLOBAL_STATIC(Cache, iconDict)

static void cleanup_icon_cache()
{
    iconDict()->clear();
}


/** @short Wrapper around the QIcon::fromTheme with sane fallback
 *
 * The issue with the QIcon::fromTheme is that it does not really work on non-X11
 * platforms, unless you ship your own theme index and specify your theme name.
 * In Trojitá, we do not really want to hardcode anything, because the
 * preference is to use whatever is available from the current theme, but *also*
 * provide an icon as a fallback. And that is exactly why this function is here.
 * */
QIcon loadIcon(const QString &name)
{
    auto it = iconDict()->constFind(name);
    if (it != iconDict()->constEnd())
        return *it;

    auto overrideIcon = QStringLiteral(":/icons/%1/%2.svg").arg(QIcon::themeName(), name);
    if (QFileInfo(overrideIcon).exists()) {
        QIcon icon = adaptiveIcon(QIcon(overrideIcon), overrideIcon);
        iconDict()->insert(name, icon);
        return icon;
    }

    // A QIcon(QString) constructor creates non-null QIcons, even though the resulting icon will
    // not ever return a valid and usable pixmap. This means that we have to actually look at the
    // icon's pixmap to find out what to return.
    // If we do not do that, the GUI shows empty pixmaps instead of a text fallback, which is
    // clearly suboptimal.
    const auto bundledName = QStringLiteral(":/icons/%1").arg(name);
    QIcon res = QIcon::fromTheme(name, adaptiveIcon(QIcon(bundledName), bundledName + QLatin1String(".svg")));
    if (res.pixmap(QSize(16, 16)).isNull()) {
        res = QIcon();
    }
    iconDict()->insert(name, res);
    return res;
}

/** @short Our own SVG icon, no matter what the current icon theme offers */
QIcon bundledIcon(const QString &name)
{
    const auto fileName = QStringLiteral(":/icons/%1.svg").arg(name);
    return adaptiveIcon(QIcon(fileName), fileName);
}

}
