// ViewOverlay.hpp
// The four on-screen view buttons: Top, Front, Side and Perspective.
//
// ViewOverlay only decides where the buttons are and which view a click picks; it does not draw
// pixels itself. NavigationDemoGL.cpp supplies an OverlayCanvas (GlCanvas) that draws with
// OpenGL, calls draw() every frame, and calls handleClick() on a mouse click. Keys 1-4 / F1-F4
// press the same buttons through NavigationController. Keeping this free of OpenGL lets the
// headless tests check the layout and the click handling.
//
// Spec, View Buttons: the screen shows four separate buttons (Top, Front, Side, Perspective)
// that can be pressed with keyboard keys (the mouse also works here).
//
#pragma once

#include "sanctum/NavigationController.hpp"

#include <array>
#include <optional>
#include <string_view>

namespace sanctum {

// A screen rectangle (used for the button areas).
struct Rect {
    // Positions and sizes are logical window pixels, with (0,0) at top-left.
    float x{};
    float y{};
    float width{};
    float height{};
};

// An RGBA colour for the overlay.
struct Color {
    // Renderer-independent normalized color channels (each usually between 0 and 1).
    float red{};
    float green{};
    float blue{};
    float alpha{1.0F};
};

// One button: which view it activates, its text, and where it is on screen.
struct ViewButton {
    ViewMode view{};
    std::string_view label;
    Rect bounds;
};

// Rendering adapter: navigation chooses the layout; the application supplies drawing.
class OverlayCanvas {
public:
    virtual ~OverlayCanvas() = default;
    // Paint a button background and draw its label using the requested color.
    virtual void fillRect(Rect bounds, Color color) = 0;
    // Draws text with its top-left corner at (x, y).
    virtual void drawText(std::string_view text, float x, float y, Color color) = 0;
    // Lets the overlay center a label without making assumptions about font metrics.
    [[nodiscard]] virtual float measureText(std::string_view text) const = 0;
};

// Stateless: every call recomputes the layout from the current window width.
class ViewOverlay {
public:
    // Compute a shared set of rectangles used by both rendering and hit-testing.
    [[nodiscard]] std::array<ViewButton, 4> buttons(float windowWidth) const;

    // Draws four labeled controls; the active view is visually highlighted.
    void draw(OverlayCanvas& canvas, float windowWidth, ViewMode activeView) const;

    // Returns a view only when a click falls inside one of the four button rectangles.
    [[nodiscard]] std::optional<ViewMode> viewAt(float x, float y,
                                                 float windowWidth) const;

    // Hit-tests a click and activates the matching view, including the Perspective toggle.
    [[nodiscard]] bool handleClick(NavigationController& navigation,
                                   float x, float y, float windowWidth) const;
};

} // namespace sanctum
