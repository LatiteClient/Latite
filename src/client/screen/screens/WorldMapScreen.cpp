#include "pch.h"
#include "WorldMapScreen.h"

#include "client/event/events/ClickEvent.h"
#include "client/event/events/RenderOverlayEvent.h"
#include "client/feature/module/modules/hud/Minimap.h"
#include "client/screen/ScreenManager.h"

namespace {
    void drawMapButton(D2DUtil& dc, d2d::Rect bounds, std::wstring const& label, float fontSize, bool hovered) {
        dc.fillRectangle(bounds, d2d::Color::RGB(17, 17, 17));
        dc.fillRectangle({ bounds.left + 2.f, bounds.top + 2.f, bounds.right - 2.f, bounds.bottom - 2.f },
                         hovered ? d2d::Color::RGB(105, 121, 82) : d2d::Color::RGB(104, 104, 104));
        dc.fillRectangle({ bounds.left + 2.f, bounds.top + 2.f, bounds.right - 2.f, bounds.top + 4.f },
                         d2d::Color::RGB(169, 169, 169));
        dc.fillRectangle({ bounds.left + 2.f, bounds.bottom - 4.f, bounds.right - 2.f, bounds.bottom - 2.f },
                         d2d::Color::RGB(55, 55, 55));
        dc.drawText(bounds, label, d2d::Colors::WHITE, Renderer::FontSelection::PrimaryRegular, fontSize,
                    DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

WorldMapScreen::WorldMapScreen() {
    Eventing::get().listen<RenderOverlayEvent>(this, (EventListenerFunc)&WorldMapScreen::onRender, 1);
    Eventing::get().listen<ClickEvent>(this, (EventListenerFunc)&WorldMapScreen::onClick, 4);
}

void WorldMapScreen::onEnable(bool) {
    offset = {};
    visibleBlocks = 128;
    dragging = false;
    inspectingTile = false;
    closeButton = {};
    mapBounds = {};
    mapViewport = {};
    resetInputState();
}

void WorldMapScreen::clampOffset() {
    constexpr float maxOffset = 60'000'000.f;
    offset.x = std::clamp(offset.x, -maxOffset, maxOffset);
    offset.y = std::clamp(offset.y, -maxOffset, maxOffset);
}

void WorldMapScreen::onRender(Event&) {
    auto module = std::static_pointer_cast<Minimap>(Latite::getModuleManager().find("Minimap"));
    if (!module || !module->isEnabled()) return;

    D2DUtil dc;
    auto screen = Latite::getRenderer().getScreenSize();
    if (screen.width <= 68.f || screen.height <= 68.f) return;
    constexpr float headerHeight = 38.f;
    constexpr float footerHeight = 26.f;
    float side = std::max(screen.width, screen.height);
    float left = (screen.width - side) / 2.f;
    float top = (screen.height - side) / 2.f;
    mapBounds = { left, top, left + side, top + side };
    mapViewport = { 0.f, headerHeight, screen.width, screen.height - footerHeight };
    auto client = SDK::ClientInstance::get();
    auto cursorPos = client ? client->cursorPos : Vec2 {};
    if (dragging && mouseButtons[0] && client) {
        float blocksPerPixel = visibleBlocks / side;
        auto delta = previousCursor - cursorPos;
        offset = offset + Vec2 { delta.x * blocksPerPixel, delta.y * blocksPerPixel };
        previousCursor = cursorPos;
        clampOffset();
    } else {
        dragging = false;
    }
    module->renderMap(dc, mapBounds, mapViewport, visibleBlocks, offset);
    auto panel = d2d::Color::RGB(44, 44, 44);
    auto edge = d2d::Color::RGB(88, 88, 88);
    dc.fillRectangle({ 0.f, 0.f, screen.width, headerHeight }, panel);
    dc.fillRectangle({ 0.f, headerHeight - 2.f, screen.width, headerHeight }, edge);
    dc.fillRectangle({ 0.f, mapViewport.bottom, screen.width, screen.height }, panel);
    dc.fillRectangle({ 0.f, mapViewport.bottom, screen.width, mapViewport.bottom + 2.f }, edge);

    closeButton = { screen.width - 36.f, 5.f, screen.width - 8.f, headerHeight - 5.f };
    dc.drawText({ 12.f, 0.f, closeButton.left - 8.f, headerHeight - 2.f },
                LocalizeString::get("client.hudmodule.minimap.worldMap").value(), d2d::Colors::WHITE,
                Renderer::FontSelection::PrimaryRegular, 19.f, DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    drawMapButton(dc, closeButton, L"\u00D7", 20.f, closeButton.contains(cursorPos));
    std::wstring tile;
    if (inspectingTile && mapViewport.contains(cursorPos)) {
        tile = module->describeMapTile({ (cursorPos.x - mapBounds.left) / side,
                                         (cursorPos.y - mapBounds.top) / side }, visibleBlocks, offset);
    }
    dc.drawText({ 8.f, mapViewport.bottom + 2.f, screen.width - 8.f, screen.height },
                tile.empty() ? LocalizeString::get("client.hudmodule.minimap.mapControls").value() : tile, d2d::Colors::WHITE,
                Renderer::FontSelection::PrimaryRegular, 13.f, DWRITE_TEXT_ALIGNMENT_CENTER,
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void WorldMapScreen::onClick(Event& event) {
    auto& click = static_cast<ClickEvent&>(event);
    auto client = SDK::ClientInstance::get();
    if (!client || click.getClickType() == ClickEvent::ClickType::None) return;
    click.setCancelled(true);
    auto cursor = client->cursorPos;
    if (click.getClickType() == ClickEvent::ClickType::Left) {
        mouseButtons[0] = click.isDown();
        if (mouseButtons[0] && closeButton.contains(cursor)) {
            Latite::getScreenManager().exitCurrentScreen();
            return;
        }
        dragging = mouseButtons[0] && mapViewport.contains(cursor);
        previousCursor = cursor;
    } else if (click.getClickType() == ClickEvent::ClickType::Middle) {
        inspectingTile = click.isDown();
    } else if (click.getClickType() == ClickEvent::ClickType::Right && click.isDown() && mapViewport.contains(cursor)) {
        offset = {};
        dragging = false;
    } else if (click.getClickType() == ClickEvent::ClickType::Wheel && mapViewport.contains(cursor)) {
        int oldSize = visibleBlocks;
        visibleBlocks = std::clamp(visibleBlocks + (click.getWheelDelta() > 0 ? -16 : 16), 32, Minimap::maxViewBlocks);
        float change = static_cast<float>(oldSize - visibleBlocks);
        auto center = mapBounds.center();
        offset = offset + Vec2 { (cursor.x - center.x) * change / mapBounds.getWidth(),
                                (cursor.y - center.y) * change / mapBounds.getHeight() };
        clampOffset();
    }
}
