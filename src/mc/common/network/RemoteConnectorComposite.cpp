#include "RemoteConnectorComposite.h"
#include "PacketSender.h"
#include "mc/common/client/game/ClientInstance.h"

SDK::RemoteConnectorComposite* SDK::RemoteConnectorComposite::get() {
    auto* clientInstance = ClientInstance::get();
    if (!clientInstance || !clientInstance->packetSender || !clientInstance->packetSender->networkSystem) {
        return nullptr;
    }

    return clientInstance->packetSender->networkSystem->remoteConnector;
}

SDK::RemoteConnector* SDK::RemoteConnectorComposite::getActiveConnector() {
    // RakNet was removed in 1.26.70, NetherNet is the only remote connector
    return static_cast<RemoteConnector*>(netherNetConnector);
}

SDK::Social::GameConnectionInfo* SDK::RemoteConnectorComposite::getConnectionInfo() {
    auto* composite = get();
    if (!composite) return nullptr;

    auto* connector = composite->getActiveConnector();
    return connector ? connector->getConnectedGameInfo() : nullptr;
}
