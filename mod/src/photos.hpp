#pragma once

// Saved photo icons (PNG files in the mod's save folder) and which gamemode uses which.

#include "image.hpp"
#include "silhouette.hpp"
#include <string>
#include <vector>

class SimplePlayer;

namespace skins {
    // Gamemodes a photo can stand in for.
    std::vector<IconType> const& photoModes();
    char const* modeName(IconType mode);
    // Sprite frame GD shows on the main layer of an icon, e.g. "player_12_001.png".
    // Robots and spiders are built from many parts, so theirs is only the first part.
    std::string mainFrameName(IconType mode, int id);
    // Shape a "Gamemode" photo takes when it shows as this gamemode.
    Shape shapeForMode(IconType mode);
    // The shape actually drawn for `shape` on this gamemode (when there's no icon outline to use).
    Shape resolveShape(Shape shape, IconType mode);
    // Whether photos of this shape are cut to an icon's outline when shown (they're saved uncut).
    bool tracesIcon(Shape shape);
    // The icon of this gamemode whose outline a photo of this shape takes, or 0 for none.
    int outlineIcon(Shape shape, IconType mode);
    // The cut-out for an Any icon or Drawn photo (the icon picked, or the shape you drew), or null
    // for the plain shapes, or a Drawn photo before you've drawn anything.
    std::shared_ptr<Mask const> shapeMask(IconEdit const& edit);

    // The shape you drew last (kept in the save folder), or null.
    std::shared_ptr<Mask const> drawnShape();
    // Keeps `cover` (ICON_SIZE×ICON_SIZE, top row first) as the shape you drew.
    void setDrawnShape(std::vector<float> cover);

    Path photoDir();
    // File names (without .png) of saved photo icons, newest first.
    std::vector<std::string> listPhotos();
    // Crops `source` as `edit` says and saves it. A Gamemode or Base icon photo is saved as a plain
    // square and gets its shape when it's shown; any other shape (an icon you picked or a shape you
    // drew included) is saved already cut out.
    geode::Result<std::string> addPhoto(Pixels const& source, IconEdit const& edit, std::string const& name);
    void deletePhoto(std::string const& id);

    std::string assignedPhoto(IconType mode);
    void assignPhoto(IconType mode, std::string const& id);
    // Photo to draw for this gamemode right now, or "" for the normal icon.
    std::string activePhoto(IconType mode);

    struct PhotoArt {
        cocos2d::CCTexture2D* texture = nullptr;
        // When the photo is cut to the exact outline of an icon: how big to draw it, in that icon
        // sprite's own units (see skins::Silhouette). 0 = as big as the sprite (robots and
        // spiders: as big as the cube).
        float side = 0.f;
        // The icon the photo was cut to, if it was.
        std::shared_ptr<Silhouette const> outline;
        // Robots and spiders: the photo cut along each of the icon's parts, as outline->parts lists
        // them (null for a part with nothing to show), so the pieces can move with the legs.
        std::vector<cocos2d::CCTexture2D*> pieces;
    };

    // The photo as it looks on icon `iconId` of this gamemode (0 = the one you have equipped).
    // A Gamemode-shaped photo is cut to that icon's exact outline.
    PhotoArt photoArt(std::string const& id, IconType mode, int iconId = 0);
    cocos2d::CCTexture2D* photoTexture(std::string const& id, IconType mode);

    // Writes the mod's saved choices to disk right away, so they survive the app being closed
    // before GD gets to save.
    void saveNow();

    // The icon kit preview is the only SimplePlayer that shows photos (others show other players).
    void showPhotosOn(SimplePlayer* player);
    void refreshPhoto(SimplePlayer* player);
}
