#pragma once
#include "../Screen.h"

class WorldMapScreen : public Screen {
public:
    WorldMapScreen();
    std::string getName() override { return "WorldMap"; }
    void onEnable(bool) override;

private:
    void onRender(Event& event);
    void onClick(Event& event);
    void clampOffset();

    d2d::Rect closeButton {};
    d2d::Rect mapBounds {};
    d2d::Rect mapViewport {};
    Vec2 offset {};
    Vec2 previousCursor {};
    int visibleBlocks = 128;
    bool dragging = false;
    bool inspectingTile = false;
};
