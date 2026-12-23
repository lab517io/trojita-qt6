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

#ifndef GUI_SEARCHABLEVIEW_H
#define GUI_SEARCHABLEVIEW_H

#include <QPlainTextEdit>
#include <QString>
#include <QTextDocument>

namespace Gui
{

/** @short Interface of a widget which can be searched through via the FindBar */
class SearchableView
{
public:
    virtual ~SearchableView() {}
    virtual QWidget *searchedWidget() = 0;
    virtual QString selectedText() const = 0;
    /** @short Find the next match, wrapping around, and make sure that it is visible

    An empty string just clears the selection.
    */
    virtual bool findText(const QString &text, const QTextDocument::FindFlags flags) = 0;
    /** @short Highlight all matches; an empty string removes any highlights */
    virtual void highlightText(const QString &text, const QTextDocument::FindFlags flags) = 0;
    /** @short Highlighting might be too slow for some content */
    virtual bool shouldHighlightByDefault() const = 0;
};

/** @short A read-only view of plaintext data, such as the source code of a message */
class PlainTextView : public QPlainTextEdit, public SearchableView
{
    Q_OBJECT
public:
    explicit PlainTextView(QWidget *parent);
    QWidget *searchedWidget() override;
    QString selectedText() const override;
    bool findText(const QString &text, const QTextDocument::FindFlags flags) override;
    void highlightText(const QString &text, const QTextDocument::FindFlags flags) override;
    bool shouldHighlightByDefault() const override;
};

}

#endif // GUI_SEARCHABLEVIEW_H
