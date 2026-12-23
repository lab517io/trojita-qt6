/* ============================================================
*
* This file is a part of the rekonq project
*
* Copyright (C) 2008-2012 by Andrea Diamantini <adjam7 at gmail dot com>
* Copyright (C) 2009-2011 by Lionel Chauvin <megabigbug@yahoo.fr>
*
*
* This program is free software; you can redistribute it and/or
* modify it under the terms of the GNU General Public License as
* published by the Free Software Foundation; either version 2 of
* the License or (at your option) version 3 or any later version
* accepted by the membership of KDE e.V. (or its successor approved
* by the membership of KDE e.V.), which shall act as a proxy
* defined in Section 14 of version 3 of the license.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*
* You should have received a copy of the GNU General Public License
* along with this program.  If not, see <http://www.gnu.org/licenses/>.
*
* ============================================================ */


#include "FindBar.h"
#include <QCheckBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include "LineEdit.h"
#include "Gui/SearchableView.h"
#include "UiUtils/Color.h"
#include "UiUtils/IconLoader.h"

namespace Gui {

FindBar::FindBar(QWidget *parent)
    : QWidget(parent)
    , m_lineEdit(new LineEdit(this))
    , m_matchCase(new QCheckBox(tr("&Match case"), this))
    , m_highlightAll(new QCheckBox(tr("&Highlight all"), this)),
      m_associatedView(nullptr)
{
    QHBoxLayout *layout = new QHBoxLayout;

    // cosmetic
    layout->setContentsMargins(2, 0, 2, 0);

    // hide button
    QToolButton *hideButton = new QToolButton(this);
    hideButton->setAutoRaise(true);
    hideButton->setIcon(UiUtils::loadIcon(QStringLiteral("dialog-close")));
    hideButton->setShortcut(tr("Esc"));
    connect(hideButton, &QAbstractButton::clicked, this, &QWidget::hide);
    layout->addWidget(hideButton);
    layout->setAlignment(hideButton, Qt::AlignLeft | Qt::AlignTop);

    // label
    QLabel *label = new QLabel(tr("Find:"));
    layout->addWidget(label);

    // Find Bar signal
    connect(this, &FindBar::searchString, this, &FindBar::findText);

    // lineEdit, focusProxy
    setFocusProxy(m_lineEdit);
    m_lineEdit->setMaximumWidth(250);
    connect(m_lineEdit, &QLineEdit::textChanged, this, &FindBar::findText);
    layout->addWidget(m_lineEdit);

    // buttons
    QPushButton *findNext = new QPushButton(UiUtils::loadIcon(QStringLiteral("go-down")), tr("&Next"), this);
    findNext->setShortcut(tr("F3"));
    QPushButton *findPrev = new QPushButton(UiUtils::loadIcon(QStringLiteral("go-up")), tr("&Previous"), this);
    //: Translators: You can change this shortcut, but button names like Shift should not be localized here.
    //: That will break setting the shortcut. Button names will still appear localized in the UI.
    findPrev->setShortcut(tr("Shift+F3"));
    connect(findNext, &QAbstractButton::clicked, this, &FindBar::findNext);
    connect(findPrev, &QAbstractButton::clicked, this, &FindBar::findPrevious);
    layout->addWidget(findNext);
    layout->addWidget(findPrev);

    // Case sensitivity. Deliberately set so this is off by default.
    m_matchCase->setCheckState(Qt::Unchecked);
    m_matchCase->setTristate(false);
    connect(m_matchCase, &QAbstractButton::toggled, this, &FindBar::matchCaseUpdate);
    layout->addWidget(m_matchCase);

    // Hightlight All. On by default
    m_highlightAll->setCheckState(Qt::Checked);
    m_highlightAll->setTristate(false);
    connect(m_highlightAll, &QAbstractButton::toggled, this, &FindBar::updateHighlight);
    layout->addWidget(m_highlightAll);

    // stretching widget on the left
    layout->addStretch();

    setLayout(layout);

    // we start off hidden
    hide();
}


void FindBar::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (event->modifiers() == Qt::ShiftModifier) {
            findPrevious();
        } else {
            findNext();
        }
    }

    QWidget::keyPressEvent(event);
}


bool FindBar::matchCase() const
{
    return m_matchCase->isChecked();
}


bool FindBar::highlightAllState() const
{
    return m_highlightAll->isChecked();
}

void FindBar::resetAssociatedView()
{
    m_associatedView = nullptr;
    m_lineEdit->clear();
    QWidget::hide();
}

void FindBar::setVisible(bool visible)
{
    QWidget::setVisible(visible);

    if (!m_associatedView)
        return;

    if (visible) {
        const QString selectedText = m_associatedView->selectedText();
        if (!hasFocus() && !selectedText.isEmpty()) {
            const QString previousText = m_lineEdit->text();
            m_lineEdit->setText(selectedText);

            if (m_lineEdit->text() != previousText) {
                findPrevious();
            } else {
                updateHighlight();
            }
        } else if (selectedText.isEmpty()) {
            emit searchString(m_lineEdit->text());
        }

        m_lineEdit->setFocus();
        m_lineEdit->selectAll();
    } else {
        updateHighlight();

        // Clear the selection
        m_associatedView->findText(QString(), QTextDocument::FindFlags());
    }
}


void FindBar::notifyMatch(bool match)
{
    if (m_lineEdit->text().isEmpty()) {
        m_lineEdit->setPalette(QPalette());
    } else {
        QColor backgroundTint = match ? QColor(0, 0xff, 0, 0x20) : QColor(0xff, 0, 0, 0x20);
        QPalette p;
        p.setColor(QPalette::Base, UiUtils::tintColor(p.color(QPalette::Base), backgroundTint));
        m_lineEdit->setPalette(p);
    }
}

void FindBar::findText(const QString &search)
{
    if (!m_associatedView)
        return;
    _lastStringSearched = search;
    updateHighlight();
    findNext();
}


QTextDocument::FindFlags FindBar::findFlags() const
{
    return matchCase() ? QTextDocument::FindCaseSensitively : QTextDocument::FindFlags();
}

void FindBar::find(FindBar::FindDirection dir)
{
    if (!m_associatedView || isHidden())
        return;

    auto options = findFlags();
    if (dir == Backward)
        options |= QTextDocument::FindBackward;
    notifyMatch(m_associatedView->findText(_lastStringSearched, options));
}

void FindBar::findNext()
{
    find(FindBar::Forward);
}

void FindBar::findPrevious()
{
    find(FindBar::Backward);
}


void FindBar::matchCaseUpdate()
{
    if (!m_associatedView)
        return;

    // start with the current match again
    m_associatedView->findText(_lastStringSearched, QTextDocument::FindBackward);
    findNext();
    updateHighlight();
}


void FindBar::updateHighlight()
{
    if (!m_associatedView)
        return;

    m_associatedView->highlightText(!isHidden() && highlightAllState() ? _lastStringSearched : QString(), findFlags());
}

void FindBar::setAssociatedView(SearchableView *view)
{
    if (m_associatedView)
        disconnect(m_associatedView->searchedWidget(), nullptr, this, nullptr);

    m_associatedView = view;

    if (m_associatedView) {
        m_highlightAll->setChecked(m_associatedView->shouldHighlightByDefault());
        // Automatically hide this FindBar widget when the underlying view goes away
        connect(m_associatedView->searchedWidget(), &QObject::destroyed, this, &FindBar::resetAssociatedView);
    }
}

}
