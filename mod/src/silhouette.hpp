#pragma once

// The exact outline of one of GD's own icons, traced pixel by pixel, so a "Gamemode" photo can be
// cut to the shape of the icon you have equipped.

#include "image.hpp"
#include <memory>

namespace skins {
    struct Silhouette {
        Mask mask;  // ICON_SIZE wide
        // Side of the square the mask covers, in the units of the icon's own sprite (the main layer,
        // or the whole robot / spider), centred on the middle of that sprite.
        float side = 0.f;
    };

    // Draws icon `id` of this gamemode off screen and traces it. nullptr if that didn't work.
    // Each icon is traced once and remembered.
    std::shared_ptr<Silhouette const> iconSilhouette(IconType mode, int id);
}
