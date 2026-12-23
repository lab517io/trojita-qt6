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

#ifndef GUI_HTMLDOCUMENT_H
#define GUI_HTMLDOCUMENT_H

#include <functional>
#include <memory>
#include <QPalette>
#include <QRect>
#include <QString>
#include <QTextDocument>
#include <QUrl>
#include <QVector>

class QPaintDevice;
class QPainter;

namespace Gui
{

/** @short A laid-out HTML document, rendered by litehtml

This class knows nothing about widgets, scrolling or the network. There is no JavaScript, no forms and no plugins. Whenever the
document wants an external resource (images, stylesheets), it asks the ResourceCallback. All coordinates are in unzoomed CSS
pixels relative to the document's top-left corner.

Text positions, as used by the selection and by searching, are offsets into plainText().
*/
class HtmlDocument
{
public:
    using ResourceCallback = std::function<QByteArray(const QUrl &)>;
    using RepaintCallback = std::function<void(const QRect &)>;

    explicit HtmlDocument(QPaintDevice *paintDevice);
    ~HtmlDocument();

    void setResourceCallback(const ResourceCallback &callback);
    void setRepaintCallback(const RepaintCallback &callback);
    void setPalette(const QPalette &palette);

    /** @short Parse the document

    The @arg userCss has a lower priority than whatever is in the document unless it's !important. The @arg width is just a hint
    about the upcoming layout().
    */
    void setHtml(const QString &html, const QString &userCss, const int width);
    /** @short Ask for this image once again because its data have just arrived

    This preserves the selection. The document has to be laid out again afterwards.
    */
    void reloadImage(const QUrl &url);
    /** @short Compute position of everything; returns false and clears the document if that would take way too long */
    bool layout(const int width);
    QSize size() const;
    void draw(QPainter *painter, const QRect &clip);

    /** @short Text of the complete document, including the line breaks between paragraphs */
    QString plainText() const;

    QString selectedText() const;
    void selectAll();
    void setSelection(const int from, const int to);
    void selectWordAt(const QPoint &pos);
    /** @short Offset of the character which is closest to the given point */
    int textPositionAt(const QPoint &pos) const;
    bool isTextAt(const QPoint &pos) const;

    /** @short Find and select the next match, wrapping around if needed */
    bool find(const QString &what, const QTextDocument::FindFlags flags);
    void setHighlight(const QString &what, const QTextDocument::FindFlags flags);
    QRect selectionRect() const;

    QUrl linkAt(const QPoint &pos) const;
    QUrl imageAt(const QPoint &pos) const;
    /** @short Start or pause an animated image, if there's one */
    bool toggleAnimationAt(const QPoint &pos);

    /** @short Is this document nested so deeply that it would exhaust the stack? */
    static bool isTooComplex(const QByteArray &utf8);
private:
    class Private;
    std::unique_ptr<Private> d;

    HtmlDocument(const HtmlDocument &) = delete;
    HtmlDocument &operator=(const HtmlDocument &) = delete;
};

}

#endif // GUI_HTMLDOCUMENT_H
