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
#include "EmbeddedWebView.h"
#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDebug>
#include <QDesktopServices>
#include <QLayout>
#include <QStackedLayout>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QtMath>
#include "Common/SettingsNames.h"
#include "Gui/HtmlDocument.h"
#include "Gui/MessageView.h"
#include "Gui/Util.h"
#include "Imap/Encoders.h"
#include "UiUtils/Color.h"
#include "UiUtils/IconLoader.h"

namespace {

/** @short Does the HTML code set colors of the text or of its background? */
bool specifiesColors(const QString &html)
{
    // This is just a heuristic; a false positive merely leads to a bright background
    static const QRegularExpression colorRe(QStringLiteral("(?<![\\w-])(color|bgcolor|background|background-color)\\s*[:=]"),
                                            QRegularExpression::CaseInsensitiveOption);
    return colorRe.match(html).hasMatch();
}

/** @short RAII pattern for counter manipulation */
class Incrementor {
    int *m_int;
public:
    Incrementor(int *what): m_int(what)
    {
        ++(*m_int);
    }
    ~Incrementor()
    {
        --(*m_int);
        Q_ASSERT(*m_int >= 0);
    }
};

/** @short Find out what charset is used by a HTML document when the MIME headers didn't say that */
QByteArray sniffHtmlCharset(const QByteArray &data)
{
    if (data.startsWith("\xef\xbb\xbf"))
        return QByteArrayLiteral("utf-8");
    if (data.startsWith("\xff\xfe") || data.startsWith("\xfe\xff"))
        return QByteArrayLiteral("utf-16");
    static const QRegularExpression re(QStringLiteral("<meta[^>]*charset\\s*=\\s*[\"']?\\s*([a-z0-9_:.-]+)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(QString::fromLatin1(data.left(4096)));
    if (match.hasMatch())
        return match.captured(1).toLatin1();
    return QByteArray();
}

bool isValidUtf8(const QByteArray &data)
{
    return QString::fromUtf8(data).toUtf8() == data;
}

QString decodeHtml(const QByteArray &data, const QByteArray &charsetFromHeader)
{
    QByteArray charset = charsetFromHeader.isEmpty() ? sniffHtmlCharset(data) : charsetFromHeader;
    if (charset.isEmpty())
        charset = isValidUtf8(data) ? QByteArrayLiteral("utf-8") : QByteArrayLiteral("windows-1252");
    QString res = Imap::decodeByteArray(data, charset);
    if (res.startsWith(QChar(QChar::ByteOrderMark)))
        res.remove(0, 1);
    return res;
}

/** @short Decode the data: URL, RFC 2397 */
QByteArray decodeDataUrl(const QUrl &url)
{
    const QByteArray raw = url.toEncoded(QUrl::RemoveScheme);
    const int comma = raw.indexOf(',');
    if (comma == -1)
        return QByteArray();
    const QByteArray payload = QByteArray::fromPercentEncoding(raw.mid(comma + 1));
    return raw.left(comma).toLower().endsWith(";base64") ? QByteArray::fromBase64(payload) : payload;
}

}

namespace Gui
{

EmbeddedWebView::EmbeddedWebView(QWidget *parent, QNetworkAccessManager *networkManager, QSettings *profileSettings)
    : QWidget(parent)
    , m_document(new HtmlDocument(this))
    , m_networkManager(networkManager)
    , m_hasOwnColors(false)
    , m_needsRebuild(false)
    , m_insideSetHtml(false)
    , m_zoomFactor(1)
    , m_selectionAnchor(-1)
    , m_isSelecting(false)
    , m_scrollParent(nullptr)
    , m_scrollParentPadding(0)
    , m_resizeInProgress(0)
    , m_autoScrollPixels(0)
    , m_staticWidth(0)
    , m_settings(profileSettings)
    , m_colorScheme(ColorScheme::Automatic)
{
    // set to expanding, ie. "freely" - this is important so the widget will attempt to shrink below the sizehint!
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus); // not by the wheel
    setMouseTracking(true);

    m_document->setResourceCallback([this](const QUrl &url) { return resource(url); });
    m_document->setRepaintCallback([this](const QRect &rect) {
        update(QRectF(rect.x() * m_zoomFactor, rect.y() * m_zoomFactor,
                      rect.width() * m_zoomFactor, rect.height() * m_zoomFactor).toAlignedRect());
    });

    // Setup shortcuts for standard actions
    m_copyAction = new QAction(tr("Copy"), this);
    m_copyAction->setShortcut(tr("Ctrl+C"));
    m_copyAction->setShortcutContext(Qt::WidgetShortcut);
    connect(m_copyAction, &QAction::triggered, this, &EmbeddedWebView::copySelection);
    addAction(m_copyAction);
    m_selectAllAction = new QAction(tr("Select All"), this);
    m_selectAllAction->setShortcut(QKeySequence::SelectAll);
    m_selectAllAction->setShortcutContext(Qt::WidgetShortcut);
    connect(m_selectAllAction, &QAction::triggered, this, &EmbeddedWebView::selectAll);
    addAction(m_selectAllAction);

    m_autoScrollTimer = new QTimer(this);
    m_autoScrollTimer->setInterval(50);
    connect(m_autoScrollTimer, &QTimer::timeout, this, &EmbeddedWebView::autoScroll);

    m_sizeContrainTimer = new QTimer(this);
    m_sizeContrainTimer->setInterval(50);
    m_sizeContrainTimer->setSingleShot(true);
    connect(m_sizeContrainTimer, &QTimer::timeout, this, &EmbeddedWebView::constrainSize);

    // Messages with many images would otherwise cause a new layout for each of them
    m_newResourcesTimer = new QTimer(this);
    m_newResourcesTimer->setInterval(50);
    m_newResourcesTimer->setSingleShot(true);
    connect(m_newResourcesTimer, &QTimer::timeout, this, &EmbeddedWebView::applyNewResources);

    setContextMenuPolicy(Qt::NoContextMenu);
    findScrollParent();
    loadColorScheme();
}

EmbeddedWebView::~EmbeddedWebView()
{
    dropResources();
}

QNetworkReply *EmbeddedWebView::get(const QUrl &url)
{
    QNetworkRequest req(url);
    // Remote content must not be able to recognize the user when they open another message
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    if (!m_userAgent.isEmpty())
        req.setHeader(QNetworkRequest::UserAgentHeader, m_userAgent);
    return m_networkManager->get(req);
}

/** @short Forget about all auxiliary data and cancel any network activity */
void EmbeddedWebView::dropResources()
{
    if (m_contentReply) {
        disconnect(m_contentReply, nullptr, this, nullptr);
        m_contentReply->abort();
        m_contentReply->deleteLater();
        m_contentReply = nullptr;
    }
    const auto pending = m_pendingResources.values();
    m_pendingResources.clear();
    for (const auto &reply : pending) {
        if (!reply)
            continue; // the QNAM is already gone
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    m_resources.clear();
    m_missingResources.clear();
    m_newResources.clear();
    m_needsRebuild = false;
    m_newResourcesTimer->stop();
}

void EmbeddedWebView::load(const QUrl &url)
{
    dropResources();
    m_url = url;
    emit loadStarted();
    m_contentReply = get(url);
    connect(m_contentReply.data(), &QNetworkReply::finished, this, &EmbeddedWebView::slotContentLoaded);
}

void EmbeddedWebView::reload()
{
    if (!m_url.isEmpty())
        load(m_url);
}

void EmbeddedWebView::slotContentLoaded()
{
    auto reply = m_contentReply.data();
    Q_ASSERT(reply);
    m_contentReply = nullptr;
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        m_hasOwnColors = false;
        setHtml(errorPage(reply));
        emit loadFinished(false);
        return;
    }

    const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString();
    const QString mimeType = contentType.section(QLatin1Char(';'), 0, 0).trimmed().toLower();
    static const QRegularExpression charsetRe(QStringLiteral("charset\\s*=\\s*\"?([^\\s\";]+)"), QRegularExpression::CaseInsensitiveOption);
    const QByteArray charset = charsetRe.match(contentType).captured(1).toLatin1();
    const QByteArray data = reply->readAll();
    m_hasOwnColors = false;

    if (mimeType == QLatin1String("text/html") || mimeType == QLatin1String("application/xhtml+xml")) {
        const QString html = decodeHtml(data, charset);
        m_hasOwnColors = specifiesColors(html);
        setHtml(html);
    } else if (mimeType.startsWith(QLatin1String("image/"))) {
        m_resources[m_url] = data;
        setHtml(QStringLiteral("<html><body style=\"margin: 0\"><img src=\"%1\"/></body></html>")
                .arg(QString::fromUtf8(m_url.toEncoded()).toHtmlEscaped()));
    } else {
        QString text = Imap::decodeByteArray(data, charset);
        text.remove(QLatin1Char('\r'));
        setHtml(QStringLiteral("<html><body><pre>%1</pre></body></html>").arg(text.toHtmlEscaped()));
    }
    emit loadFinished(true);
}

QString EmbeddedWebView::errorPage(const QNetworkReply *reply)
{
    if (reply->url().scheme() == QLatin1String("trojita-imap")) {
        QString emblem;
        switch (reply->error()) {
        case QNetworkReply::TimeoutError:
            emblem = QStringLiteral("network-disconnect");
            break;
        case QNetworkReply::ContentNotFoundError:
        case QNetworkReply::UnknownProxyError:
            emblem = QStringLiteral("emblem-error");
            break;
        default:
            break;
        }
        if (!emblem.isNull()) {
            return QStringLiteral(
                        "<img src=\"%2\" style=\"vertical-align: middle\"/>"
                        "<span style=\"font-family: sans-serif; color: gray; margin-left: 0.5em\">%1</span>")
                    .arg(reply->errorString().toHtmlEscaped(),
                         Util::iconAsDataUrl(UiUtils::bundledIcon(emblem), 32));
        }
    }
    return QStringLiteral("<pre>%1</pre>").arg(reply->errorString().toHtmlEscaped());
}

void EmbeddedWebView::setHtml(const QString &html)
{
    m_html = html;
    rebuildDocument();
}

void EmbeddedWebView::rebuildDocument()
{
    if (m_html.isNull())
        return;

    if (HtmlDocument::isTooComplex(m_html.toUtf8()))
        replaceByPlainText();

    m_needsRebuild = false;
    m_newResources.clear();
    m_insideSetHtml = true;
    m_document->setPalette(palette());
    m_document->setHtml(m_html, userStylesheet(), availableWidth() / m_zoomFactor);
    m_insideSetHtml = false;
    m_isSelecting = false;
    m_selectionAnchor = -1;
    constrainSize();
    requestMissingResources();
}

/** @short Strip all formatting; used for malicious messages */
void EmbeddedWebView::replaceByPlainText()
{
    static const QRegularExpression invisibleRe(QStringLiteral("<(script|style|head)\\b.*?</\\1\\s*>"),
                                                QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tagRe(QStringLiteral("<[^>]*>"));
    QString text = m_html;
    text.remove(invisibleRe).remove(tagRe).remove(QLatin1Char('<'));
    m_html = QStringLiteral("<p><i>%1</i></p><pre>%2</pre>").arg(
                tr("This message is too complex to be displayed with its formatting.").toHtmlEscaped(), text);
}

/** @short The document is asking for some data

This is called from the middle of parsing or layouting, so it is not possible to wait for the network. In fact, it is not even safe to
initiate the request from here because the QNAM's signals could lead to some reentrancy.
*/
QByteArray EmbeddedWebView::resource(const QUrl &url)
{
    if (url.scheme() == QLatin1String("data"))
        return decodeDataUrl(url);
    const auto it = m_resources.constFind(url);
    if (it != m_resources.constEnd())
        return *it;
    if (!m_pendingResources.contains(url)) {
        m_missingResources.insert(url);
        if (!m_insideSetHtml)
            QTimer::singleShot(0, this, [this]() { requestMissingResources(); });
    }
    return QByteArray();
}

void EmbeddedWebView::requestMissingResources()
{
    // Someone might want to exhaust our memory
    static const int tooManyResources = 2000;

    const auto missing = m_missingResources;
    m_missingResources.clear();
    for (const auto &url : missing) {
        if (m_pendingResources.contains(url) || m_resources.contains(url))
            continue;
        if (!url.isValid() || url.scheme().isEmpty() || m_pendingResources.size() + m_resources.size() > tooManyResources) {
            m_resources[url] = QByteArray();
            continue;
        }
        auto reply = get(url);
        m_pendingResources[url] = reply;
        connect(reply, &QNetworkReply::finished, this, [this, url, reply]() { resourceArrived(url, reply); });
    }
}

void EmbeddedWebView::resourceArrived(const QUrl &url, QNetworkReply *reply)
{
    m_pendingResources.remove(url);
    reply->deleteLater();
    const QByteArray data = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
    m_resources[url] = data;
    if (!data.isEmpty()) {
        if (reply->header(QNetworkRequest::ContentTypeHeader).toString().startsWith(QLatin1String("text/css"), Qt::CaseInsensitive))
            m_needsRebuild = true;
        else
            m_newResources.insert(url);
    }
    if (m_pendingResources.isEmpty()) {
        applyNewResources();
    } else if (!m_newResourcesTimer->isActive()) {
        m_newResourcesTimer->start();
    }
}

void EmbeddedWebView::applyNewResources()
{
    m_newResourcesTimer->stop();
    if (m_needsRebuild) {
        rebuildDocument();
        return;
    }
    if (m_newResources.isEmpty())
        return;
    const auto urls = m_newResources;
    m_newResources.clear();
    for (const auto &url : urls)
        m_document->reloadImage(url);
    constrainSize();
}

void EmbeddedWebView::setFixedViewport(const QSize &size)
{
    m_fixedViewport = size;
    setFixedSize(size);
}

void EmbeddedWebView::setUserAgent(const QString &userAgent)
{
    m_userAgent = userAgent;
}

void EmbeddedWebView::constrainSize()
{
    // Prevent expensive operation where a resize triggers one extra resizing operation.
    Incrementor dummy(&m_resizeInProgress);
    if (m_resizeInProgress > 1)
        return;

    if (m_fixedViewport.isEmpty() && !m_scrollParent && !m_staticWidth)
        return; // should not happen but who knows

    const int available = availableWidth();
    if (!m_document->layout(available / m_zoomFactor)) {
        replaceByPlainText();
        m_document->setHtml(m_html, userStylesheet(), available / m_zoomFactor);
        m_document->layout(available / m_zoomFactor);
    }
    if (m_fixedViewport.isEmpty()) {
        const QSize documentSize = m_document->size();
        // fix the widgets size so the layout doesn't have much choice
        setFixedSize(qBound(available, qCeil(documentSize.width() * m_zoomFactor), QWIDGETSIZE_MAX),
                     qBound(1, qCeil(documentSize.height() * m_zoomFactor), QWIDGETSIZE_MAX));
    }
    m_sizeContrainTimer->stop(); // we caused spurious resize events
    update();
}

int EmbeddedWebView::availableWidth() const
{
    if (!m_fixedViewport.isEmpty())
        return m_fixedViewport.width();
    if (m_staticWidth)
        return m_staticWidth;
    // the m_scrollParentPadding measures the summed up horizontal paddings of this view compared to
    // its m_scrollParent
    return m_scrollParent ? qMax(32, m_scrollParent->width() - m_scrollParentPadding) : 600;
}

QPoint EmbeddedWebView::toDocument(const QPoint &pos) const
{
    return QPoint(qFloor(pos.x() / m_zoomFactor), qFloor(pos.y() / m_zoomFactor));
}

void EmbeddedWebView::paintEvent(QPaintEvent *e)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.scale(m_zoomFactor, m_zoomFactor);
    const QRect rect = e->rect();
    m_document->draw(&painter, QRect(toDocument(rect.topLeft()), toDocument(rect.bottomRight()) + QPoint(1, 1)));
}

QString EmbeddedWebView::plainText() const
{
    return m_document->plainText();
}

qreal EmbeddedWebView::zoomFactor() const
{
    return m_zoomFactor;
}

void EmbeddedWebView::setZoomFactor(const qreal factor)
{
    m_zoomFactor = qBound(0.2, factor, 10.0);
    constrainSize();
}

QUrl EmbeddedWebView::linkAt(const QPoint &pos) const
{
    return m_document->linkAt(toDocument(pos));
}

QUrl EmbeddedWebView::imageAt(const QPoint &pos) const
{
    return m_document->imageAt(toDocument(pos));
}

QWidget *EmbeddedWebView::searchedWidget()
{
    return this;
}

QString EmbeddedWebView::selectedText() const
{
    return m_document->selectedText();
}

void EmbeddedWebView::copySelection()
{
    const QString text = selectedText();
    if (!text.isEmpty())
        QApplication::clipboard()->setText(text);
}

void EmbeddedWebView::selectAll()
{
    m_document->selectAll();
    update();
}

bool EmbeddedWebView::findText(const QString &text, const QTextDocument::FindFlags flags)
{
    const bool found = m_document->find(text, flags);
    update();
    if (found)
        scrollToSelection();
    return found;
}

void EmbeddedWebView::highlightText(const QString &text, const QTextDocument::FindFlags flags)
{
    m_document->setHighlight(text, flags);
    update();
}

bool EmbeddedWebView::shouldHighlightByDefault() const
{
    // highlighting is fancy, but it could be expensive - disable by default for fat messages
    return !m_staticWidth;
}

void EmbeddedWebView::scrollToSelection()
{
    auto container = qobject_cast<QAbstractScrollArea *>(m_scrollParent);
    if (!container)
        return;
    const QRect rect = m_document->selectionRect();
    QWidget *viewport = container->viewport();
    const QPoint topLeft = mapTo(viewport, rect.topLeft() * m_zoomFactor);
    const QPoint bottomRight = mapTo(viewport, rect.bottomRight() * m_zoomFactor);
    if (topLeft.y() < 0 || bottomRight.y() > viewport->height()) {
        auto bar = container->verticalScrollBar();
        bar->setValue(bar->value() + topLeft.y() - viewport->height() / 4);
    }
    if (topLeft.x() < 0 || bottomRight.x() > viewport->width()) {
        auto bar = container->horizontalScrollBar();
        bar->setValue(bar->value() + topLeft.x() - viewport->width() / 4);
    }
}

void EmbeddedWebView::slotLinkClicked(const QUrl &url)
{
    // Only allow external http:// and https:// links for safety reasons
    if (url.scheme().toLower() == QLatin1String("http") || url.scheme().toLower() == QLatin1String("https")) {
        QDesktopServices::openUrl(url);
    } else if (url.scheme().toLower() == QLatin1String("mailto")) {
        // The mailto: scheme is registered by Gui::MainWindow and handled internally;
        // even if it wasn't, opening a third-party application in response to a
        // user-initiated click does not pose a security risk
        QUrl betterUrl(url);
        betterUrl.setScheme(url.scheme().toLower());
        QDesktopServices::openUrl(betterUrl);
    } else {
        emit internalLinkClicked(url);
    }
}

void EmbeddedWebView::changeEvent(QEvent *e)
{
    QWidget::changeEvent(e);
    if (e->type() == QEvent::ParentChange) {
        findScrollParent();
    } else if (e->type() == QEvent::PaletteChange) {
        rebuildDocument();
    }
}

bool EmbeddedWebView::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_scrollParent) {
        if (e->type() == QEvent::Resize) {
            if (!m_staticWidth)
                m_sizeContrainTimer->start();
        } else if (e->type() == QEvent::Enter) {
            m_autoScrollPixels = 0;
            m_autoScrollTimer->stop();
        }
    }
    return QWidget::eventFilter(o, e);
}

void EmbeddedWebView::autoScroll()
{
    if (!(m_scrollParent && m_autoScrollPixels)) {
        m_autoScrollPixels = 0;
        m_autoScrollTimer->stop();
        return;
    }
    if (QScrollBar *bar = static_cast<QAbstractScrollArea*>(m_scrollParent)->verticalScrollBar()) {
        bar->setValue(bar->value() + m_autoScrollPixels);
    }
}

void EmbeddedWebView::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(e);
        return;
    }
    m_pressPosition = e->pos();
    m_isSelecting = false;
    const int position = m_document->textPositionAt(toDocument(e->pos()));
    if (e->modifiers() == Qt::ShiftModifier && m_selectionAnchor != -1) {
        m_isSelecting = true;
        m_document->setSelection(m_selectionAnchor, position);
    } else {
        m_selectionAnchor = position;
        m_document->setSelection(0, 0);
    }
    update();
    e->accept();
}

void EmbeddedWebView::mouseMoveEvent(QMouseEvent *e)
{
    if (e->buttons() & Qt::LeftButton) {
        if (!m_isSelecting && m_selectionAnchor != -1
                && (e->pos() - m_pressPosition).manhattanLength() >= QApplication::startDragDistance()) {
            m_isSelecting = true;
        }
        if (m_isSelecting && m_selectionAnchor != -1) {
            m_document->setSelection(m_selectionAnchor, m_document->textPositionAt(toDocument(e->pos())));
            update();
        }
        if (m_scrollParent) {
            m_autoScrollPixels = 0;
            const QPoint pos = mapTo(m_scrollParent, e->pos());
            if (pos.y() < 0)
                m_autoScrollPixels = pos.y();
            else if (pos.y() > m_scrollParent->rect().height())
                m_autoScrollPixels = pos.y() - m_scrollParent->rect().height();
            autoScroll();
            m_autoScrollTimer->start();
        }
    } else {
        updateHover(e->pos());
    }
    e->accept();
}

void EmbeddedWebView::mouseReleaseEvent(QMouseEvent *e)
{
    if (!(e->buttons() & Qt::LeftButton)) {
        m_autoScrollPixels = 0;
        m_autoScrollTimer->stop();
    }
    if (e->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(e);
        return;
    }
    e->accept();
    if (m_isSelecting) {
        m_isSelecting = false;
        auto clipboard = QApplication::clipboard();
        if (clipboard->supportsSelection() && !selectedText().isEmpty())
            clipboard->setText(selectedText(), QClipboard::Selection);
        return;
    }
    const QUrl link = linkAt(e->pos());
    if (!link.isEmpty()) {
        if (link == linkAt(m_pressPosition))
            slotLinkClicked(link);
    } else if (m_document->toggleAnimationAt(toDocument(e->pos()))) {
        update();
    }
}

void EmbeddedWebView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) {
        QWidget::mouseDoubleClickEvent(e);
        return;
    }
    m_document->selectWordAt(toDocument(e->pos()));
    // the upcoming release event shall not be treated as a click
    m_isSelecting = true;
    m_selectionAnchor = -1;
    update();
    e->accept();
}

void EmbeddedWebView::leaveEvent(QEvent *e)
{
    if (!m_hoveredLink.isEmpty()) {
        m_hoveredLink.clear();
        emit linkHovered(QString());
    }
    QWidget::leaveEvent(e);
}

void EmbeddedWebView::updateHover(const QPoint &pos)
{
    const QUrl link = linkAt(pos);
    if (!link.isEmpty())
        setCursor(Qt::PointingHandCursor);
    else if (m_document->isTextAt(toDocument(pos)))
        setCursor(Qt::IBeamCursor);
    else
        unsetCursor();
    if (link != m_hoveredLink) {
        m_hoveredLink = link;
        const QString scheme = link.scheme().toLower();
        const bool external = scheme == QLatin1String("http") || scheme == QLatin1String("https") || scheme == QLatin1String("mailto");
        emit linkHovered(external ? link.toString() : QString());
    }
}

/** @short Sum of the left and right margins around the widget, including these of all nested layouts, or -1 if it is not there */
static int horizontalMargins(QLayout *layout, QWidget *widget)
{
    // QStackedLayout uses the whole area no matter what its margins say
    const QMargins margins = qobject_cast<QStackedLayout *>(layout) ? QMargins() : layout->contentsMargins();
    for (int i = 0; i < layout->count(); ++i) {
        QLayoutItem *item = layout->itemAt(i);
        if (item->widget() == widget)
            return margins.left() + margins.right();
        if (QLayout *nested = item->layout()) {
            const int inner = horizontalMargins(nested, widget);
            if (inner >= 0)
                return margins.left() + margins.right() + inner;
        }
    }
    return -1;
}

void EmbeddedWebView::findScrollParent()
{
    if (m_scrollParent)
        m_scrollParent->removeEventFilter(this);
    m_scrollParent = 0;
    const int frameWidth = 2*style()->pixelMetric(QStyle::PM_DefaultFrameWidth);
    m_scrollParentPadding = frameWidth;
    QWidget *runner = this;
    QWidget *child = nullptr;
    QMargins margins;
    while (runner) {
        runner->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        margins = runner->contentsMargins();
        m_scrollParentPadding += margins.left() + margins.right() + frameWidth;
        if (child && runner->layout())
            m_scrollParentPadding += qMax(0, horizontalMargins(runner->layout(), child));
        QWidget *p = runner->parentWidget();
        if (p && qobject_cast<MessageView*>(runner) && // is this a MessageView?
            p->objectName() == QLatin1String("qt_scrollarea_viewport") && // in a viewport?
            qobject_cast<QAbstractScrollArea*>(p->parentWidget())) { // that is used?
            margins = p->contentsMargins();
            m_scrollParentPadding += margins.left() + margins.right() + frameWidth;
            if (p->layout())
                m_scrollParentPadding += qMax(0, horizontalMargins(p->layout(), runner));
            m_scrollParent = p->parentWidget();
            break; // then we have our actual message view
        }
        child = runner;
        runner = p;
    }
    m_scrollParentPadding += style()->pixelMetric(QStyle::PM_ScrollBarExtent, 0, m_scrollParent)
            + qMax(0, style()->pixelMetric(QStyle::PM_ScrollView_ScrollBarSpacing, 0, m_scrollParent));
    if (m_scrollParent)
        m_scrollParent->installEventFilter(this);
}

void EmbeddedWebView::showEvent(QShowEvent *se)
{
    QWidget::showEvent(se);
    // It would be much easier if the parents were just passed with the constructor ;-)
    // When the parent has changed, we weren't a part of its layout yet, so the margins have to be checked again.
    findScrollParent();
    m_sizeContrainTimer->start();
}

QSize EmbeddedWebView::sizeHint() const
{
    return QSize(32,32);
}

QWidget *EmbeddedWebView::scrollParent() const
{
    return m_scrollParent;
}

void EmbeddedWebView::setStaticWidth(int staticWidth)
{
    m_staticWidth = staticWidth;
}

int EmbeddedWebView::staticWidth() const
{
    return m_staticWidth;
}

std::map<EmbeddedWebView::ColorScheme, QString> EmbeddedWebView::supportedColorSchemes()
{
    std::map<EmbeddedWebView::ColorScheme, QString> map;
    map[ColorScheme::Automatic] = tr("Automatic");
    map[ColorScheme::System] = tr("System colors");
    map[ColorScheme::AdjustedSystem] = tr("System theme adjusted for better contrast");
    map[ColorScheme::BlackOnWhite] = tr("Black on white, forced");
    return map;
}

void EmbeddedWebView::setColorScheme(const ColorScheme colorScheme)
{
    m_colorScheme = colorScheme;
    addCustomStylesheet(m_customCss);
}

/**
 * @brief EmbeddedWebView::loadtColorScheme loads and applies a color scheme setting from the profile config.
 */
void EmbeddedWebView::loadColorScheme()
{
    bool ok;
    const auto schemeId = static_cast<ColorScheme>(m_settings->value(Common::SettingsNames::msgViewColorScheme).toInt(&ok));
    setColorScheme(ok && supportedColorSchemes().count(schemeId) ? schemeId : ColorScheme::Automatic);
}

/**
 * @brief EmbeddedWebView::changeColorScheme saves and applies passed configuration of a color scheme setting.
 */
void EmbeddedWebView::changeColorScheme(const ColorScheme colorScheme)
{
    m_settings->setValue(Common::SettingsNames::msgViewColorScheme, QVariant::fromValue(colorScheme).toInt());
    setColorScheme(colorScheme);
}

void EmbeddedWebView::addCustomStylesheet(const QString &css)
{
    m_customCss = css;
    rebuildDocument();
}

/** @short Would the message be hard to read if it was put on top of a dark background?

HTML mails are usually designed for a white background, and many of them only specify the color of the text.
*/
bool EmbeddedWebView::needsBrightBackground() const
{
    return m_colorScheme == ColorScheme::Automatic && m_hasOwnColors && UiUtils::isDark(palette());
}

/** @short Produce a stylesheet which has a lower priority than what is specified by the message */
QString EmbeddedWebView::userStylesheet() const
{
    QString bgName, fgName;
    QColor bg = palette().color(QPalette::Active, QPalette::Base),
           fg = palette().color(QPalette::Active, QPalette::Text),
           link = palette().color(QPalette::Active, QPalette::Link);

    if (needsBrightBackground()) {
        bg = Qt::white;
        fg = Qt::black;
        link = Qt::blue;
    }

    switch (m_colorScheme) {
    case ColorScheme::BlackOnWhite:
        bgName = QStringLiteral("white !important");
        fgName = QStringLiteral("black !important");
        break;
    case ColorScheme::AdjustedSystem:
    {
        // This is HTML, and the authors of that markup are free to specify only the background colors, or only the foreground colors.
        // No matter what we pass from outside, there will always be some color which will result in unreadable text, and we can do
        // nothing except adding !important everywhere to fix this.
        // This code attempts to create a color which will try to produce exactly ugly results for both dark-on-bright and
        // bright-on-dark segments of text. However, it's pure alchemy and only a limited heuristics. If you do not like this, please
        // submit patches (or talk to the HTML producers, hehehe).
        const int v = bg.value();
        if (v < 96 && fg.value() > 128 + v/2) {
            int h,s,vv,a;
            fg.getHsv(&h, &s, &vv, &a) ;
            fg.setHsv(h, s, 128+v/2, a);
        }
        bgName = bg.name();
        fgName = fg.name();
        break;
    }
    case ColorScheme::System:
    case ColorScheme::Automatic:
        bgName = bg.name();
        fgName = fg.name();
        break;
    }
    return QStringLiteral("body { background-color: %1; color: %2; }\n"
                          "a:link { color: %3; }\n"
                          "pre, tt, code, kbd, samp { font-size: 13px; }\n"
                          "pre { white-space: pre-wrap; }\n").arg(
                bgName, fgName, link.name()) + m_customCss;
}

}
