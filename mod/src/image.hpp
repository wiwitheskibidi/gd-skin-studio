#pragma once

// Turning a photo into a square icon: decode, crop/zoom/rotate, mask, outline, save as PNG.

#include "compat.hpp"
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace skins {
    // RGBA, straight alpha, top row first.
    struct Pixels {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> rgba;
    };

    enum class Shape {
        // Not a shape of its own: the photo takes the exact outline of your equipped icon of
        // whatever gamemode it's showing as, so you can tell a wave from a ship at a glance.
        Gamemode,
        // Like Gamemode, but the outline of each gamemode's first (default) icon.
        BaseIcon,
        // The exact outline of any icon in the game, picked in the editor (IconEdit::iconMode/iconId).
        AnyIcon,
        // A shape you drew yourself (see skins::drawnShape).
        Drawn,
        Rounded,
        Square,
        Circle,
        Arrow,    // wave
        Ship,
        Ufo,
        Diamond,  // swing
        Capsule,  // jetpack
        Robot,
        Spider,
        Hexagon,
        Star,
        Heart,
    };

    // Every shape, in the order the editor offers them.
    std::vector<Shape> const& shapeChoices();
    char const* shapeName(Shape shape);
    // Shape with this name (as shapeName gives it), or nullopt.
    std::optional<Shape> shapeFromName(std::string_view name);

    struct IconEdit {
        int rotation = 0;   // quarter turns clockwise
        bool flip = false;  // mirror left/right
        float zoom = 1.f;   // 1 = the largest square that fits the photo
        float panX = 0.f;   // -1..1, left to right across the room left by zooming
        float panY = 0.f;   // -1..1, bottom to top
        Shape shape = Shape::Gamemode;  // renderIcon draws Gamemode as Rounded
        bool outline = true;
        // the icon an AnyIcon photo is cut to
        IconType iconMode = IconType::Cube;
        int iconId = 1;
    };

    // Size of a saved icon in pixels (GD's high-quality icons are about this big).
    constexpr int ICON_SIZE = 128;

    // A cut-out traced from a picture, size×size: how much of each pixel is inside it (0..1), and
    // how deep inside each pixel is (pixels to the nearest outside one), for drawing the outline.
    struct Mask {
        int size = 0;
        std::vector<float> cover;
        std::vector<float> depth;
    };

    // Traces the alpha of the square `side` pixels wide centred on (cx, cy) in `img`, scaled to
    // size×size. Anything past the edges of `img` counts as outside.
    Mask maskFromAlpha(Pixels const& img, float cx, float cy, float side, int size = ICON_SIZE);
    // A mask from how much of each pixel is inside (size×size, top row first), depth worked out.
    Mask maskFromCover(std::vector<float> cover, int size = ICON_SIZE);

    // Reads a PNG, JPEG, BMP or GIF and shrinks it to at most `maxSide` pixels on its long side.
    geode::Result<Pixels> decodeImage(Path const& path, int maxSide = 768);
    // Crops the photo as `edit` says and cuts it to `edit.shape`, or to `mask` when one is given.
    Pixels renderIcon(Pixels const& src, IconEdit const& edit, int size = ICON_SIZE, Mask const* mask = nullptr);
    geode::Result<> savePng(Pixels const& img, Path const& path);

    // A texture built from our own pixels. On Android the engine rebuilds textures from this
    // pixel pointer after the GL context is lost, so the pixels live exactly as long as the texture.
    class PixelTexture : public cocos2d::CCTexture2D {
        std::vector<uint8_t> m_pixels;

    public:
        static PixelTexture* create(Pixels px);
    };
}
