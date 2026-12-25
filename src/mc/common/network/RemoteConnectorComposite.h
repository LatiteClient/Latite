#pragma once
#include "mc/Util.h"
#include "NetherNetConnector.h"

namespace SDK {
    class RemoteConnectorComposite {
    public:
        static RemoteConnectorComposite* get();
        static Social::GameConnectionInfo* getConnectionInfo();

        CLASS_FIELD(NetherNetConnector*, netherNetConnector, 0x90);
    };
}
