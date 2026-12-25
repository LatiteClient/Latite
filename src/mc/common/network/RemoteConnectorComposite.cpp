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

SDK::Social::GameConnectionInfo* SDK::RemoteConnectorComposite::getConnectionInfo() {
    auto* composite = get();
    if (!composite || !composite->netherNetConnector) return nullptr;

    return composite->netherNetConnector->getConnectedGameInfo();
}
