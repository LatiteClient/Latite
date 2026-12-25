#include "pch.h"
#include "PingDisplay.h"
#include "mc/common/network/RemoteConnectorComposite.h"

PingDisplay::PingDisplay()
    : TextModule("PingDisplay", LocalizeString::get("client.textmodule.pingDisplay.name"),
                 LocalizeString::get("client.textmodule.pingDisplay.desc"), HUD) {
    this->suffix = TextValue(L" ms");
}

std::wstringstream PingDisplay::text(bool isDefault, bool inEditor) {
    std::wstringstream wss;
    int dPing = 0;

    auto* connectionInfo = SDK::RemoteConnectorComposite::getConnectionInfo();
    if (connectionInfo && !connectionInfo->hostIpAddress.empty()) {
        for (const auto& connection : SDK::ClientInstance::get()->packetSender->networkSystem->getConnections()) {
            if (connection == nullptr || connection->shouldSkip || connection->networkPeer == nullptr) continue;

            dPing = static_cast<int>(connection->networkPeer->getNetworkStatus().currentPing);
            break;
        }
    }

    wss << dPing;

    return wss;
}
