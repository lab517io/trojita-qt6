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
#ifndef EMBEDDEDWEBVIEW_H
#define EMBEDDEDWEBVIEW_H

#include <map>
#include <memory>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QSettings>
#include <QUrl>
#include <QWidget>
#include "Gui/SearchableView.h"

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace Gui
{

class HtmlDocument;

/** @short A widget for showing a HTML document, a plain text or an image

  There is no JavaScript, no plugins, no forms and no frames. Everything that gets loaded, including the images and stylesheets,
  goes through the provided QNetworkAccessManager. That is the only place which decides about what is allowed.

  The widget has no scroll bars. It resizes itself to show all required contents, and it is expected that one of its parents is a
  scroll area.

  Note that you still have to provide a proper eventFilter in the parent widget
  (and register it for use).

  @see Gui::MessageView

  */
class EmbeddedWebView: public QWidget, public SearchableView
{
    Q_OBJECT
public:
    enum class ColorScheme {
        /** @short System's color scheme, but let the content override this */
        System,
        /** @short System's color scheme adjusted towards a compromise for reasonable contrats on funny backgrounds */
        AdjustedSystem,
        /** @short Use boring black-text-on-white-background */
        BlackOnWhite,
        /** @short System's color scheme, but use a bright background for HTML content which comes with its own colors

        The numeric values are stored in the settings, so new items have to be added to the end.
        */
        Automatic,
    };

    EmbeddedWebView(QWidget *parent, QNetworkAccessManager *networkManager, QSettings *profileSettings);
    ~EmbeddedWebView() override;
    QSize sizeHint() const override;
    QWidget *scrollParent() const;
    void setStaticWidth(int staticWidth);
    int staticWidth() const;
    /** @short Do not resize the widget according to its content */
    void setFixedViewport(const QSize &size);
    /** @short How to identify the application in HTTP requests */
    void setUserAgent(const QString &userAgent);
    static std::map<ColorScheme, QString> supportedColorSchemes();

    void load(const QUrl &url);
    void setHtml(const QString &html);
    QString plainText() const;
    qreal zoomFactor() const;
    void setZoomFactor(const qreal factor);
    QUrl linkAt(const QPoint &pos) const;
    QUrl imageAt(const QPoint &pos) const;

    QWidget *searchedWidget() override;
    QString selectedText() const override;
    bool findText(const QString &text, const QTextDocument::FindFlags flags) override;
    void highlightText(const QString &text, const QTextDocument::FindFlags flags) override;
    bool shouldHighlightByDefault() const override;
public slots:
    void changeColorScheme(const ColorScheme colorScheme);
    void reload();
    void copySelection();
    void selectAll();
signals:
    void loadStarted();
    void loadFinished(bool ok);
    /** @short Mouse is over a link; an empty string means that it has left it */
    void linkHovered(const QString &link);
    /** @short A link using a scheme which is only meaningful to the owner of this widget */
    void internalLinkClicked(const QUrl &url);
protected:
    void changeEvent(QEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void showEvent(QShowEvent *se) override;
    void addCustomStylesheet(const QString &css);
    void constrainSize();

    QAction *m_copyAction;
    QAction *m_selectAllAction;
private:
    void findScrollParent();
    void loadColorScheme();
    void setColorScheme(const ColorScheme colorScheme);
    QString userStylesheet() const;
    /** @short Rebuild the document from the source code, e.g. due to a change of colors */
    void rebuildDocument();
    int availableWidth() const;
    void replaceByPlainText();
    QByteArray resource(const QUrl &url);
    void requestMissingResources();
    void resourceArrived(const QUrl &url, QNetworkReply *reply);
    void applyNewResources();
    void dropResources();
    QNetworkReply *get(const QUrl &url);
    QPoint toDocument(const QPoint &pos) const;
    void updateHover(const QPoint &pos);
    void scrollToSelection();
    bool needsBrightBackground() const;
    static QString errorPage(const QNetworkReply *reply);
private slots:
    void autoScroll();
    void slotLinkClicked(const QUrl &url);
    void slotContentLoaded();
private:
    std::unique_ptr<HtmlDocument> m_document;
    QNetworkAccessManager *m_networkManager;
    QString m_html;
    /** @short Does the current HTML code, as opposed to our own markup, specify any colors? */
    bool m_hasOwnColors;
    QUrl m_url;
    QUrl m_hoveredLink;
    QPointer<QNetworkReply> m_contentReply;
    /** @short Everything that has been downloaded, including failures (null data) */
    QHash<QUrl, QByteArray> m_resources;
    QHash<QUrl, QPointer<QNetworkReply>> m_pendingResources;
    QSet<QUrl> m_missingResources;
    QSet<QUrl> m_newResources;
    /** @short Stylesheets affect everything, so their arrival requires a complete rebuild */
    bool m_needsRebuild;
    bool m_insideSetHtml;
    qreal m_zoomFactor;
    QSize m_fixedViewport;
    QString m_userAgent;
    QPoint m_pressPosition;
    int m_selectionAnchor;
    bool m_isSelecting;

    QWidget *m_scrollParent;
    int m_scrollParentPadding;
    int m_resizeInProgress;
    QTimer *m_autoScrollTimer;
    QTimer *m_sizeContrainTimer;
    QTimer *m_newResourcesTimer;
    int m_autoScrollPixels;
    int m_staticWidth;
    QString m_customCss;
    QSettings *m_settings;
protected:
    ColorScheme m_colorScheme;
};

}

Q_DECLARE_METATYPE(Gui::EmbeddedWebView::ColorScheme)

#endif // EMBEDDEDWEBVIEW_H
