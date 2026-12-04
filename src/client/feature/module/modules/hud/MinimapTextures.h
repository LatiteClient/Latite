#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

class MinimapTextures {
public:
    static constexpr int tileSize = 8;
    using Tile = std::array<uint32_t, tileSize * tileSize>;
    static constexpr int arrowSize = 16;
    static constexpr int arrowSheetWidth = 2 * arrowSize;
    using PlayerArrows = std::array<uint32_t, arrowSheetWidth * arrowSize>;

    std::optional<Tile> load(std::string const& blockId);
    std::optional<PlayerArrows> loadPlayerArrows();

private:
    void loadCatalog();
    void mergeCatalog(std::filesystem::path const& pack);
    std::span<uint8_t const> readPacked(std::filesystem::path const& pack, std::filesystem::path const& asset);
    struct Archive {
        std::vector<uint8_t> bytes;
        std::unordered_map<std::string, std::pair<size_t, size_t>> entries;
    };

    std::vector<std::filesystem::path> packs;
    std::map<std::filesystem::path, Archive> archives;
    std::unordered_map<std::string, std::string> blockTextures;
    std::unordered_map<std::string, std::string> texturePaths;
    bool catalogLoaded = false;
};
