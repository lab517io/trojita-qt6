/* Copyright (C) 2014 Stephan Platz <trojita@paalsteek.de>
   Copyright (C) 2014 Jan Kundrát <jkt@kde.org>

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

#include <QTest>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <memory>

#include "data.h"
#include "test_Imap_MsgPartNetAccessManager.h"
#include "Imap/Model/ItemRoles.h"
#include "Imap/Network/MsgPartNetAccessManager.h"
#include "Imap/Network/ForbiddenReply.h"
#include "Imap/Network/MsgPartNetworkReply.h"
#include "Streams/FakeSocket.h"

void ImapMsgPartNetAccessManagerTest::init()
{
    LibMailboxSync::init();

    // By default, there's a 50ms delay between the time we request a part download and the time it actually happens.
    // That's too long for a unit test.
    model->setProperty("trojita-imap-delayed-fetch-part", 0);

    networkPolicy = new Imap::Mailbox::DummyNetworkWatcher(0, model);
    netAccessManager = new Imap::Network::MsgPartNetAccessManager(0);

    initialMessages(2);
    QModelIndex m1 = msgListA.model()->index(0, 0, msgListA);
    QVERIFY(m1.isValid());
    QCOMPARE(model->rowCount(m1), 0);
    cClient(t.mk("UID FETCH 1:2 (" FETCH_METADATA_ITEMS ")\r\n"));
    //cServer()

    QCOMPARE(model->rowCount(msgListA), 2);
    msg1 = msgListA.model()->index(0, 0, msgListA);
    QVERIFY(msg1.isValid());
    msg2 = msgListA.model()->index(1, 0, msgListA);
    QVERIFY(msg2.isValid());

    cEmpty();
}

void ImapMsgPartNetAccessManagerTest::cleanup()
{
    delete netAccessManager;
    netAccessManager = 0;
    delete networkPolicy;
    networkPolicy = 0;
    LibMailboxSync::cleanup();
}

void ImapMsgPartNetAccessManagerTest::testMessageParts()
{
    QFETCH(QByteArray, bodystructure);
    QFETCH(QByteArray, partId);
    QFETCH(QString, url);
    QFETCH(bool, validity);
    QFETCH(QByteArray, text);

    cServer("* 1 FETCH (UID 1 BODYSTRUCTURE (" + bodystructure + "))\r\n" +
            "* 2 FETCH (UID 2 BODYSTRUCTURE (" + bodystructure + "))\r\n"
            + t.last("OK fetched\r\n"));
    QVERIFY(model->rowCount(msg1) > 0);

    netAccessManager->setModelMessage(msg1);
    QNetworkRequest req;
    req.setUrl(QUrl(url));
    QNetworkReply *res = netAccessManager->get(req);
    if (validity) {
        QVERIFY(qobject_cast<Imap::Network::MsgPartNetworkReply*>(res));
        cClient(t.mk("UID FETCH 1 (BODY.PEEK[") + partId + "])\r\n");
        cServer("* 1 FETCH (UID 1 BODY[" + partId + "] " + asLiteral(text) + ")\r\n" + t.last("OK fetched\r\n"));
        cEmpty();
        QCOMPARE(text, res->readAll());
    } else {
        QVERIFY(qobject_cast<Imap::Network::ForbiddenReply*>(res));
    }
    QCOMPARE(res->isFinished(), true);
    cEmpty();
    QVERIFY(errorSpy->isEmpty());
}

void ImapMsgPartNetAccessManagerTest::testMessageParts_data()
{
    QTest::addColumn<QByteArray>("bodystructure");
    QTest::addColumn<QByteArray>("partId");
    QTest::addColumn<QString>("url");
    QTest::addColumn<bool>("validity");
    QTest::addColumn<QByteArray>("text");

    QTest::newRow("plaintext/root")
            << bsPlaintext
            << QByteArray("1")
            << "trojita-imap://msg/0"
            << true
            << QByteArray("blesmrt");

    QTest::newRow("plaintext/invalid-index")
            << bsPlaintext
            << QByteArray()
            << "trojita-imap://msg/1"
            << false
            << QByteArray();

    QTest::newRow("plaintext/invalid-child")
            << bsPlaintext
            << QByteArray()
            << "trojita-imap://msg/0/0"
            << false
            << QByteArray();

    QTest::newRow("torture/message-mime")
            << bsTortureTest
            << QByteArray()
            << "trojita-imap://msg/MIME"
            << false
            << QByteArray();

    QTest::newRow("torture/message-text")
            << bsTortureTest
            << QByteArray("TEXT")
            << "trojita-imap://msg/TEXT"
            << true
            << QByteArray("meh");

    QTest::newRow("torture/message-header")
            << bsTortureTest
            << QByteArray("HEADER")
            << "trojita-imap://msg/HEADER"
            << true
            << QByteArray("meh");

    QTest::newRow("torture/plaintext")
            << bsTortureTest
            << QByteArray("1")
            << "trojita-imap://msg/0/0"
            << true
            << QByteArray("plaintext");

    QTest::newRow("torture/plaintext-mime")
            << bsTortureTest
            << QByteArray("1.MIME")
            << "trojita-imap://msg/0/0/MIME"
            << true
            << QByteArray("Content-Type: blabla");

    QTest::newRow("torture/plaintext-text")
            << bsTortureTest
            << QByteArray()
            << "trojita-imap://msg/0/0/TEXT"
            << false
            << QByteArray();

    QTest::newRow("torture/plaintext-header")
            << bsTortureTest
            << QByteArray()
            << "trojita-imap://msg/0/0/HEADER"
            << false
            << QByteArray();

    QTest::newRow("torture/richtext")
            << bsTortureTest
            << QByteArray("2.2.1")
            << "trojita-imap://msg/0/1/0/1/0"
            << true
            << QByteArray("text richtext");

    QTest::newRow("multipartRelated/cid")
            << bsMultipartRelated
            << QByteArray("3")
            << "cid:<image002.jpg@01CEFBE5.40406E50>"
            << true
            << QByteArray("image/jpeg");

    QTest::newRow("torture/trivial-out-of-bounds")
            << bsTortureTest
            << QByteArray()
            << "trojita-imap://msg/666/666"
            << false
            << QByteArray();
}

#define COMMON_METADATA_CHAT_PLAIN_AND_SIGNED \
    cServer("* 1 FETCH (UID 1 BODYSTRUCTURE (" + bsPlaintext + "))\r\n" + \
            "* 2 FETCH (UID 2 BODYSTRUCTURE (" + bsMultipartSignedTextPlain + "))\r\n" \
            + t.last("OK fetched\r\n")); \
    QCOMPARE(model->rowCount(msg1), 1); \
    QCOMPARE(model->rowCount(msg2), 1); \
QCOMPARE(model->rowCount(msg2.model()->index(0, 0, msg2)), 2); \

/** short A fetching operation gets interrupted by switching to the offline mode */
void ImapMsgPartNetAccessManagerTest::testFetchResultOfflineSingle()
{
    COMMON_METADATA_CHAT_PLAIN_AND_SIGNED

    netAccessManager->setModelMessage(msg1);
    QNetworkRequest req;
    req.setUrl(QUrl(QStringLiteral("trojita-imap://msg/0")));
    QNetworkReply *res = netAccessManager->get(req);
    QVERIFY(qobject_cast<Imap::Network::MsgPartNetworkReply*>(res));
    cClient(t.mk("UID FETCH 1 (BODY.PEEK[1])\r\n"));

    QModelIndex index = msgListA.model()->index(0, 0, msgListA);
    QPersistentModelIndex msg1p1 = index.model()->index(0, 0, index);
    QVERIFY(msg1p1.isValid());
    QCOMPARE(msg1p1.data(Imap::Mailbox::RoleMessageUid), QVariant(1u));
    QCOMPARE(msg1p1.data(Imap::Mailbox::RoleIsFetched), QVariant(false));
    QCOMPARE(msg1p1.data(Imap::Mailbox::RoleIsUnavailable), QVariant(false));

    networkPolicy->setNetworkOffline();
    cClient(t.mk("LOGOUT\r\n"));
    cServer(t.last("OK logged out\r\n") + "* BYE eh\r\n");
    QCOMPARE(msg1p1.data(Imap::Mailbox::RoleIsFetched), QVariant(false));
    QCOMPARE(msg1p1.data(Imap::Mailbox::RoleIsUnavailable), QVariant(true));

    QCOMPARE(res->isFinished(), true);
    QCOMPARE(res->error(), QNetworkReply::ContentNotFoundError);
}


/** @short Without an explicit consent, nothing but the current message can be accessed */
void ImapMsgPartNetAccessManagerTest::testExternalPolicy()
{
    QFETCH(QString, url);
    QFETCH(bool, isExternal);
    QFETCH(bool, isAllowedWithExternals);

    const QByteArray bodystructure = "\"text\" \"html\" () \"%1\" NIL NIL 5 1 NIL NIL NIL NIL";
    cServer("* 1 FETCH (UID 1 BODYSTRUCTURE (" + QByteArray(bodystructure).replace("%1", "<first@example.org>") + "))\r\n"
            "* 2 FETCH (UID 2 BODYSTRUCTURE (" + QByteArray(bodystructure).replace("%1", "<second@example.org>") + "))\r\n"
            + t.last("OK fetched\r\n"));
    netAccessManager->setModelMessage(msg1);

    QSignalSpy externalSpy(netAccessManager, &Imap::Network::MsgPartNetAccessManager::requestingExternal);
    std::unique_ptr<QNetworkReply> reply(netAccessManager->get(QNetworkRequest(QUrl(url))));
    QVERIFY(qobject_cast<Imap::Network::ForbiddenReply *>(reply.get()));
    QCOMPARE(externalSpy.size(), isExternal ? 1 : 0);

    if (!isAllowedWithExternals) {
        netAccessManager->setExternalsEnabled(true);
        reply.reset(netAccessManager->get(QNetworkRequest(QUrl(url))));
        QVERIFY(qobject_cast<Imap::Network::ForbiddenReply *>(reply.get()));
    }
    cEmpty();
    QVERIFY(errorSpy->isEmpty());
}

void ImapMsgPartNetAccessManagerTest::testExternalPolicy_data()
{
    QTest::addColumn<QString>("url");
    QTest::addColumn<bool>("isExternal");
    QTest::addColumn<bool>("isAllowedWithExternals");
    QTest::newRow("http") << "http://example.org/x.png" << true << true;
    QTest::newRow("https") << "https://example.org/x.png" << true << true;
    QTest::newRow("ftp") << "ftp://example.org/x.png" << false << false;
    QTest::newRow("file") << "file:///etc/passwd" << false << false;
    QTest::newRow("qrc") << "qrc:///icons/trojita.png" << false << false;
    QTest::newRow("unknown") << "foo://bar" << false << false;
    QTest::newRow("no-scheme") << "bar.png" << false << false;
    QTest::newRow("imap-another-host") << "trojita-imap://example/0" << false << false;
    QTest::newRow("imap-another-message") << "trojita-imap://msg/../1/0" << false << false;
    QTest::newRow("cid-another-message") << "cid:second@example.org" << false << false;
}

QTEST_GUILESS_MAIN( ImapMsgPartNetAccessManagerTest )
