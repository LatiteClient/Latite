#pragma once
#include <string>
#include <string_view>
#include <variant>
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
        std::variant<std::string, std::string_view> string;

    private:
        HashedString* lastCompare;

    public:
        HashedString(int64_t hash, std::string text)
            : hash(hash)
            , string(text)
            , lastCompare(nullptr) {};

        std::string getString() const {
            return std::visit(
                [](auto const& text) {
                    return std::string(text);
                },
                string);
        }

        HashedString(std::string const& str)
            : string(str)
            , lastCompare(nullptr) {
            hash = util::fnv1a_64(str);
        }

        HashedString(HashedString const& that) {
            this->string = that.string;
            this->hash = that.hash;
            this->lastCompare = nullptr;
        }

        HashedString& operator=(HashedString const& right) {
            this->string = right.string;
            this->hash = right.hash;
            this->lastCompare = nullptr;
            return *this;
        }

        HashedString() = default;

        bool operator==(uint64_t right) { return right == hash; }

        bool operator==(std::string const& right) { return getString() == right; }

        bool operator!=(uint64_t right) { return !operator==(right); }

        bool operator!=(std::string const& right) { return !operator==(right); }
    };

    static_assert(sizeof(HashedString) == 0x38);
}
