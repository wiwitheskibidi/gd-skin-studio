#pragma once

// The phone build uses Geode v5 (GD 2.2081) and the PC build Geode v6 (GD 2.2091).
// The difference this mod runs into is file paths: Geode v6 swapped std::filesystem for asp::fs.

#include <Geode/Geode.hpp>

#if defined(GEODE_COMP_GD_VERSION) && GEODE_COMP_GD_VERSION >= 22090
#define SKINS_GEODE_V6 1
#include <asp/fs.hpp>
#else
#include <filesystem>
#endif

namespace skins {
#ifdef SKINS_GEODE_V6
    using Path = asp::fs::Path;
#else
    using Path = std::filesystem::path;
#endif
}
