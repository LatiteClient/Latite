#include "pch.h"
#include "Minimap.h"

#include "client/event/events/KeyUpdateEvent.h"
#include "client/event/events/RendererCleanupEvent.h"
#include "client/event/events/TickEvent.h"
#include "client/screen/ScreenManager.h"
#include "mc/common/entity/component/ActorTypeComponent.h"
#include "mc/common/world/level/BlockSource.h"
#include "mc/common/world/level/block/Block.h"
#include "mc/common/client/renderer/Tessellator.h"
#include <cmath>
#include <cstring>

namespace {
    constexpr float mapSize = 128.f;
    constexpr auto background = d2d::Color::RGB(27, 33, 39);
    constexpr auto grass = d2d::Color::RGB(111, 153, 77);
    constexpr auto water = d2d::Color::RGB(60, 109, 172);
    constexpr auto foliage = d2d::Color::RGB(61, 110, 63);
    constexpr auto stone = d2d::Color::RGB(130, 133, 138);

    constexpr size_t liquidSlot = 5;
    constexpr size_t minHeightSlot = 35;
    constexpr size_t maxHeightSlot = 36;
    constexpr size_t chunkAtSlot = 40;
    constexpr size_t surfaceHeightSlot = 46;
    constexpr size_t mapColorSlot = 129;

    bool isAir(std::string_view id) {
        return id == "minecraft:air" || id == "minecraft:cave_air" || id == "minecraft:void_air";
    }

    template<size_t N>
    bool matchesEntry(SDK::BlockSource& source, size_t slot, std::array<uint8_t, N> const& bytes) {
        auto entry = (*reinterpret_cast<void***>(&source))[slot];
        return entry && std::memcmp(entry, bytes.data(), bytes.size()) == 0;
    }

    bool hasNativeMapLookups(SDK::BlockSource& source) {
        return Latite::get().gameVersion == "1.26.65" &&
               matchesEntry(source, minHeightSlot, std::to_array<uint8_t>({ 0x0F, 0xB7, 0x41, 0x3A, 0xC3 })) &&
               matchesEntry(source, maxHeightSlot, std::to_array<uint8_t>({ 0x0F, 0xB7, 0x41, 0x38, 0xC3 })) &&
               matchesEntry(source, chunkAtSlot, std::to_array<uint8_t>({ 0x48, 0x83, 0xEC, 0x38 })) &&
               matchesEntry(source, surfaceHeightSlot,
                            std::to_array<uint8_t>({ 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x44,
                                                     0x89, 0xCD, 0x44, 0x89, 0xC3, 0x49, 0x89, 0xD6 })) &&
               matchesEntry(source, liquidSlot,
                            std::to_array<uint8_t>({ 0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xD6, 0x48, 0x89,
                                                     0xCF, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0x40, 0x20 }));
    }

    struct NativeMapColors {
        using ComponentLookup = void const* (*)(SDK::Block const*);
        using TintLookup = void const* (*)(uint8_t);
        ComponentLookup getComponent = nullptr;
        TintLookup getTint = nullptr;
        bool verified = false;
    };

    NativeMapColors nativeMapColors() {
        auto base = reinterpret_cast<uint8_t const*>(GetModuleHandleW(nullptr));
        if (!base || Latite::get().gameVersion != "1.26.65") return {};
        auto blockColorCall = base + 0x1AE1EC2;
        auto componentCall = base + 0x1AE1E75;
        auto tintCall = base + 0x1AE1E87;
        constexpr auto callBytes = std::to_array<uint8_t>(
            { 0x48, 0x8B, 0x4E, 0x68, 0x48, 0x8B, 0x01, 0x48, 0x8B, 0x80, 0x08, 0x04, 0x00, 0x00 });
        if (std::memcmp(blockColorCall, callBytes.data(), callBytes.size()) != 0 || *componentCall != 0xE8 ||
            *tintCall != 0xE8)
            return {};
        auto target = [](uint8_t const* call) {
            int32_t displacement = 0;
            std::memcpy(&displacement, call + 1, sizeof(displacement));
            return call + 5 + displacement;
        };
        return { reinterpret_cast<NativeMapColors::ComponentLookup>(target(componentCall)),
                 reinterpret_cast<NativeMapColors::TintLookup>(target(tintCall)), true };
    }

    d2d::Color readNativeColor(NativeMapColors const& api, SDK::BlockSource& region, BlockPos const& pos,
                               SDK::Block const& block, SDK::BlockLegacy& type) {
        alignas(16) d2d::Color result { 0.f, 0.f, 0.f, 0.f };
        if (auto component = static_cast<uint8_t const*>(api.getComponent(&block))) {
            std::memcpy(&result, component, sizeof(result));
            if (auto tint = api.getTint(component[16])) {
                alignas(16) d2d::Color multiplier { 1.f, 1.f, 1.f, 1.f };
                memory::callVirtual<void*, d2d::Color*, SDK::BlockSource&, BlockPos const&>(const_cast<void*>(tint), 1,
                                                                                            &multiplier, region, pos);
                result = { result.r * multiplier.r, result.g * multiplier.g, result.b * multiplier.b,
                           result.a * multiplier.a };
            }
        } else {
            memory::callVirtual<void*, d2d::Color*, SDK::BlockSource&, BlockPos const&, SDK::Block const&>(
                &type, mapColorSlot, &result, region, pos, block);
        }
        return result;
    }

    bool isWater(std::string_view id) {
        return id == "minecraft:water" || id == "minecraft:flowing_water" || id == "minecraft:bubble_column" ||
               id == "minecraft:seagrass" || id == "minecraft:kelp" || id == "minecraft:kelp_plant";
    }

    d2d::Color terrainColor(std::string_view id) {
        if (isWater(id)) return water;
        if (id.find("cherry") != id.npos && id.ends_with("leaves")) return d2d::Color::RGB(223, 153, 170);
        if (id.find("pale_oak") != id.npos && id.ends_with("leaves")) return d2d::Color::RGB(128, 143, 118);
        if (id.find("spruce") != id.npos && id.ends_with("leaves")) return d2d::Color::RGB(67, 102, 80);
        if (id.find("birch") != id.npos && id.ends_with("leaves")) return d2d::Color::RGB(112, 143, 68);
        if (id.ends_with("leaves")) return foliage;
        if (id.ends_with("log") || id.ends_with("wood")) return d2d::Color::RGB(100, 79, 56);
        if (id.ends_with("planks")) return d2d::Color::RGB(166, 130, 85);
        if (id.ends_with("gravel")) return d2d::Color::RGB(143, 133, 126);
        if (id.ends_with("clay")) return d2d::Color::RGB(149, 161, 179);
        if (id.ends_with("mud")) return d2d::Color::RGB(81, 69, 64);
        if (id.ends_with("cobblestone")) return d2d::Color::RGB(105, 109, 109);
        if (id.ends_with("terracotta")) return d2d::Color::RGB(159, 102, 79);
        if (id.ends_with("bricks") || id.ends_with("brick")) return d2d::Color::RGB(156, 100, 91);
        if (id.ends_with("deepslate") || id.ends_with("blackstone")) return d2d::Color::RGB(77, 76, 80);
        if (id.ends_with("granite")) return d2d::Color::RGB(149, 109, 96);
        if (id.ends_with("diorite") || id.ends_with("quartz_block")) return d2d::Color::RGB(190, 187, 176);
        if (id == "minecraft:grass" || id == "minecraft:grass_block" || id == "minecraft:moss_block") return grass;
        if (id.find("red_sand") != id.npos) return d2d::Color::RGB(184, 104, 51);
        if (id.ends_with("sand") || id.ends_with("sandstone")) return d2d::Color::RGB(215, 200, 145);
        if (id.ends_with("snow") || id.ends_with("snow_layer")) return d2d::Color::RGB(228, 238, 241);
        if (id.ends_with("ice")) return d2d::Color::RGB(138, 182, 222);
        if (id.ends_with("lava")) return d2d::Color::RGB(225, 106, 34);
        if (id == "minecraft:netherrack" || id.ends_with("nylium")) return d2d::Color::RGB(128, 62, 58);
        if (id == "minecraft:end_stone") return d2d::Color::RGB(216, 218, 158);
        if (id.ends_with("dirt")) return d2d::Color::RGB(128, 99, 68);
        return stone;
    }

    uint32_t packColor(d2d::Color const& color) {
        auto channel = [](float value) {
            return static_cast<uint32_t>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f);
        };
        return 0xff000000u | (channel(color.r) << 16) | (channel(color.g) << 8) | channel(color.b);
    }

}

void Minimap::drawTerrain(DrawUtil& dc, d2d::Rect const& bounds, Raster& raster) {
    int size = raster.size;
    if (!dc.isMinecraft()) {
        auto& d2d = static_cast<D2DUtil&>(dc);
        auto side = static_cast<UINT32>(size * raster.density);
        auto pitch = side * static_cast<UINT32>(sizeof(uint32_t));
        if (raster.context != d2d.ctx || (raster.bitmap && raster.bitmap->GetPixelSize().width != side)) {
            raster.bitmap.Reset();
            raster.context = d2d.ctx;
        }
        if (raster.bitmap && raster.upload &&
            FAILED(raster.bitmap->CopyFromMemory(nullptr, raster.pixels.data(), pitch))) {
            raster.bitmap.Reset();
        }
        if (!raster.bitmap) {
            auto format = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            d2d.ctx->CreateBitmap(D2D1::SizeU(side, side), raster.pixels.data(), pitch, &format,
                                  raster.bitmap.GetAddressOf());
        }
        if (raster.bitmap) {
            raster.upload = false;
            d2d.ctx->DrawBitmap(raster.bitmap.Get(), d2d.getRect(bounds), 1.f,
                                D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        }
        return;
    }

    auto& mc = static_cast<MCDrawUtil&>(dc);
    auto tess = mc.scn->tess;
    mc.flush(false);
    float cellSize = bounds.getWidth() / static_cast<float>(size);
    constexpr int rowsPerBatch = 16;
    for (int row = 0; row < size; ++row) {
        if (row % rowsPerBatch == 0) {
            tess->begin(SDK::Primitive::Quad, std::min(rowsPerBatch, size - row) * size * 4);
            *mc.scn->shaderColor = { 1.f, 1.f, 1.f, 1.f };
        }
        for (int column = 0; column < size;) {
            auto pixel = raster.pixels[row * size + column];
            int end = column + 1;
            while (end < size && raster.pixels[row * size + end] == pixel)
                ++end;
            auto quad = mc.getRect({ bounds.left + column * cellSize, bounds.top + row * cellSize,
                                     bounds.left + end * cellSize, bounds.top + (row + 1) * cellSize });
            tess->color(d2d::Color::RGB((pixel >> 16) & 255, (pixel >> 8) & 255, pixel & 255));
            tess->vertex(quad.left, quad.bottom);
            tess->vertex(quad.right, quad.bottom);
            tess->vertex(quad.right, quad.top);
            tess->vertex(quad.left, quad.top);
            column = end;
        }
        if ((row + 1) % rowsPerBatch == 0 || row + 1 == size) mc.flush(false);
    }
}

std::optional<Minimap::Surface> Minimap::sampleColumn(SDK::BlockSource& region, int x, int y, int z, int hint,
                                                      int& remainingReads, std::optional<int> nativeStartY) {
    static auto const mapColors = nativeMapColors();
    auto material = [&](SDK::Block const* block, int height, bool liquidOnly) -> std::optional<Surface> {
        auto type = block ? block->getBlockType() : nullptr;
        if (!type) return std::nullopt;

        auto id = type->namespacedId.getString();
        if (liquidOnly && !isWater(id) && id != "minecraft:lava" && id != "minecraft:flowing_lava") return std::nullopt;
        if (id.empty() || isAir(id) || id == "minecraft:short_grass" || id == "minecraft:tallgrass" ||
            id == "minecraft:double_plant") {
            return std::nullopt;
        }
        auto materialId = static_cast<uint32_t>(type->namespacedId.hash);
        materialNames.try_emplace(materialId, id);
        bool waterSurface = isWater(id);
        bool glass = id.ends_with("_glass") || id.ends_with(":glass") || id.ends_with("glass_pane");
        bool leaves = id.ends_with("leaves");
        bool ice = id == "minecraft:ice" || id == "minecraft:frosted_ice";
        uint8_t opacity = waterSurface ? 156 : glass ? 245 : ice ? 190 : leaves ? 254 : 255;
        auto makeSurface = [&](d2d::Color color) {
            return Surface { color, height, materialId, opacity, packColor(waterSurface ? water : background) };
        };
        if (nativeStartY && mapColors.verified) {
            auto color = readNativeColor(mapColors, region, BlockPos { x, height, z }, *block, *type);
            if ((id == "minecraft:grass_block" || id == "minecraft:grass") &&
                (!std::isfinite(color.g) || color.a <= 0.f || color.g <= color.r || color.g <= color.b)) {
                color = grass;
            }
            if (std::isfinite(color.r) && std::isfinite(color.g) && std::isfinite(color.b) && std::isfinite(color.a) &&
                color.a > 0.f)
                return makeSurface(color);
            if (opacity == 255 && !id.ends_with("_carpet") && !id.ends_with("_slab") && !id.ends_with("_stairs") &&
                id != "minecraft:snow_layer")
                return std::nullopt;
        }
        return makeSurface(glass ? d2d::Color::RGB(202, 222, 226) : terrainColor(id));
    };
    auto read = [&](int height) {
        --remainingReads;
        return material(region.getBlock(BlockPos { x, height, z }), height, false);
    };
    auto sampleBacking = [&](Surface& surface, int bottom) {
        if (surface.opacity == 255) return;
        for (int height = surface.height - 1; height >= std::max(bottom, surface.height - 8); --height) {
            if (remainingReads <= 1) {
                remainingReads = 0;
                return;
            }
            auto backing = read(height);
            if (backing && backing->opacity == 255) {
                surface.backing = packColor(backing->color);
                break;
            }
        }
    };

    if (nativeStartY) {
        BlockPos column { x, *nativeStartY, z };
        --remainingReads;
        if (!memory::callVirtual<void*, BlockPos const&>(&region, chunkAtSlot, column)) return std::nullopt;
        int bottom = memory::callVirtual<short>(&region, minHeightSlot);
        --remainingReads;
        int above = memory::callVirtual<short, BlockPos const&, bool, bool, bool>(&region, surfaceHeightSlot, column,
                                                                                  true, true, false);

        int start = std::min(above, *nativeStartY);
        for (int candidate = start; candidate >= std::max(bottom, start - 8) && remainingReads >= 2; --candidate) {
            BlockPos blockPos { x, candidate, z };
            auto surface = read(candidate);
            if (!surface) {
                --remainingReads;
                auto liquid = memory::callVirtual<SDK::Block const*, BlockPos const&>(&region, liquidSlot, blockPos);
                surface = material(liquid, candidate, true);
            }
            if (!surface) continue;

            sampleBacking(*surface, bottom);
            return surface;
        }
        return std::nullopt;
    }

    int top = std::clamp(hint + 5, y - 48, y + 24);
    for (int height = top; height >= y - 48 && remainingReads > 0; --height) {
        auto surface = read(height);
        if (!surface) continue;
        if (height == top) {
            for (int above = height + 1; above <= y + 24 && remainingReads > 0; ++above) {
                auto next = read(above);
                if (!next) break;
                surface = next;
            }
        }
        sampleBacking(*surface, y - 48);
        return surface;
    }
    return std::nullopt;
}

Minimap::Minimap()
    : HUDModule("Minimap", LocalizeString::get("client.hudmodule.minimap.name"),
                LocalizeString::get("client.hudmodule.minimap.desc"), HUD) {
    rect = { 0.f, 0.f, mapSize, mapSize };
    addSliderSetting("terrainScale", LocalizeString::get("client.hudmodule.minimap.terrainScale.name"),
                     LocalizeString::get("client.hudmodule.minimap.terrainScale.desc"), terrainScale,
                     FloatValue(minTerrainScale), FloatValue(maxTerrainScale), FloatValue(0.01f));
    addSetting("mapKey", LocalizeString::get("client.hudmodule.minimap.mapKey.name"),
               LocalizeString::get("client.hudmodule.minimap.mapKey.desc"), mapKey);
    listen<TickEvent>(&Minimap::onTick);
    listen<KeyUpdateEvent>(&Minimap::onMapKey, false, 2);
    listen<RendererCleanupEvent>(&Minimap::onRendererCleanup, true);
}

void Minimap::afterLoadConfig() {
    HUDModule::afterLoadConfig();
    auto& shortcut = std::get<KeyValue>(mapKey);
    if (shortcut.value == 'M' && Latite::get().getMenuKey().value == 'M') shortcut = KeyValue('N');
}

void Minimap::onRendererCleanup(Event&) {
    std::scoped_lock lock(rasterMutex);
    hudRaster.bitmap.Reset();
    worldRaster.bitmap.Reset();
    hudRaster.context = nullptr;
    worldRaster.context = nullptr;
    playerArrowBitmap.Reset();
}

uint64_t Minimap::chunkKey(int x, int z) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(x >> 4)) << 32) | static_cast<uint32_t>(z >> 4);
}

int Minimap::columnIndex(int x, int z) {
    return (z & 15) * 16 + (x & 15);
}

void Minimap::onDisable() {
    auto& screenManager = Latite::getScreenManager();
    if (screenManager.get<WorldMapScreen>().isActive()) screenManager.exitCurrentScreen();

    std::scoped_lock lock(mapMutex);
    clearTerrain();
    ready = false;
    level = nullptr;
    region = nullptr;
    player = nullptr;
    nextColumn = 0;
    nextHudColumn = 0;
    playerPins.clear();
    localYaw = 0.f;
    playerTicks = 0;
}

void Minimap::clearTerrain() {
    chunks.clear();
    chunkOrder.clear();
    ++terrainRevision;
}

void Minimap::onMapKey(Event& event) {
    auto& input = static_cast<KeyUpdateEvent&>(event);
    auto shortcut = std::get<KeyValue>(mapKey).value;
    if (shortcut == 0 || !input.isDown() || input.getKey() != shortcut) return;

    auto& screenManager = Latite::getScreenManager();
    if (screenManager.get<WorldMapScreen>().isActive()) {
        screenManager.exitCurrentScreen();
    } else {
        auto client = SDK::ClientInstance::get();
        if (!client || !client->getLocalPlayer() || input.inUI() || screenManager.getActiveScreen()) return;
        screenManager.showScreen<WorldMapScreen>();
    }
    input.setCancelled(true);
}

Minimap::Surface const* Minimap::surfaceAt(int x, int z) const {
    auto chunk = chunks.find(chunkKey(x, z));
    if (chunk == chunks.end()) return nullptr;
    auto const& surface = chunk->second[columnIndex(x, z)];
    return surface ? &*surface : nullptr;
}

bool Minimap::setMarker(std::wstring id, Vec2 point, std::wstring label) {
    auto client = SDK::ClientInstance::get();
    auto currentPlayer = client ? client->getLocalPlayer() : nullptr;
    auto currentRegion = currentPlayer ? client->getRegion() : nullptr;
    if (!currentRegion || id.empty() || id.size() > 64 || label.size() > 80 || !std::isfinite(point.x) ||
        !std::isfinite(point.y) || std::abs(point.x) > 30'000'000.f || std::abs(point.y) > 30'000'000.f)
        return false;

    std::scoped_lock lock(mapMutex);
    std::erase_if(markers, [&](auto const& entry) {
        return entry.region != currentRegion || entry.player != currentPlayer;
    });
    auto existing = std::find_if(markers.begin(), markers.end(), [&](auto const& entry) {
        return entry.id == id;
    });
    Marker marker { std::move(id), point, std::move(label), currentRegion, currentPlayer };
    if (existing != markers.end()) {
        *existing = std::move(marker);
        return true;
    }
    if (markers.size() >= 128) return false;
    markers.push_back(std::move(marker));
    return true;
}

bool Minimap::removeMarker(std::wstring const& id) {
    std::scoped_lock lock(mapMutex);
    return std::erase_if(markers, [&](auto const& entry) {
               return entry.id == id;
           }) != 0;
}

void Minimap::updatePlayerPins(SDK::Level& world, SDK::LocalPlayer& local) {
    localYaw = local.actorRotation ? local.getRot().y : 0.f;
    bool refreshPlayers = playerTicks++ % 4 == 0;
    if (local.getCommandPermissionLevel() <= 0) {
        playerPins.clear();
        return;
    }
    if (!refreshPlayers) return;

    playerPins.clear();
    for (auto actor : world.getRuntimeActorList()) {
        if (!actor || actor == &local || !actor->stateVector) continue;
        auto type = actor->tryGetComponent<SDK::ActorTypeComponent>();
        if (!type || type->type != 319 || actor->dimension.get() != local.dimension.get()) continue;

        auto const& pos = actor->getPos();
        if (!std::isfinite(pos.x) || !std::isfinite(pos.z)) continue;
        playerPins.push_back({ { pos.x, pos.z }, actor->actorRotation ? actor->getRot().y : 0.f });
    }
}

void Minimap::storeSurface(int x, int z, Surface const& surface) {
    constexpr size_t maxCachedChunks = 8192;
    auto coordinate = chunkKey(x, z);
    auto [chunk, inserted] = chunks.try_emplace(coordinate);
    if (inserted) {
        chunkOrder.push_back(coordinate);
        if (chunkOrder.size() > maxCachedChunks) {
            chunks.erase(chunkOrder.front());
            chunkOrder.pop_front();
        }
    }
    chunk->second[columnIndex(x, z)] = surface;
    ++terrainRevision;
}

void Minimap::onTick(Event& event) {
    auto currentLevel = static_cast<TickEvent&>(event).getLevel();
    auto client = SDK::ClientInstance::get();
    auto currentPlayer = client ? client->getLocalPlayer() : nullptr;
    auto currentRegion = currentPlayer ? client->getRegion() : nullptr;

    std::scoped_lock lock(mapMutex);
    if (level != currentLevel || region != currentRegion || player != currentPlayer) {
        if (level != currentLevel || region != currentRegion) clearTerrain();
        ready = false;
        level = currentLevel;
        region = currentRegion;
        player = currentPlayer;
        nextColumn = 0;
        nextHudColumn = 0;
        playerPins.clear();
        localYaw = 0.f;
        playerTicks = 0;
    }
    std::erase_if(markers, [&](auto const& entry) {
        return entry.region != currentRegion || entry.player != currentPlayer;
    });
    if (!currentLevel || !currentRegion) return;

    auto pos = currentPlayer->getPos();
    int centerX = static_cast<int>(std::floor(pos.x));
    int centerZ = static_cast<int>(std::floor(pos.z));
    int y = static_cast<int>(std::floor(pos.y));
    if (!ready || std::abs(y - sampleY) >= 24) {
        sampleY = y;
    }
    position = { pos.x, pos.z };
    ready = true;
    updatePlayerPins(*currentLevel, *currentPlayer);

    std::optional<int> nativeStartY;
    if (hasNativeMapLookups(*currentRegion)) {
        int top = memory::callVirtual<short>(currentRegion, maxHeightSlot) - 1;
        auto dimension = currentPlayer->dimension.get();
        nativeStartY = dimension && dimension->dimensionName == "Nether" ? std::min(top, y + 12) : top;
    }

    auto sampleArea = [&](int width, int& cursor, int reads, int columns) {
        int originX = centerX - width / 2;
        int originZ = centerZ - width / 2;
        for (int index = 0; index < columns && reads > 0; ++index) {
            int x = originX + (cursor % width - originX % width + width) % width;
            int z = originZ + (cursor / width - originZ % width + width) % width;
            auto old = surfaceAt(x, z);
            auto neighbor = surfaceAt(x - 1, z);
            if (!neighbor) neighbor = surfaceAt(x, z - 1);
            int hint = old ? old->height : (neighbor ? neighbor->height : sampleY + 2);
            if (reads < (nativeStartY ? 4 : 1)) break;
            auto surface = sampleColumn(*currentRegion, x, sampleY, z, hint, reads, nativeStartY);
            if (reads <= 0) break;

            if (surface && (!old || old->height != surface->height || old->material != surface->material ||
                            old->color.r != surface->color.r || old->color.g != surface->color.g ||
                            old->color.b != surface->color.b || old->backing != surface->backing)) {
                storeSurface(x, z, *surface);
            }
            cursor = (cursor + 1) % (width * width);
        }
    };

    sampleArea(priorityCells, nextHudColumn, nativeStartY ? 2048 : 900, nativeStartY ? 512 : 128);
    sampleArea(gridSize, nextColumn, nativeStartY ? 4096 : 1200, nativeStartY ? 1024 : 192);
}

void Minimap::render(DrawUtil& dc, bool, bool inEditor) {
    auto client = SDK::ClientInstance::get();
    if ((!client || !client->getLocalPlayer()) && !inEditor) return;
    float zoom = std::get<FloatValue>(terrainScale).value;
    if (!std::isfinite(zoom)) zoom = 2.5f;
    zoom = std::clamp(zoom, minTerrainScale, maxTerrainScale);
    int visibleBlocks = std::min(gridSize, static_cast<int>(std::lround(mapSize / zoom)));
    d2d::Rect bounds { 0.f, 0.f, mapSize, mapSize };
    renderMap(dc, bounds, bounds, visibleBlocks, {}, hudRaster);
}

void Minimap::renderMap(DrawUtil& dc, d2d::Rect const& bounds, d2d::Rect const& viewport, int visibleBlocks,
                        Vec2 offset) {
    renderMap(dc, bounds, viewport, visibleBlocks, offset, worldRaster);
}

std::wstring Minimap::describeMapTile(Vec2 normalizedPoint, int visibleBlocks, Vec2 offset) {
    std::scoped_lock lock(mapMutex);
    if (!ready) return {};
    int x = static_cast<int>(std::floor(static_cast<double>(position.x) + offset.x +
                                        (static_cast<double>(normalizedPoint.x) - 0.5) * visibleBlocks));
    int z = static_cast<int>(std::floor(static_cast<double>(position.y) + offset.y +
                                        (static_cast<double>(normalizedPoint.y) - 0.5) * visibleBlocks));
    auto surface = surfaceAt(x, z);
    if (!surface) return {};
    auto name = materialNames.find(surface->material);
    if (name == materialNames.end()) return {};
    return std::format(L"{}   {}, {}, {}", util::StrToWStr(name->second), x, surface->height, z);
}

void Minimap::loadPendingTextures() {
    if (!Latite::getRenderer().getImagingFactory()) return;
    for (int i = 0; i < 3 && !pendingTextures.empty(); ++i) {
        auto [material, name] = std::move(pendingTextures.front());
        pendingTextures.pop_front();
        auto tile = blockTextures.load(name);
        if (!tile) continue;
        bool tinted =
            name == "minecraft:grass" || name == "minecraft:grass_block" || isWater(name) || name.ends_with("leaves");
        auto& texture = terrainTextures[material];
        std::array<float, 3> totals {};
        float weight = 0.f;
        for (auto texel : *tile) {
            float alpha = static_cast<float>(texel >> 24) / 255.f;
            totals[0] += static_cast<float>((texel >> 16) & 255) * alpha;
            totals[1] += static_cast<float>((texel >> 8) & 255) * alpha;
            totals[2] += static_cast<float>(texel & 255) * alpha;
            weight += alpha;
        }
        if (weight == 0.f) continue;
        for (size_t channel = 0; channel < totals.size(); ++channel)
            texture.mean[channel] = totals[channel] / weight;
        texture.tile = std::move(tile);
        texture.tinted = tinted;
        texture.coverage = weight / texture.tile->size();
        ++textureRevision;
    }
}

void Minimap::paintTile(Raster& raster, int column, int row, Surface const& surface, uint8_t elevationShade) {
    int density = raster.density;
    float shade = elevationShade / 63.f;
    auto [texture, inserted] = terrainTextures.try_emplace(surface.material);
    if (inserted) {
        if (auto name = materialNames.find(surface.material); name != materialNames.end()) {
            pendingTextures.emplace_back(surface.material, name->second);
        }
    }
    auto const& tile = texture->second.tile;
    auto const& mean = texture->second.mean;
    bool useMapTint = texture->second.tinted;
    std::array<float, 3> color { surface.color.r * 255.f, surface.color.g * 255.f, surface.color.b * 255.f };
    float opacity = surface.opacity / 255.f;
    auto compose = [&](int index, float foreground, float coverage) {
        float backing = static_cast<float>((surface.backing >> ((2 - index) * 8)) & 255);
        float value = std::lerp(backing, foreground, coverage * opacity);
        return static_cast<uint32_t>(std::clamp(value * shade, 0.f, 255.f));
    };
    int pitch = raster.size * density;
    if (!tile || density == 1) {
        float coverage = surface.opacity == 255   ? 1.f
                         : tile                   ? texture->second.coverage
                         : surface.opacity == 245 ? 0.18f
                                                  : 1.f;
        auto const& center = tile && !useMapTint ? mean : color;
        auto base = 0xff000000u | (compose(0, center[0], coverage) << 16) | (compose(1, center[1], coverage) << 8) |
                    compose(2, center[2], coverage);
        for (int y = 0; y < density; ++y) {
            std::fill_n(raster.pixels.data() + (row * density + y) * pitch + column * density, density, base);
        }
        return;
    }

    uint64_t style = (static_cast<uint64_t>(useMapTint ? packColor(surface.color) & 0xffffff : 0) << 34) |
                     (static_cast<uint64_t>(surface.backing & 0xffffff) << 10) |
                     (static_cast<uint64_t>(elevationShade) << 4) | static_cast<uint64_t>(density);
    auto& variants = texture->second.shadedTiles;
    if (variants.size() >= 64 && !variants.contains(style)) variants.clear();
    auto [variant, needsBake] = variants.try_emplace(style);
    auto& pixels = variant->second;
    if (needsBake) {
        constexpr int tileSize = MinimapTextures::tileSize;
        int samples = tileSize / density;
        for (int y = 0; y < density; ++y) {
            for (int x = 0; x < density; ++x) {
                std::array<float, 3> detail {};
                float coverage = 0.f;
                for (int sy = 0; sy < samples; ++sy) {
                    for (int sx = 0; sx < samples; ++sx) {
                        auto texel = (*tile)[(y * samples + sy) * tileSize + x * samples + sx];
                        float alpha = static_cast<float>(texel >> 24) / 255.f;
                        coverage += alpha;
                        for (int channel = 0; channel < 3; ++channel) {
                            float source = static_cast<float>((texel >> ((2 - channel) * 8)) & 255);
                            detail[channel] += source * alpha;
                        }
                    }
                }
                auto channel = [&](int index) {
                    float source = coverage > 0.f ? detail[index] / coverage : mean[index];
                    if (useMapTint) source += color[index] - mean[index];
                    float alpha = surface.opacity == 255 ? 1.f : coverage / (samples * samples);
                    return compose(index, source, alpha);
                };
                pixels[y * density + x] = 0xff000000u | (channel(0) << 16) | (channel(1) << 8) | channel(2);
            }
        }
    }
    for (int y = 0; y < density; ++y) {
        std::copy_n(pixels.data() + y * density, density,
                    raster.pixels.data() + (row * density + y) * pitch + column * density);
    }
}

void Minimap::drawPlayerArrow(DrawUtil& dc, Vec2 point, float size, float yaw, bool local) {
    if (!triedPlayerArrows && Latite::getRenderer().getImagingFactory()) {
        triedPlayerArrows = true;
        playerArrows = blockTextures.loadPlayerArrows();
    }
    float half = size / 2.f;
    d2d::Rect bounds { point.x - half, point.y - half, point.x + half, point.y + half };
    if (!playerArrows) {
        dc.fillRectangle(bounds, local ? d2d::Colors::WHITE : d2d::Color::RGB(0, 224, 67));
        return;
    }

    float degrees = std::isfinite(yaw) ? std::remainder(yaw, 360.f) + 180.f : 0.f;
    constexpr int edge = MinimapTextures::arrowSize;
    constexpr int pitch = MinimapTextures::arrowSheetWidth;
    int start = local ? 0 : edge;
    if (!dc.isMinecraft()) {
        auto& d2d = static_cast<D2DUtil&>(dc);
        if (!playerArrowBitmap) {
            auto properties = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.f, 96.f);
            if (FAILED(d2d.ctx->CreateBitmap(D2D1::SizeU(pitch, edge), playerArrows->data(), pitch * sizeof(uint32_t),
                                             &properties, playerArrowBitmap.GetAddressOf())))
                return;
        }
        auto dest = d2d.getRect(bounds);
        auto source = D2D1::RectF(static_cast<float>(start), 0.f, static_cast<float>(start + edge), edge);
        D2D1::Matrix3x2F previous;
        d2d.ctx->GetTransform(&previous);
        d2d.ctx->SetTransform(
            D2D1::Matrix3x2F::Rotation(degrees, { (dest.left + dest.right) / 2.f, (dest.top + dest.bottom) / 2.f }) *
            previous);
        d2d.ctx->DrawBitmap(playerArrowBitmap.Get(), dest, 1.f, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR,
                            source);
        d2d.ctx->SetTransform(previous);
        return;
    }

    auto& mc = static_cast<MCDrawUtil&>(dc);
    auto dest = mc.getRect(bounds);
    auto tess = mc.scn->tess;
    float radians = LatiteMath::deg2rad(degrees);
    float cosine = std::cos(radians), sine = std::sin(radians);
    float step = (dest.right - dest.left) / edge;
    float centerX = (dest.left + dest.right) / 2.f, centerY = (dest.top + dest.bottom) / 2.f;
    auto vertex = [&](int x, int y) {
        float dx = (x - edge / 2.f) * step, dy = (y - edge / 2.f) * step;
        tess->vertex(centerX + dx * cosine - dy * sine, centerY + dx * sine + dy * cosine);
    };
    mc.flush(false);
    tess->begin(SDK::Primitive::Quad, edge * edge * 4);
    *mc.scn->shaderColor = { 1.f, 1.f, 1.f, 1.f };
    for (int row = 0; row < edge; ++row) {
        for (int column = 0; column < edge;) {
            auto pixel = (*playerArrows)[row * pitch + start + column];
            int end = column + 1;
            while (end < edge && (*playerArrows)[row * pitch + start + end] == pixel)
                ++end;
            if (pixel >> 24) {
                tess->color(d2d::Color::RGB((pixel >> 16) & 255, (pixel >> 8) & 255, pixel & 255));
                vertex(column, row + 1);
                vertex(end, row + 1);
                vertex(end, row);
                vertex(column, row);
            }
            column = end;
        }
    }
    mc.flush(false);
}

void Minimap::renderMap(DrawUtil& dc, d2d::Rect const& bounds, d2d::Rect const& viewport, int size, Vec2 offset,
                        Raster& raster) {
    std::scoped_lock rasterLock(rasterMutex);
    float cellSize = bounds.getWidth() / static_cast<float>(size);
    bool smoothPan = !dc.isMinecraft();
    int rasterSize = size + (smoothPan ? 1 : 0);
    auto terrainBounds = bounds;
    int density = 1;
    if (smoothPan) {
        float target = cellSize * (&raster == &hudRaster ? getScale() : 1.f);
        while (density < MinimapTextures::tileSize && target > density && size * density * 2 <= 1024)
            density *= 2;
    }
    Vec2 marker {};
    bool expanded = &raster == &worldRaster;
    float arrowSize = expanded ? std::clamp(cellSize * 1.3f, 8.f, 24.f) : 9.f;
    bool validWorld = false;
    float yaw = 0.f;
    std::vector<PlayerPin> otherPlayers;
    std::vector<Marker> customMarkers;

    auto client = SDK::ClientInstance::get();
    auto currentPlayer = client ? client->getLocalPlayer() : nullptr;
    auto currentRegion = currentPlayer ? client->getRegion() : nullptr;
    if (currentRegion) {
        std::scoped_lock lock(mapMutex);
        if (ready && currentRegion == region && currentPlayer == player) {
            if (smoothPan) loadPendingTextures();
            validWorld = true;
            double viewX = static_cast<double>(position.x) + offset.x - size / 2.0;
            double viewZ = static_cast<double>(position.y) + offset.y - size / 2.0;
            int originX = smoothPan ? static_cast<int>(std::floor(viewX))
                                    : static_cast<int>(std::floor(position.x + offset.x)) - size / 2;
            int originZ = smoothPan ? static_cast<int>(std::floor(viewZ))
                                    : static_cast<int>(std::floor(position.y + offset.y)) - size / 2;
            if (smoothPan) {
                terrainBounds.left -= static_cast<float>(viewX - originX) * cellSize;
                terrainBounds.top -= static_cast<float>(viewZ - originZ) * cellSize;
                terrainBounds.right = terrainBounds.left + rasterSize * cellSize;
                terrainBounds.bottom = terrainBounds.top + rasterSize * cellSize;
            }
            marker = { terrainBounds.left + static_cast<float>(static_cast<double>(position.x) - originX) * cellSize,
                       terrainBounds.top + static_cast<float>(static_cast<double>(position.y) - originZ) * cellSize };
            yaw = localYaw;
            otherPlayers = playerPins;
            for (auto const& entry : markers) {
                if (entry.region == currentRegion && entry.player == currentPlayer) customMarkers.push_back(entry);
            }

            auto now = std::chrono::steady_clock::now();
            bool moved =
                raster.x != originX || raster.z != originZ || raster.size != rasterSize || raster.density != density;
            bool due = now - raster.refreshed >= std::chrono::milliseconds(100);
            bool texturesChanged = raster.textureRevision != textureRevision;
            if (moved || ((raster.revision != terrainRevision || texturesChanged) && (!expanded || due))) {
                raster.refreshed = now;
                raster.revision = terrainRevision;
                raster.x = originX;
                raster.z = originZ;
                raster.size = rasterSize;
                raster.density = density;
                raster.textureRevision = textureRevision;
                raster.hasTerrain = false;
                raster.upload = true;
                raster.pixels.assign(rasterSize * rasterSize * density * density, packColor(background));
                for (int row = 0; row < rasterSize; ++row) {
                    for (int column = 0; column < rasterSize; ++column) {
                        int x = originX + column;
                        int z = originZ + row;
                        auto surface = surfaceAt(x, z);
                        if (!surface) continue;

                        auto heightAbove = [&](int sampleX, int sampleZ) {
                            auto neighbor = surfaceAt(sampleX, sampleZ);
                            return neighbor ? neighbor->height - surface->height : 0;
                        };
                        int north = heightAbove(x, z - 1);
                        int west = heightAbove(x - 1, z);
                        int slope = std::clamp(north, -2, 2) + std::clamp(west, -2, 2);
                        float occlusion = static_cast<float>(std::max(north, west));

                        for (int distance = 1; distance <= 3; ++distance) {
                            float obstruction = heightAbove(x - distance, z - distance) - 0.85f * (distance - 1);
                            occlusion = std::max(occlusion, obstruction);
                        }
                        float elevation = surface->height - 64.f;
                        float elevationTone = 0.78f + 0.18f * elevation / (80.f + std::abs(elevation));
                        float shade = std::clamp(
                            elevationTone - 0.027f * slope - 0.045f * std::clamp(occlusion, 0.f, 4.f), 0.45f, 0.98f);
                        paintTile(raster, column, row, *surface, static_cast<uint8_t>(std::lround(shade * 63.f)));
                        raster.hasTerrain = true;
                    }
                }
            }
        }
    }
    if (!validWorld || !raster.hasTerrain) {
        dc.fillRectangle(bounds, background);
        dc.drawText(viewport, LocalizeString::get("client.hudmodule.minimap.waiting").value(), d2d::Colors::WHITE,
                    Renderer::FontSelection::PrimaryRegular, 12.f, DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (!validWorld) return;
    } else if (smoothPan) {
        auto& d2d = static_cast<D2DUtil&>(dc);
        d2d.ctx->PushAxisAlignedClip(d2d.getRect(viewport), D2D1_ANTIALIAS_MODE_ALIASED);
        drawTerrain(dc, terrainBounds, raster);
        d2d.ctx->PopAxisAlignedClip();
    } else {
        drawTerrain(dc, terrainBounds, raster);
    }
    if (!expanded) dc.drawRectangle(bounds, background, 2.f);
    float inset = std::max(5.f, arrowSize * 0.75f);
    d2d::Rect markerBounds { viewport.left + inset, viewport.top + inset, viewport.right - inset,
                             viewport.bottom - inset };
    auto toScreen = [&](Vec2 point) {
        return Vec2 { terrainBounds.left + (point.x - raster.x) * cellSize,
                      terrainBounds.top + (point.y - raster.z) * cellSize };
    };
    for (auto const& entry : customMarkers) {
        auto point = toScreen(entry.point);
        if (!markerBounds.contains(point)) continue;
        auto color = d2d::Color::RGB(255, 195, 74);
        dc.fillRectangle({ point.x - 4.f, point.y - 4.f, point.x + 4.f, point.y + 4.f }, background);
        dc.fillRectangle({ point.x - 3.f, point.y - 3.f, point.x + 3.f, point.y + 3.f }, color);
        if (expanded && !entry.label.empty()) {
            dc.drawText({ viewport.left, point.y + 5.f, std::min(viewport.right, point.x + 55.f), point.y + 20.f },
                        entry.label, color, Renderer::FontSelection::PrimaryRegular, 12.f,
                        DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        }
    }
    for (auto const& other : otherPlayers) {
        auto point = toScreen(other.point);
        if (markerBounds.contains(point)) drawPlayerArrow(dc, point, arrowSize, other.yaw, false);
    }
    if (markerBounds.contains(marker)) {
        drawPlayerArrow(dc, marker, arrowSize, yaw, true);
    }

    constexpr float labelHalf = 5.f;
    constexpr float edge = labelHalf + 1.f;
    auto center = viewport.center();
    auto drawCardinal = [&](Vec2 position, std::wstring const& label) {
        d2d::Rect box { position.x - labelHalf, position.y - labelHalf, position.x + labelHalf,
                        position.y + labelHalf };
        dc.drawText(box, label, d2d::Colors::WHITE.asAlpha(0.58f), Renderer::FontSelection::PrimaryRegular, 8.f,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };
    drawCardinal({ center.x, viewport.top + edge }, L"N");
    drawCardinal({ viewport.right - edge, center.y }, L"E");
    drawCardinal({ center.x, viewport.bottom - edge }, L"S");
    drawCardinal({ viewport.left + edge, center.y }, L"W");
}
