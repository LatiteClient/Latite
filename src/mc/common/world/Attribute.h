#pragma once
#include "mc/Util.h"
#include "mc/deps/core/StringUtils.h"
#include "util/Crypto.h"

namespace SDK {
    class AttributeInstance {
        char pad[0x88];

    public:
        // AttributeInstance::getCurrentValue
        CLASS_FIELD(float, maxValue, 0x78);
        CLASS_FIELD(float, value, 0x7C);
    };

    class Attribute {
    public:
        int8_t mRedefinitionNode = 0;
        bool mSyncable = true;
        short unk = 0;
        int mIDValue;
        HashedString mName;

        Attribute(int id, std::string const& name)
            : mIDValue(id)
            , mName(name) {}
    };

    class Attributes {
    public:
        // the game numbers these in static init order, so they can shift between versions
        inline static Attribute Hunger = Attribute(2, "minecraft:player.hunger");
        inline static Attribute Saturation = Attribute(3, "minecraft:player.saturation");
        inline static Attribute Health = Attribute(7, "minecraft:health");
    };
}
