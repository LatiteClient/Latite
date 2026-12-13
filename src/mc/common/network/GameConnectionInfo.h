#pragma once
#include "mc/Util.h"

#include <string>

namespace SDK::Social {
    class ThirdPartyInfo {
    public:
        CLASS_FIELD(std::string, creatorId, 0x40);
        CLASS_FIELD(std::string, creatorName, 0x60);
        CLASS_FIELD(std::string, storagePageId, 0x80);
        CLASS_FIELD(bool, requireXboxLive, 0xA0);
        CLASS_FIELD(std::string, experienceId, 0xA8);
    };

    class GameConnectionInfo {
    public:
        CLASS_FIELD(std::string, hostIpAddress, 0x20);
        CLASS_FIELD(std::string, unresolvedUrl, 0x40);
        CLASS_FIELD(std::string, serverRegion, 0x60);
        CLASS_FIELD(int, serviceQuality, 0xA0);
        CLASS_FIELD(int, port, 0xA4);
        CLASS_FIELD(ThirdPartyInfo, thirdPartyServerInfo, 0xE8);
    };
}
