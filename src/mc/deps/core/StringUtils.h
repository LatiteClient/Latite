#pragma once
#include <string>
#include <cstdint>
#include "util/Crypto.h"

namespace SDK {
    class StringHash {
    public:
        std::string string;
        int64_t hash;

    private:
    public:
        StringHash(int64_t hash, std::string text)
            : hash(hash)
            , string(text.c_str()) {};

        bool operator==(int64_t right) { return right == hash; }

        bool operator==(std::string const& right) { return string == right; }

        bool operator!=(int64_t right) { return !operator==(right); }

        bool operator!=(std::string const& right) { return !operator==(right); }

        std::string getString() { return string; }
    };

    class HashedString {
    public:
        int64_t hash;

    private:
        // Since 1.26.70 this can also hold a non-owning view ({ const char*, size_t }), see isView
        std::string string;
        bool isView = false;
        HashedString* lastCompare;

        std::string_view view() const {
            if (isView) {
                auto* raw = reinterpret_cast<const char* const*>(&string);
                return { raw[0], reinterpret_cast<const size_t*>(raw)[1] };
            }
            return string;
        }

    public:
        HashedString(int64_t hash, std::string text)
            : hash(hash)
            , string(text.c_str())
            , lastCompare(nullptr) {};

        std::string getString() const { return std::string(view()); }

        HashedString(std::string const& str)
            : string(str.c_str())
            , lastCompare(nullptr) {
            hash = util::fnv1a_64(str);
            string = str;
        }

        HashedString(HashedString const& that) {
            this->string = that.getString();
            this->hash = that.hash;
            this->lastCompare = nullptr;
        }

        HashedString& operator=(HashedString const& right) {
            this->string = right.getString();
            this->hash = right.hash;
            this->lastCompare = nullptr;
            return *this;
        }

        HashedString() = default;

        bool operator==(uint64_t right) { return right == hash; }

        bool operator==(std::string const& right) { return view() == right; }

        bool operator!=(uint64_t right) { return !operator==(right); }

        bool operator!=(std::string const& right) { return !operator==(right); }
    };

    static_assert(sizeof(HashedString) == 0x38);
}
