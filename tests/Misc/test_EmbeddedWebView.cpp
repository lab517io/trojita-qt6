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

#include <QElapsedTimer>
#include <QBuffer>
#include <QImage>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include "test_EmbeddedWebView.h"
#include "Gui/EmbeddedWebView.h"

namespace
{

struct Resource {
    QByteArray data;
    QByteArray contentType;
};

class CannedReply : public QNetworkReply
{
    Q_OBJECT
public:
    CannedReply(QObject *parent, const QNetworkRequest &request, const Resource &resource)
        : QNetworkReply(parent)
    {
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly | QIODevice::Unbuffered);
        if (resource.contentType.isEmpty()) {
            setError(QNetworkReply::ContentAccessDenied, QStringLiteral("Forbidden"));
        } else {
            setHeader(QNetworkRequest::ContentTypeHeader, QString::fromUtf8(resource.contentType));
            m_data = resource.data;
        }
    }
    void finish()
    {
        setFinished(true);
        emit finished();
    }
    void abort() override {}
    qint64 bytesAvailable() const override { return m_data.size() + QNetworkReply::bytesAvailable(); }
protected:
    qint64 readData(char *data, qint64 maxSize) override
    {
        const qint64 len = qMin<qint64>(maxSize, m_data.size());
        memcpy(data, m_data.constData(), len);
        m_data.remove(0, len);
        return len;
    }
private:
    QByteArray m_data;
};

/** @short Pretend to be a network; replies are delivered upon request only */
class FakeQnam : public QNetworkAccessManager
{
    Q_OBJECT
public:
    QMap<QUrl, Resource> resources;
    QList<QUrl> requested;
    QList<QPointer<CannedReply>> pending;

    void deliver()
    {
        const auto replies = pending;
        pending.clear();
        for (const auto &reply : replies) {
            if (reply)
                reply->finish();
        }
    }
    void deliverEverything()
    {
        while (!pending.isEmpty()) {
            deliver();
            QCoreApplication::processEvents();
        }
    }
protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override
    {
        requested << request.url();
        auto reply = new CannedReply(this, request, resources.value(request.url()));
        pending << reply;
        return reply;
    }
};

QByteArray png(const int width, const int height, const QColor &color)
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(color);
    QByteArray res;
    QBuffer buffer(&res);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return res;
}

const QUrl mainUrl(QStringLiteral("trojita-imap://msg/0"));

/** @short A view with a fixed width of 400 px and its fake network */
struct Fixture {
    FakeQnam qnam;
    QSettings settings;
    Gui::EmbeddedWebView view;
    Fixture()
        : settings(QStringLiteral("/dev/null"), QSettings::IniFormat)
        , view(nullptr, &qnam, &settings)
    {
        view.setStaticWidth(400);
    }
    void load(const QByteArray &data, const QByteArray &contentType = "text/html; charset=utf-8")
    {
        qnam.resources[mainUrl] = {data, contentType};
        view.load(mainUrl);
        qnam.deliver();
        QCoreApplication::processEvents();
    }
    QImage render()
    {
        QImage image(view.size().boundedTo(QSize(2000, 2000)), QImage::Format_RGB32);
        view.render(&image);
        return image;
    }
};

}

/** @short Nothing but the provided QNAM shall be used, and requests are sent just once */
void EmbeddedWebViewTest::testResourcesGoThroughQnam()
{
    Fixture f;
    f.load("<link rel=stylesheet href='http://example.com/a.css'><style>@import url(http://example.com/b.css); "
           "p{background:url(http://example.com/bg.png)}</style>"
           "<p>x</p><img src='http://example.com/1.png'><img src='http://example.com/1.png'><img src='cid:foo'>"
           "<img src='file:///etc/passwd'><img src='relative.png'><img src='//example.org/2.png'><img src='data:image/png;base64,AAAA'>"
           "<table><tr><td background='http://example.com/td.png'>x</table>");
    f.render();
    f.qnam.deliverEverything();
    f.view.changeColorScheme(Gui::EmbeddedWebView::ColorScheme::BlackOnWhite);
    f.view.changeColorScheme(Gui::EmbeddedWebView::ColorScheme::System);
    f.render();
    QCoreApplication::processEvents();

    QStringList requested;
    for (const auto &url : f.qnam.requested)
        requested << url.toString();
    requested.sort();
    // file: is refused by the MsgPartNetAccessManager
    QCOMPARE(requested, (QStringList{
                             QStringLiteral("cid:foo"),
                             QStringLiteral("file:///etc/passwd"),
                             QStringLiteral("http://example.com/1.png"),
                             QStringLiteral("http://example.com/a.css"),
                             QStringLiteral("http://example.com/b.css"),
                             QStringLiteral("http://example.com/bg.png"),
                             QStringLiteral("http://example.com/td.png"),
                             QStringLiteral("trojita-imap://msg/0"),
                         }));
}

void EmbeddedWebViewTest::testNoRequestsForUnsupportedElements()
{
    Fixture f;
    f.load("<script src='http://e.com/1'></script><iframe src='http://e.com/2'></iframe><object data='http://e.com/3'></object>"
           "<embed src='http://e.com/4'><video src='http://e.com/5' poster='http://e.com/6'></video><audio src='http://e.com/7' autoplay></audio>"
           "<link rel=prefetch href='http://e.com/8'><link rel=icon href='http://e.com/9'><link rel=dns-prefetch href='//e.com'>"
           "<meta http-equiv=refresh content='0; url=http://e.com/10'><form action='http://e.com/11'><input type=image src='http://e.com/12'></form>"
           "<style>@font-face{font-family:x;src:url(http://e.com/13)} p{font-family:x}</style><p>x</p><script>document.write('evil')</script>"
           "<body onload='alert(1)'>");
    f.render();
    f.qnam.deliverEverything();
    QCOMPARE(f.qnam.requested, QList<QUrl>{mainUrl});
    QCOMPARE(f.view.plainText().trimmed(), QStringLiteral("x"));
}

void EmbeddedWebViewTest::testLateImage()
{
    Fixture f;
    const QUrl url(QStringLiteral("http://example.com/x.png"));
    f.qnam.resources[url] = {png(50, 300, Qt::red), "image/png"};
    f.load("<body style='margin:0'><img src='http://example.com/x.png'><p>some text</p>");
    f.view.selectAll();
    const int originalHeight = f.view.height();
    f.qnam.deliverEverything();
    QVERIFY(f.view.height() >= originalHeight + 250);
    QCOMPARE(f.view.selectedText(), QStringLiteral("some text"));
    f.view.findText(QString(), {});
    QCOMPARE(QColor(f.render().pixel(25, 150)), QColor(Qt::red));
    QCOMPARE(f.view.imageAt(QPoint(25, 150)), url);
    QCOMPARE(f.view.imageAt(QPoint(200, 150)), QUrl());
}

void EmbeddedWebViewTest::testLateStylesheet()
{
    Fixture f;
    f.qnam.resources[QUrl(QStringLiteral("cid:css"))] = {"body { background: #00ff00 }", "text/css"};
    f.load("<html><head><link rel=stylesheet href='cid:css'></head><body><p>text</p></body></html>");
    QVERIFY(QColor(f.render().pixel(2, 2)) != QColor(0, 255, 0));
    f.qnam.deliverEverything();
    QCOMPARE(QColor(f.render().pixel(2, 2)), QColor(0, 255, 0));
}

void EmbeddedWebViewTest::testFailedRequests()
{
    Fixture f;
    QSignalSpy finished(&f.view, &Gui::EmbeddedWebView::loadFinished);
    f.view.load(QUrl(QStringLiteral("trojita-imap://msg/nope")));
    f.qnam.deliver();
    QCOMPARE(finished.size(), 1);
    QCOMPARE(finished[0][0].toBool(), false);
    QCOMPARE(f.view.plainText(), QStringLiteral("Forbidden"));

    // broken images
    f.qnam.resources[QUrl(QStringLiteral("http://e.com/1"))] = {"this is not an image", "image/png"};
    f.load("<img src='http://e.com/1' width=50 height=50 alt='foo'><img src='http://e.com/2'>x");
    f.qnam.deliverEverything();
    f.render();
    QCOMPARE(f.view.plainText(), QStringLiteral("x"));
}

void EmbeddedWebViewTest::testDeletionWhileLoading()
{
    // both orders of destruction
    {
        FakeQnam qnam;
        qnam.resources[mainUrl] = {"<img src='http://e.com/1'>", "text/html"};
        QSettings settings(QStringLiteral("/dev/null"), QSettings::IniFormat);
        Gui::EmbeddedWebView view(nullptr, &qnam, &settings);
        view.setStaticWidth(400);
        view.load(mainUrl);
        qnam.deliver();
        QCOMPARE(qnam.pending.size(), 1);
    }
    {
        auto qnam = new FakeQnam();
        qnam->resources[mainUrl] = {"<img src='http://e.com/1'>", "text/html"};
        QSettings settings(QStringLiteral("/dev/null"), QSettings::IniFormat);
        Gui::EmbeddedWebView view(nullptr, qnam, &settings);
        view.setStaticWidth(400);
        view.load(mainUrl);
        qnam->deliver();
        QCOMPARE(qnam->pending.size(), 1);
        delete qnam;
    }
    // loading something else
    Fixture f;
    f.view.load(mainUrl);
    f.load("<img src='http://e.com/1'>first");
    f.load("second");
    f.qnam.deliverEverything();
    QCOMPARE(f.view.plainText(), QStringLiteral("second"));
}

void EmbeddedWebViewTest::testCharsets()
{
    QFETCH(QByteArray, contentType);
    QFETCH(QByteArray, data);
    QFETCH(QString, text);
    Fixture f;
    f.load(data, contentType);
    QCOMPARE(f.view.plainText(), text);
}

void EmbeddedWebViewTest::testCharsets_data()
{
    QTest::addColumn<QByteArray>("contentType");
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<QString>("text");
    const QString text = QStringLiteral("\u017elu\u0165");
    QTest::newRow("header") << QByteArray("text/html; charset=iso-8859-2") << QByteArray("<p>\xbelu\xbb</p>") << text;
    QTest::newRow("header-quoted") << QByteArray("text/html; charset=\"iso-8859-2\"") << QByteArray("<p>\xbelu\xbb</p>") << text;
    // The MIME header is more important than what is in the document
    QTest::newRow("header-over-meta") << QByteArray("text/html; charset=utf-8")
                                      << QByteArray("<meta charset='iso-8859-2'><p>\xc5\xbelu\xc5\xa5</p>") << text;
    QTest::newRow("meta") << QByteArray("text/html") << QByteArray("<meta charset='iso-8859-2'><p>\xbelu\xbb</p>") << text;
    QTest::newRow("meta-http-equiv") << QByteArray("text/html")
                                     << QByteArray("<meta http-equiv=Content-Type content='text/html; charset=iso-8859-2'>\xbelu\xbb") << text;
    QTest::newRow("bom") << QByteArray("text/html") << QByteArray("\xef\xbb\xbf<p>\xc5\xbelu\xc5\xa5</p>") << text;
    QTest::newRow("nothing-utf8") << QByteArray("text/html") << QByteArray("<p>\xc5\xbelu\xc5\xa5</p>") << text;
    QTest::newRow("nothing-latin") << QByteArray("text/html") << QByteArray("<p>caf\xe9</p>") << QStringLiteral("caf\u00e9");
    QTest::newRow("plaintext") << QByteArray("text/plain; charset=utf-8") << QByteArray("a <b> &amp;\r\n  c") << QStringLiteral("a <b> &amp;\n  c");
    QTest::newRow("null-bytes") << QByteArray("text/html; charset=utf-8") << QByteArray("a\0b", 3) << QStringLiteral("ab");
}

void EmbeddedWebViewTest::testTextExtraction()
{
    QFETCH(QString, html);
    QFETCH(QString, text);
    Fixture f;
    f.view.setHtml(html);
    QCOMPARE(f.view.plainText(), text);
    f.view.selectAll();
    QCOMPARE(f.view.selectedText(), text);
}

void EmbeddedWebViewTest::testTextExtraction_data()
{
    QTest::addColumn<QString>("html");
    QTest::addColumn<QString>("text");
    QTest::newRow("blocks") << "<div>one</div><div>two  \n three</div>" << "one\ntwo three";
    QTest::newRow("paragraphs") << "<p>one <b>bold</b></p>\n <p>two</p>" << "one bold\n\ntwo";
    QTest::newRow("gmail") << "<div dir=ltr>one<div><br></div><div>two</div></div>" << "one\n\ntwo";
    QTest::newRow("br") << "one <br>two<br/><br/>three" << "one\ntwo\n\nthree";
    QTest::newRow("table") << "<table><tr><td>a</td><td>b</td></tr><tr><td>c</td><td>d</td></tr></table>" << "a b\nc d";
    QTest::newRow("invisible") << "<title>t</title><style>x{}</style>a<span style='display:none'>secret</span>b<!-- c -->" << "ab";
    QTest::newRow("pre") << "<pre>int x;\n    y();</pre>after" << "int x;\n    y();\nafter";
    QTest::newRow("list") << "<ul><li>a<li>b</ul>" << "a\nb";
    const QString longWord(500, QLatin1Char('x'));
    QTest::newRow("long-word") << longWord << longWord;
}

void EmbeddedWebViewTest::testSearching()
{
    Fixture f;
    f.view.setHtml(QStringLiteral("<p>Foo bar</p><p>some f<b>o</b>o there</p><p>two\nwords</p>"));
    QVERIFY(f.view.findText(QStringLiteral("foo"), {}));
    QCOMPARE(f.view.selectedText(), QStringLiteral("Foo"));
    QVERIFY(f.view.findText(QStringLiteral("foo"), {}));
    QCOMPARE(f.view.selectedText(), QStringLiteral("foo"));
    // wraps around
    QVERIFY(f.view.findText(QStringLiteral("foo"), {}));
    QCOMPARE(f.view.selectedText(), QStringLiteral("Foo"));
    QVERIFY(f.view.findText(QStringLiteral("foo"), QTextDocument::FindBackward));
    QCOMPARE(f.view.selectedText(), QStringLiteral("foo"));
    QVERIFY(f.view.findText(QStringLiteral("foo"), QTextDocument::FindBackward));
    QCOMPARE(f.view.selectedText(), QStringLiteral("Foo"));
    QVERIFY(f.view.findText(QStringLiteral("Foo"), QTextDocument::FindCaseSensitively));
    QCOMPARE(f.view.selectedText(), QStringLiteral("Foo"));
    QVERIFY(f.view.findText(QStringLiteral("two words"), {}));
    QVERIFY(!f.view.findText(QStringLiteral("nope"), {}));
    QCOMPARE(f.view.selectedText(), QString());
    // this is not a regular expression
    QVERIFY(!f.view.findText(QStringLiteral("f.o"), {}));

    const QImage before = f.render();
    f.view.highlightText(QStringLiteral("foo"), {});
    QVERIFY(f.render() != before);
    f.view.highlightText(QString(), {});
    QCOMPARE(f.render(), before);
}

void EmbeddedWebViewTest::testSelectionByMouse()
{
    Fixture f;
    f.view.setHtml(QStringLiteral("<body style='margin:0'><p style='margin:0'>first line</p><p style='margin:0'>second line</p></body>"));
    f.view.show();
    const int bottom = f.view.height() - 3;
    QTest::mousePress(&f.view, Qt::LeftButton, Qt::NoModifier, QPoint(0, 3));
    // QTest::mouseMove doesn't set the buttons
    QMouseEvent move(QEvent::MouseMove, QPointF(399, bottom), f.view.mapToGlobal(QPoint(399, bottom)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&f.view, &move);
    QTest::mouseRelease(&f.view, Qt::LeftButton, Qt::NoModifier, QPoint(399, bottom));
    QCOMPARE(f.view.selectedText(), QStringLiteral("first line\n\nsecond line"));

    QTest::mouseClick(&f.view, Qt::LeftButton, Qt::NoModifier, QPoint(3, 3));
    QCOMPARE(f.view.selectedText(), QString());

    QTest::mouseDClick(&f.view, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
    QCOMPARE(f.view.selectedText(), QStringLiteral("first"));
}

void EmbeddedWebViewTest::testLinks()
{
    QFETCH(QString, href);
    QFETCH(QString, hovered);
    QFETCH(bool, isInternal);
    Fixture f;
    f.view.setHtml(QStringLiteral("<body style='margin:0'><a href='%1'>a link</a> foo</body>").arg(href));
    f.view.show();
    QSignalSpy hover(&f.view, &Gui::EmbeddedWebView::linkHovered);
    QSignalSpy clicked(&f.view, &Gui::EmbeddedWebView::internalLinkClicked);
    // QTest::mouseMove depends on the position of the real cursor
    QMouseEvent move(QEvent::MouseMove, QPointF(5, 5), f.view.mapToGlobal(QPoint(5, 5)), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&f.view, &move);
    QCOMPARE(hover.isEmpty() ? QString() : hover.last()[0].toString(), hovered);
    // clicking on external links would launch the browser
    if (isInternal) {
        QTest::mouseClick(&f.view, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
        QCOMPARE(clicked.size(), 1);
        QCOMPARE(clicked[0][0].toUrl(), QUrl(href));
    }
    QVERIFY(f.view.linkAt(QPoint(300, 5)).isEmpty());
}

void EmbeddedWebViewTest::testLinks_data()
{
    QTest::addColumn<QString>("href");
    QTest::addColumn<QString>("hovered");
    QTest::addColumn<bool>("isInternal");
    QTest::newRow("https") << "https://example.com/?a=b" << "https://example.com/?a=b" << false;
    QTest::newRow("mailto") << "mailto:foo@example.org" << "mailto:foo@example.org" << false;
    // These are never passed to the operating system
    QTest::newRow("quote") << "trojita-quote:3" << "" << true;
    QTest::newRow("file") << "file:///etc/passwd" << "" << true;
    QTest::newRow("javascript") << "javascript:alert(1)" << "" << true;
}

void EmbeddedWebViewTest::testHostileInput()
{
    QFETCH(QString, html);
    Fixture f;
    f.view.setHtml(html);
    f.view.resize(f.view.size().boundedTo(QSize(1000, 1000)));
    f.render();
    QVERIFY(f.view.plainText().contains(QStringLiteral("needle")));
}

void EmbeddedWebViewTest::testHostileInput_data()
{
    QTest::addColumn<QString>("html");
    QTest::newRow("deep-div") << QStringLiteral("<div>").repeated(100000) + QStringLiteral("needle");
    QTest::newRow("deep-table") << QStringLiteral("<table><tr><td>").repeated(5000) + QStringLiteral("needle");
    QTest::newRow("deep-formatting") << QStringLiteral("<b><i>").repeated(20000) + QStringLiteral("needle");
    QTest::newRow("deep-css") << QStringLiteral("<style>a%1</style>needle").arg(QStringLiteral("{").repeated(100000));
    QTest::newRow("deep-inline-css") << QStringLiteral("<p style='width:calc%1'>needle</p>").arg(QStringLiteral("(").repeated(100000));
    QTest::newRow("max-width") << QStringLiteral("<div style='max-width:9%'>").repeated(150) + QStringLiteral("needle");
    QTest::newRow("huge") << "<p style='width:1e30px;height:1e30px;font-size:1e9px'>needle</p><img src=x width=2147483647 height=2147483647>";
    QTest::newRow("colspan") << "<table><tr><td colspan=1000000000 rowspan=1000000000>needle</table>";
}

/** @short Rendering time used to be an exponential function of the nesting level */
void EmbeddedWebViewTest::testNestedTables()
{
    Fixture f;
    QElapsedTimer timer;
    timer.start();
    f.view.setHtml(QStringLiteral("<table width='100%'><tr><td align=center>").repeated(40) + QStringLiteral("needle"));
    f.view.setHtml(QStringLiteral("<div style='display:flex'><div>").repeated(40) + QStringLiteral("needle"));
    QVERIFY(timer.elapsed() < 5000);
    QCOMPARE(f.view.plainText(), QStringLiteral("needle"));
}

void EmbeddedWebViewTest::testMediaQueriesKeepAttributes()
{
    const QString html = QStringLiteral(
                "<!DOCTYPE html><style>@media (max-width: 480px) { p { color: red } } body { margin: 0 }</style>"
                "<table width=200 bgcolor='#0000ff' cellspacing=0 cellpadding=0><tr><td>x</td></tr></table>");
    Fixture f;
    f.view.setHtml(html);
    QCOMPARE(QColor(f.render().pixel(150, 5)), QColor(0, 0, 255));
    QVERIFY(QColor(f.render().pixel(250, 5)) != QColor(0, 0, 255));
    f.view.setStaticWidth(800);
    f.view.setZoomFactor(1);
    QCOMPARE(f.view.width(), 800);
    QCOMPARE(QColor(f.render().pixel(150, 5)), QColor(0, 0, 255));
    QVERIFY(QColor(f.render().pixel(250, 5)) != QColor(0, 0, 255));
}

/** @short Messages which only specify the color of their text must not end up on a dark background */
void EmbeddedWebViewTest::testDarkTheme()
{
    QFETCH(QByteArray, data);
    QFETCH(QByteArray, contentType);
    QFETCH(bool, darkBackground);

    Fixture f;
    QPalette palette(QColor(0x30, 0x30, 0x30));
    palette.setColor(QPalette::WindowText, Qt::white);
    palette.setColor(QPalette::Base, QColor(0x10, 0x10, 0x10));
    palette.setColor(QPalette::Text, Qt::white);
    f.load(data, contentType);
    QCOMPARE(QColor(f.render().pixel(2, 2)), f.view.palette().color(QPalette::Base));
    // it has to work for messages which are already open
    f.view.setPalette(palette);
    QCOMPARE(QColor(f.render().pixel(2, 2)), darkBackground ? QColor(0x10, 0x10, 0x10) : QColor(Qt::white));
    f.view.changeColorScheme(Gui::EmbeddedWebView::ColorScheme::System);
    QCOMPARE(QColor(f.render().pixel(2, 2)), QColor(0x10, 0x10, 0x10));
}

void EmbeddedWebViewTest::testDarkTheme_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<QByteArray>("contentType");
    QTest::addColumn<bool>("darkBackground");

    const QByteArray html("text/html; charset=utf-8");
    QTest::newRow("no-colors") << QByteArray("<p>text</p>") << html << true;
    QTest::newRow("css") << QByteArray("<p style='color: black'>text</p>") << html << false;
    QTest::newRow("css-later-property") << QByteArray("<p style='margin:0;COLOR:#000'>text</p>") << html << false;
    QTest::newRow("font") << QByteArray("<font color=black>text</font>") << html << false;
    QTest::newRow("bgcolor") << QByteArray("<br><table><tr><td bgcolor='#eeeeee'>text</table>") << html << false;
    QTest::newRow("border-only") << QByteArray("<p style='border-color: red'>text</p>") << html << true;
    QTest::newRow("plaintext") << QByteArray("color: black") << QByteArray("text/plain; charset=utf-8") << true;
}

/** @short INI files store everything as strings */
void EmbeddedWebViewTest::testColorSchemeIsRemembered()
{
    QTemporaryDir dir;
    const QString fileName = dir.filePath(QStringLiteral("test.ini"));
    FakeQnam qnam;
    {
        QSettings settings(fileName, QSettings::IniFormat);
        Gui::EmbeddedWebView view(nullptr, &qnam, &settings);
        view.changeColorScheme(Gui::EmbeddedWebView::ColorScheme::BlackOnWhite);
    }
    QSettings settings(fileName, QSettings::IniFormat);
    Gui::EmbeddedWebView view(nullptr, &qnam, &settings);
    QPalette palette(QColor(0x30, 0x30, 0x30));
    palette.setColor(QPalette::Base, QColor(0x10, 0x10, 0x10));
    view.setPalette(palette);
    view.setStaticWidth(400);
    qnam.resources[mainUrl] = {"<p>text</p>", "text/html"};
    view.load(mainUrl);
    qnam.deliver();
    QImage image(view.size(), QImage::Format_RGB32);
    view.render(&image);
    QCOMPARE(QColor(image.pixel(2, 2)), QColor(Qt::white));
}

QTEST_MAIN(EmbeddedWebViewTest)
#include "test_EmbeddedWebView.moc"
