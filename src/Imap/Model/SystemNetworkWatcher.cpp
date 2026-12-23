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

#include "SystemNetworkWatcher.h"
#include "Model.h"

namespace Imap {
namespace Mailbox {

QString policyToString(const NetworkPolicy policy)
{
    switch (policy) {
    case NETWORK_OFFLINE:
        return QStringLiteral("NETWORK_OFFLINE");
    case NETWORK_EXPENSIVE:
        return QStringLiteral("NETWORK_EXPENSIVE");
    case NETWORK_ONLINE:
        return QStringLiteral("NETWORK_ONLINE");
    }
    Q_ASSERT(false);
    return QString();
}

SystemNetworkWatcher::SystemNetworkWatcher(ImapAccess *parent, Model *model):
    NetworkWatcher(parent, model), m_medium(QNetworkInformation::TransportMedium::Unknown)
{
    // This one is owned by Qt and shared by the whole application
    if (QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Reachability)) {
        auto info = QNetworkInformation::instance();
        m_medium = info->transportMedium();
        m_model->logTrace(0, Common::LOG_OTHER, QStringLiteral("Network Session"),
                          QStringLiteral("Watching the network via %1").arg(info->backendName()));
        connect(info, &QNetworkInformation::reachabilityChanged, this, &SystemNetworkWatcher::onReachabilityChanged);
        connect(info, &QNetworkInformation::transportMediumChanged, this, &SystemNetworkWatcher::onTransportMediumChanged);
    } else {
        m_model->logTrace(0, Common::LOG_OTHER, QStringLiteral("Network Session"),
                          // Yes, this is quite deliberate call to tr(). We absolutely want users to be able to read this
                          // (but no so much as to bother them with a popup for now, I guess -- or not?)
                          tr("Qt cannot watch the state of the network. Assuming that it is always available."));
    }
}

void SystemNetworkWatcher::onReachabilityChanged()
{
    if (isOnline()) {
        m_model->logTrace(0, Common::LOG_OTHER, QStringLiteral("Network Session"), QStringLiteral("System is back online"));
        setDesiredNetworkPolicy(m_desiredPolicy);
    } else {
        // The m_desiredPolicy is still there, so we will reconnect after the connectivity is restored
        m_model->logTrace(0, Common::LOG_OTHER, QStringLiteral("Network Session"), QStringLiteral("System is offline"));
        m_model->setNetworkPolicy(NETWORK_OFFLINE);
    }
}

/** @short The system has switched to another kind of a network, e.g. from a cable to a WiFi

Existing connections are most likely dead by now, but it could take ages before anyone finds out.
*/
void SystemNetworkWatcher::onTransportMediumChanged(const QNetworkInformation::TransportMedium medium)
{
    if (medium == QNetworkInformation::TransportMedium::Unknown || medium == m_medium)
        return;

    const bool isFirstOne = m_medium == QNetworkInformation::TransportMedium::Unknown;
    m_medium = medium;
    if (isFirstOne || m_model->networkPolicy() == NETWORK_OFFLINE)
        return;

    m_model->logTrace(0, Common::LOG_OTHER, QStringLiteral("Network Session"), QStringLiteral("Switched to another network, reconnecting"));
    m_model->setNetworkPolicy(NETWORK_OFFLINE);
    reconnectModelNetwork();
}

void SystemNetworkWatcher::setDesiredNetworkPolicy(const NetworkPolicy policy)
{
    if (policy != m_desiredPolicy) {
        m_model->logTrace(0, Common::LOG_OTHER, QStringLiteral("Network Session"),
                          QStringLiteral("User's preference changed: %1").arg(policyToString(policy)));
        m_desiredPolicy = policy;
    }
    // When we aren't online yet, the onReachabilityChanged() takes care of connecting later
    reconnectModelNetwork();
}

void SystemNetworkWatcher::reconnectModelNetwork()
{
    m_model->setNetworkPolicy(isOnline() ? m_desiredPolicy : NETWORK_OFFLINE);
}

bool SystemNetworkWatcher::isOnline() const
{
    auto info = QNetworkInformation::instance();
    // A limited connectivity ("site", "local", or an unknown state) might be still good enough for reaching the IMAP server.
    // It's better to try that and to fail than to refuse to connect.
    return !info || info->reachability() != QNetworkInformation::Reachability::Disconnected;
}

}
}
