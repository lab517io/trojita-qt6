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

#include "SearchableView.h"
#include <QFontDatabase>
#include <QTextDocumentFragment>
#include "UiUtils/Color.h"

namespace Gui
{

PlainTextView::PlainTextView(QWidget *parent)
    : QPlainTextEdit(parent)
{
    setReadOnly(true);
    setFrameShape(QFrame::NoFrame);
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
}

QWidget *PlainTextView::searchedWidget()
{
    return this;
}

QString PlainTextView::selectedText() const
{
    return textCursor().selection().toPlainText();
}

bool PlainTextView::findText(const QString &text, const QTextDocument::FindFlags flags)
{
    auto cursor = textCursor();
    if (text.isEmpty()) {
        cursor.clearSelection();
        setTextCursor(cursor);
        return false;
    }
    if (find(text, flags))
        return true;
    // wrap around
    const auto original = cursor;
    cursor.movePosition(flags & QTextDocument::FindBackward ? QTextCursor::End : QTextCursor::Start);
    setTextCursor(cursor);
    if (find(text, flags))
        return true;
    setTextCursor(original);
    return false;
}

void PlainTextView::highlightText(const QString &text, const QTextDocument::FindFlags flags)
{
    static const int tooManyMatches = 5000;
    QList<QTextEdit::ExtraSelection> selections;
    if (!text.isEmpty()) {
        QTextEdit::ExtraSelection item;
        item.format.setBackground(UiUtils::tintColor(palette().color(QPalette::Base), QColor(0xff, 0xd0, 0, 0x80)));
        const auto forward = flags & ~QTextDocument::FindFlags(QTextDocument::FindBackward);
        for (auto cursor = document()->find(text, 0, forward);
             !cursor.isNull() && selections.size() < tooManyMatches;
             cursor = document()->find(text, cursor, forward)) {
            item.cursor = cursor;
            selections << item;
        }
    }
    setExtraSelections(selections);
}

bool PlainTextView::shouldHighlightByDefault() const
{
    return document()->characterCount() < 1024 * 1024;
}

}
