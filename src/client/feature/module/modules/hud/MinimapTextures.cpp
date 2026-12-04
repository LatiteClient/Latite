#include "pch.h"
#include "MinimapTextures.h"

#include <cstdio>

namespace {
    std::string texturePath(json const& value) {
        if (value.is_string()) return value.get<std::string>();
        if (value.is_array() && !value.empty()) return texturePath(value.front());
        if (value.is_object() && value.contains("path")) return texturePath(value["path"]);
        return {};
    }

    json readJson(std::filesystem::path const& path) {
        std::ifstream file(path);
        return file ? json::parse(file, nullptr, false, true) : json {};
    }

    uint32_t readLittleEndian(uint8_t const* data, int bytes) {
        uint32_t result = 0;
        for (int i = 0; i < bytes; ++i)
            result |= static_cast<uint32_t>(data[i]) << (8 * i);
        return result;
    }

    std::optional<MinimapTextures::Tile> readTga(std::span<uint8_t const> data) {
        if (data.size() < 18 || data[1] != 0 || data[2] != 2 || (data[16] != 24 && data[16] != 32)) {
            return std::nullopt;
        }
        auto width = readLittleEndian(data.data() + 12, 2);
        auto height = readLittleEndian(data.data() + 14, 2);
        auto stride = data[16] / 8;
        size_t start = 18 + data[0];
        if (width == 0 || height == 0 || start + static_cast<uint64_t>(width) * height * stride > data.size()) {
            return std::nullopt;
        }
        MinimapTextures::Tile tile {};
        int edge = static_cast<int>(std::min(width, height));
        for (int y = 0; y < MinimapTextures::tileSize; ++y) {
            int sourceY = (2 * y + 1) * edge / (2 * MinimapTextures::tileSize);
            if ((data[17] & 0x20) == 0) sourceY = static_cast<int>(height) - 1 - sourceY;
            for (int x = 0; x < MinimapTextures::tileSize; ++x) {
                int sourceX = (2 * x + 1) * edge / (2 * MinimapTextures::tileSize);
                if (data[17] & 0x10) sourceX = static_cast<int>(width) - 1 - sourceX;
                auto source = data.data() + start + (sourceY * width + sourceX) * stride;
                uint32_t alpha = stride == 4 ? source[3] : 255;
                tile[y * MinimapTextures::tileSize + x] = (alpha << 24) | readLittleEndian(source, 3);
            }
        }
        return tile;
    }
}

void MinimapTextures::loadCatalog() {
    catalogLoaded = true;
    std::vector<wchar_t> executable(32768);
    auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length == executable.size()) return;

    auto root = std::filesystem::path(executable.data()).parent_path() / "data/resource_packs";
    std::vector<std::pair<std::array<int, 3>, std::filesystem::path>> versions;
    std::error_code error;
    for (auto it = std::filesystem::directory_iterator(root, error);
         !error && it != std::filesystem::directory_iterator(); it.increment(error)) {
        auto name = it->path().filename().string();
        std::array<int, 3> version {};
        if (name == "vanilla")
            versions.emplace_back(version, it->path());
        else if (sscanf_s(name.c_str(), "vanilla_%d.%d.%d", &version[0], &version[1], &version[2]) >= 2) {
            versions.emplace_back(version, it->path());
        }
    }
    std::sort(versions.begin(), versions.end());
    for (auto const& [version, pack] : versions) {
        packs.push_back(pack);
        mergeCatalog(pack);
    }
}

void MinimapTextures::mergeCatalog(std::filesystem::path const& pack) {
    auto atlas = readJson(pack / "textures/terrain_texture.json");
    if (atlas.is_object() && atlas.contains("texture_data") && atlas["texture_data"].is_object()) {
        for (auto const& [name, entry] : atlas["texture_data"].items()) {
            if (!entry.is_object() || !entry.contains("textures")) continue;
            auto path = texturePath(entry["textures"]);
            if (!path.empty()) texturePaths[name] = std::move(path);
        }
    }
    auto blocks = readJson(pack / "blocks.json");
    if (!blocks.is_object()) return;
    for (auto const& [name, entry] : blocks.items()) {
        if (!entry.is_object() || !entry.contains("textures")) continue;
        auto const& faces = entry["textures"];
        std::string face = texturePath(faces);
        if (faces.is_object()) {
            for (auto slot : { "up", "top", "all", "side" }) {
                if (faces.contains(slot)) face = texturePath(faces[slot]);
                if (!face.empty()) break;
            }
        }
        if (!face.empty()) {
            auto id = std::string_view(name);
            if (id.starts_with("minecraft:")) id.remove_prefix(10);
            blockTextures[std::string(id)] = std::move(face);
        }
    }
}

std::span<uint8_t const> MinimapTextures::readPacked(std::filesystem::path const& pack,
                                                     std::filesystem::path const& asset) {
    auto archivePath = pack / "__brarchive" / asset.parent_path();
    archivePath += ".brarchive";
    auto [entry, inserted] = archives.try_emplace(archivePath);
    auto& archive = entry->second;
    if (inserted) {
        std::ifstream file(archivePath, std::ios::binary | std::ios::ate);
        auto length = file ? file.tellg() : std::streampos(-1);
        if (length < 16 || length > 64 * 1024 * 1024) return {};
        archive.bytes.resize(static_cast<size_t>(length));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(archive.bytes.data()), static_cast<std::streamsize>(length))) return {};
        auto data = archive.bytes.data();
        if (readLittleEndian(data, 4) != 0xB125277D || readLittleEndian(data + 12, 4) != 1) return {};
        constexpr size_t headerSize = 16;
        constexpr size_t entrySize = 256;
        size_t count = readLittleEndian(data + 8, 4);
        if (count > (archive.bytes.size() - headerSize) / entrySize) return {};
        size_t payload = headerSize + count * entrySize;
        for (size_t i = 0; i < count; ++i) {
            auto record = data + headerSize + i * entrySize;
            if (record[0] == 0 || record[0] > 247) continue;
            size_t offset = readLittleEndian(record + 248, 4);
            size_t size = readLittleEndian(record + 252, 4);
            if (offset > archive.bytes.size() - payload || size > archive.bytes.size() - payload - offset) continue;
            archive.entries.try_emplace(std::string(reinterpret_cast<char const*>(record + 1), record[0]),
                                        payload + offset, size);
        }
    }
    auto file = archive.entries.find(asset.filename().string());
    if (file == archive.entries.end()) return {};
    return std::span(archive.bytes).subspan(file->second.first, file->second.second);
}

std::optional<MinimapTextures::PlayerArrows> MinimapTextures::loadPlayerArrows() {
    auto factory = Latite::getRenderer().getImagingFactory();
    if (!factory) return std::nullopt;
    if (!catalogLoaded) loadCatalog();

    std::filesystem::path asset = "textures/map/map_icons.png";
    for (auto pack = packs.rbegin(); pack != packs.rend(); ++pack) {
        ComPtr<IWICBitmapDecoder> decoder;
        auto file = *pack / asset;
        std::error_code error;
        if (!std::filesystem::is_regular_file(file, error) ||
            FAILED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad,
                                                      &decoder))) {
            auto bytes = readPacked(*pack, asset);
            ComPtr<IWICStream> stream;
            if (bytes.empty() || FAILED(factory->CreateStream(&stream)) ||
                FAILED(
                    stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size()))) ||
                FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)))
                continue;
        }
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT width = 0, height = 0;
        if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) || width != 4 * arrowSize ||
            height != 4 * arrowSize || FAILED(factory->CreateFormatConverter(&converter)) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr,
                                         0.0, WICBitmapPaletteTypeCustom)))
            continue;
        // The first two cells are the vanilla white and green player cursors.
        WICRect source { 0, 0, arrowSheetWidth, arrowSize };
        PlayerArrows pixels {};
        if (SUCCEEDED(converter->CopyPixels(&source, arrowSheetWidth * sizeof(uint32_t), sizeof(pixels),
                                            reinterpret_cast<BYTE*>(pixels.data()))))
            return pixels;
    }
    return std::nullopt;
}

std::optional<MinimapTextures::Tile> MinimapTextures::load(std::string const& blockId) {
    auto factory = Latite::getRenderer().getImagingFactory();
    if (!factory) return std::nullopt;
    if (!catalogLoaded) loadCatalog();

    std::string_view localName(blockId);
    bool vanilla = localName.starts_with("minecraft:");
    if (vanilla) localName.remove_prefix(10);
    if (localName.empty() || localName.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789:.") != localName.npos) {
        return std::nullopt;
    }
    std::string name(localName);
    std::string face = name;
    if (name == "grass_block")
        face = "grass_top";
    else if (name == "brick_block" || name == "bricks")
        face = "brick";
    else if (name == "water" || name == "flowing_water" || name == "bubble_column" || name == "kelp" ||
             name == "kelp_plant" || name == "seagrass")
        face = "still_water_grey";
    else if (auto entry = blockTextures.find(name); entry != blockTextures.end())
        face = entry->second;

    std::string relativePath;
    if (auto path = texturePaths.find(face); path != texturePaths.end())
        relativePath = path->second;
    else if (face.starts_with("textures/"))
        relativePath = face;
    else if (vanilla)
        relativePath = "textures/blocks/" + face;
    if (!relativePath.starts_with("textures/") || relativePath.find("..") != std::string::npos ||
        relativePath.find_first_of("\\:") != std::string::npos)
        return std::nullopt;

    ComPtr<IWICBitmapDecoder> decoder;
    auto decodePng = [&](std::span<uint8_t const> encoded) {
        if (encoded.empty() || encoded.size() > 64 * 1024 * 1024) return false;
        ComPtr<IWICStream> stream;
        return SUCCEEDED(factory->CreateStream(&stream)) &&
               SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(encoded.data()),
                                                      static_cast<DWORD>(encoded.size()))) &&
               SUCCEEDED(
                   factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder));
    };
    for (auto pack = packs.rbegin(); pack != packs.rend() && !decoder; ++pack) {
        for (auto extension : { ".png", ".tga" }) {
            auto asset = std::filesystem::path(relativePath + extension);
            std::error_code error;
            auto file = *pack / asset;
            if (std::filesystem::is_regular_file(file, error) &&
                SUCCEEDED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                                                             WICDecodeMetadataCacheOnLoad, &decoder)))
                break;
            auto encoded = readPacked(*pack, asset);
            if (encoded.empty()) continue;
            if (asset.extension() == ".tga") {
                if (auto tga = readTga(encoded)) return tga;
                continue;
            }
            if (decodePng(encoded)) break;
        }
    }
    if (!decoder) return std::nullopt;

    ComPtr<IWICBitmapFrameDecode> frame;
    UINT width = 0;
    UINT height = 0;
    if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height))) return std::nullopt;
    auto edge = static_cast<INT>(std::min(width, height));
    if (edge <= 0 || edge > 4096) return std::nullopt;
    ComPtr<IWICBitmapClipper> clipper;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    WICRect firstFrame { 0, 0, edge, edge };
    if (FAILED(factory->CreateBitmapClipper(&clipper)) || FAILED(clipper->Initialize(frame.Get(), &firstFrame)) ||
        FAILED(factory->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(clipper.Get(), tileSize, tileSize, WICBitmapInterpolationModeFant)) ||
        FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)))
        return std::nullopt;

    Tile tile {};
    if (FAILED(converter->CopyPixels(nullptr, tileSize * sizeof(uint32_t), sizeof(tile),
                                     reinterpret_cast<BYTE*>(tile.data()))))
        return std::nullopt;
    return tile;
}
