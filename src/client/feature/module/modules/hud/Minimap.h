#pragma once
#include "../../HUDModule.h"
#include "MinimapTextures.h"
#include <array>
#include <deque>
#include <mutex>
#include <unordered_map>

class Minimap : public HUDModule {
public:
    Minimap();
    void onDisable() override;
    void afterLoadConfig() override;
    void render(DrawUtil& dc, bool isDefault, bool inEditor) override;
    void renderMap(DrawUtil& dc, d2d::Rect const& bounds, d2d::Rect const& viewport, int visibleBlocks, Vec2 offset);
    std::wstring describeMapTile(Vec2 normalizedPoint, int visibleBlocks, Vec2 offset);
    bool setMarker(std::wstring id, Vec2 point, std::wstring label);
    bool removeMarker(std::wstring const& id);

    static constexpr int surveyedBlocks = 192;
    static constexpr int maxViewBlocks = 384;

private:
    static constexpr int gridSize = surveyedBlocks;
    static constexpr int priorityCells = 48;
    static constexpr float minTerrainScale = 0.67f;
    static constexpr float maxTerrainScale = 8.f;

    struct Surface {
        d2d::Color color;
        int height;
        uint32_t material;
        uint8_t opacity = 255;
        uint32_t backing = 0;
    };

    using Chunk = std::array<std::optional<Surface>, 16 * 16>;

    struct PlayerPin {
        Vec2 point;
        float yaw;
    };

    struct Marker {
        std::wstring id;
        Vec2 point;
        std::wstring label;
        SDK::BlockSource const* region;
        SDK::LocalPlayer const* player;
    };

    struct Raster {
        std::vector<uint32_t> pixels;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
        ID2D1DeviceContext* context = nullptr;
        uint64_t revision = 0;
        int x = 0;
        int z = 0;
        int size = 0;
        int density = 1;
        uint64_t textureRevision = 0;
        bool hasTerrain = false;
        bool upload = true;
        std::chrono::steady_clock::time_point refreshed {};
    };

    static uint64_t chunkKey(int x, int z);
    static int columnIndex(int x, int z);
    std::optional<Surface> sampleColumn(SDK::BlockSource& region, int x, int y, int z, int hint, int& remainingReads,
                                        std::optional<int> nativeStartY);
    Surface const* surfaceAt(int x, int z) const;
    void storeSurface(int x, int z, Surface const& surface);
    void clearTerrain();
    void updatePlayerPins(SDK::Level& world, SDK::LocalPlayer& local);
    void drawPlayerArrow(DrawUtil& dc, Vec2 point, float size, float yaw, bool local);
    void onTick(Event& event);
    void onMapKey(Event& event);
    void onRendererCleanup(Event& event);
    void renderMap(DrawUtil& dc, d2d::Rect const& bounds, d2d::Rect const& viewport, int size, Vec2 offset,
                   Raster& raster);
    static void drawTerrain(DrawUtil& dc, d2d::Rect const& bounds, Raster& raster);
    void loadPendingTextures();
    void paintTile(Raster& raster, int column, int row, Surface const& surface, uint8_t elevationShade);

    std::mutex mapMutex;
    std::mutex rasterMutex;
    Raster hudRaster;
    Raster worldRaster;
    struct TerrainTexture {
        std::optional<MinimapTextures::Tile> tile;
        bool tinted = false;
        float coverage = 1.f;
        std::array<float, 3> mean {};
        std::unordered_map<uint64_t, MinimapTextures::Tile> shadedTiles;
    };
    MinimapTextures blockTextures;
    std::unordered_map<uint32_t, std::string> materialNames;
    std::unordered_map<uint32_t, TerrainTexture> terrainTextures;
    std::deque<std::pair<uint32_t, std::string>> pendingTextures;
    uint64_t textureRevision = 0;
    std::optional<MinimapTextures::PlayerArrows> playerArrows;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> playerArrowBitmap;
    bool triedPlayerArrows = false;
    std::vector<PlayerPin> playerPins;
    float localYaw = 0.f;
    unsigned playerTicks = 0;
    std::vector<Marker> markers;
    std::unordered_map<uint64_t, Chunk> chunks;
    std::deque<uint64_t> chunkOrder;
    uint64_t terrainRevision = 0;
    Vec2 position {};
    int sampleY = 0;
    bool ready = false;
    SDK::Level const* level = nullptr;
    SDK::BlockSource const* region = nullptr;
    SDK::LocalPlayer const* player = nullptr;
    int nextColumn = 0;
    int nextHudColumn = 0;
    ValueType mapKey = KeyValue('N');
    ValueType terrainScale = FloatValue(2.5f);
};
