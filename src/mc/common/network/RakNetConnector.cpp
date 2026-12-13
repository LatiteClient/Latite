#include "RakNetConnector.h"
#include "RemoteConnectorComposite.h"

SDK::RakNetConnector* SDK::RakNetConnector::get() {
    // RakNet was removed in 1.26.70
    return nullptr;
}
