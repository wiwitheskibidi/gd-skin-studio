#pragma once

// The exact outline of one of GD's own icons, traced pixel by pixel, so a "Gamemode" photo can be
// cut to the shape of the icon you have equipped. Robots and spiders are traced part by part too,
// so their photo can be cut into pieces that move with GD's own animation.

#include "image.hpp"
#include <memory>
#include <vector>

namespace skins {
    // One animated part of a robot or spider, in the pose it was traced in.
    struct PartShape {
        Mask mask;  // the part on its own, on the same square as the whole outline; empty if it drew nothing
        // From the robot's own units to the part's picture (with GD's sprite flips undone).
        cocos2d::CCAffineTransform toPart = cocos2d::CCAffineTransformMakeIdentity();
        int tag = 0;
    };

    struct Silhouette {
        Mask mask;  // ICON_SIZE wide
        // Side of the square the mask covers, in the units of the icon's own sprite (the main layer,
        // or the whole robot / spider), centred on `centre`, the middle of that sprite.
        float side = 0.f;
        cocos2d::CCPoint centre;
        // The icon on its own, centred and as big as it fits: for using its outline as a shape.
        Mask tight;
        // Robots and spiders: each part, in the order GD lists them, and which of them is the head.
        std::vector<PartShape> parts;
        int head = -1;
    };

    // Draws icon `id` of this gamemode off screen and traces it. nullptr if that didn't work.
    // Each icon is traced once and remembered.
    std::shared_ptr<Silhouette const> iconSilhouette(IconType mode, int id);

    // The parts GD animates a robot or spider with, in the order it lists them.
    std::vector<cocos2d::CCSprite*> robotParts(GJRobotSprite* robot);
    // Where a sprite's picture sits in the sprite's own units: mirrored when GD has flipped it.
    cocos2d::CCAffineTransform spriteFlip(cocos2d::CCSprite* sprite);
}
