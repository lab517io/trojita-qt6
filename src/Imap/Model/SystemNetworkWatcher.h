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

#ifndef TROJITA_IMAP_SYSTEMNETWORKWATCHER_H
#define TROJITA_IMAP_SYSTEMNETWORKWATCHER_H

#include <QNetworkInformation>
#include "Imap/Model/NetworkWatcher.h"

namespace Imap {
namespace Mailbox {

/** @short Follow changes of the system's network connectivity

If Qt has no idea about the network (the required plugin is missing, or there is no NetworkManager, for example), the network is
considered to be always available.
*/
class SystemNetworkWatcher: public NetworkWatcher
{
    Q_OBJECT
public:
    SystemNetworkWatcher(ImapAccess *parent, Model *model);

public slots:
    void reconnectModelNetwork();
    void onReachabilityChanged();
    void onTransportMediumChanged(const QNetworkInformation::TransportMedium medium);

protected:
    void setDesiredNetworkPolicy(const NetworkPolicy policy) override;

private:
    QNetworkInformation::TransportMedium m_medium;

    bool isOnline() const;
};

}
}

#endif
