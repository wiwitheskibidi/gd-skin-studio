#include "photos.hpp"
#include "silhouette.hpp"

#include <Geode/utils/file.hpp>
#include <algorithm>
#include <cctype>
#include <unordered_map>

using namespace geode::prelude;

namespace skins {
    namespace {
        struct ModeInfo {
            IconType type;
            char const* name;
            char const* key;
            char const* frame;
            Shape shape;  // what a Gamemode-shaped photo looks like as this gamemode
        };

        constexpr ModeInfo MODES[] = {
            {IconType::Cube, "Cube", "cube", "player_{:02}_001.png", Shape::Rounded},
            {IconType::Ship, "Ship", "ship", "ship_{:02}_001.png", Shape::Ship},
            {IconType::Ball, "Ball", "ball", "player_ball_{:02}_001.png", Shape::Circle},
            {IconType::Ufo, "UFO", "ufo", "bird_{:02}_001.png", Shape::Ufo},
            {IconType::Wave, "Wave", "wave", "dart_{:02}_001.png", Shape::Arrow},
            {IconType::Robot, "Robot", "robot", "robot_{:02}_01_001.png", Shape::Robot},
            {IconType::Spider, "Spider", "spider", "spider_{:02}_01_001.png", Shape::Spider},
            {IconType::Swing, "Swing", "swing", "swing_{:02}_001.png", Shape::Diamond},
            {IconType::Jetpack, "Jetpack", "jetpack", "jetpack_{:02}_001.png", Shape::Capsule},
        };

        ModeInfo const* infoFor(IconType type) {
            for (auto& mode : MODES) {
                if (mode.type == type) return &mode;
            }
            return nullptr;
        }

        std::string savedKey(ModeInfo const& mode) {
            return fmt::format("photo-{}", mode.key);
        }

        // How a photo was saved. Photos from before shapes were remembered have no entry and
        // are shown as saved.
        std::string shapeKey(std::string const& id) {
            return fmt::format("shape-{}", id);
        }

        std::string outlineKey(std::string const& id) {
            return fmt::format("outline-{}", id);
        }

        struct LoadedPhoto {
            Ref<CCTexture2D> texture;
            float side = 0.f;
            std::shared_ptr<Silhouette const> outline;
            std::vector<Ref<CCTexture2D>> pieces;

            PhotoArt art() const {
                PhotoArt out{texture.data(), side, outline, {}};
                for (auto& piece : pieces) out.pieces.push_back(piece.data());
                return out;
            }
        };

        // Loaded photos, by photo (and gamemode and icon, for Gamemode photos); a null texture
        // means the file couldn't be read.
        std::unordered_map<std::string, LoadedPhoto> g_textures;

        void forgetTextures(std::string const& id) {
            std::erase_if(g_textures, [&](auto const& entry) {
                return entry.first == id || entry.first.starts_with(id + "|");
            });
        }
    }

    Shape shapeForMode(IconType mode) {
        auto info = infoFor(mode);
        return info ? info->shape : Shape::Rounded;
    }

    Shape resolveShape(Shape shape, IconType mode) {
        return tracesIcon(shape) ? shapeForMode(mode) : shape;
    }

    bool tracesIcon(Shape shape) {
        return shape == Shape::Gamemode || shape == Shape::BaseIcon;
    }

    int outlineIcon(Shape shape, IconType mode) {
        switch (shape) {
            case Shape::Gamemode: return GameManager::sharedState()->activeIconForType(mode);
            case Shape::BaseIcon: return 1;
            default: return 0;
        }
    }

    std::shared_ptr<Mask const> shapeMask(IconEdit const& edit) {
        switch (edit.shape) {
            case Shape::AnyIcon: {
                auto outline = iconSilhouette(edit.iconMode, edit.iconId);
                if (!outline || outline->tight.size != ICON_SIZE) return nullptr;
                return std::shared_ptr<Mask const>(outline, &outline->tight);
            }
            case Shape::Drawn: return drawnShape();
            default: return nullptr;
        }
    }

    namespace {
        Path drawnShapePath() {
            return Mod::get()->getSaveDir() / "drawn-shape.png";
        }

        std::shared_ptr<Mask const> g_drawn;
        bool g_drawnLoaded = false;
    }

    std::shared_ptr<Mask const> drawnShape() {
        if (!g_drawnLoaded) {
            g_drawnLoaded = true;
            auto img = decodeImage(drawnShapePath(), ICON_SIZE);
            if (img.isOk()) {
                auto px = std::move(img).unwrap();
                if (px.width == ICON_SIZE && px.height == ICON_SIZE) {
                    std::vector<float> cover(size_t(ICON_SIZE) * ICON_SIZE);
                    for (size_t i = 0; i < cover.size(); ++i) cover[i] = px.rgba[i * 4 + 3] / 255.f;
                    g_drawn = std::make_shared<Mask const>(maskFromCover(std::move(cover)));
                }
            }
        }
        return g_drawn;
    }

    void setDrawnShape(std::vector<float> cover) {
        if (cover.size() != size_t(ICON_SIZE) * ICON_SIZE) return;
        g_drawnLoaded = true;
        // white, with the shape in the alpha
        Pixels img{ICON_SIZE, ICON_SIZE, std::vector<uint8_t>(cover.size() * 4, 255)};
        for (size_t i = 0; i < cover.size(); ++i) {
            img.rgba[i * 4 + 3] = uint8_t(std::clamp(cover[i], 0.f, 1.f) * 255.f + 0.5f);
        }
        if (auto saved = savePng(img, drawnShapePath()); saved.isErr()) {
            log::warn("Couldn't keep the shape you drew: {}", saved.unwrapErr());
        }
        g_drawn = std::make_shared<Mask const>(maskFromCover(std::move(cover)));
    }

    std::vector<IconType> const& photoModes() {
        static std::vector<IconType> const modes = [] {
            std::vector<IconType> out;
            for (auto& mode : MODES) out.push_back(mode.type);
            return out;
        }();
        return modes;
    }

    char const* modeName(IconType mode) {
        auto info = infoFor(mode);
        return info ? info->name : "?";
    }

    std::string mainFrameName(IconType mode, int id) {
        auto info = infoFor(mode);
        return info ? fmt::format(fmt::runtime(info->frame), id) : std::string();
    }

#ifdef SKINS_GEODE_V6
    Path photoDir() {
        auto dir = Mod::get()->getSaveDir() / "photo-icons";
        (void)asp::fs::createDirAll(dir);
        return dir;
    }

    namespace {
        bool fileExists(Path const& path) {
            return asp::fs::exists(path);
        }

        void removeFile(Path const& path) {
            (void)asp::fs::removeFile(path);
        }
    }

    std::vector<std::string> listPhotos() {
        std::vector<std::pair<asp::SystemTime, std::string>> found;
        auto entries = file::readDirectory(photoDir());
        if (entries.isOk()) {
            for (auto& path : std::move(entries).unwrap()) {
                if (path.extension().value_or("") != "png") continue;
                auto meta = asp::fs::metadata(path);
                if (meta.isErr()) continue;
                auto info = std::move(meta).unwrap();
                if (!info.isFile()) continue;
                found.emplace_back(info.modifiedAt.value_or(asp::SystemTime{}), std::string(path.stem().value_or("")));
            }
        }
#else
    Path photoDir() {
        auto dir = Mod::get()->getSaveDir() / "photo-icons";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return dir;
    }

    namespace {
        bool fileExists(Path const& path) {
            std::error_code ec;
            return std::filesystem::exists(path, ec);
        }

        void removeFile(Path const& path) {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    }

    std::vector<std::string> listPhotos() {
        std::vector<std::pair<std::filesystem::file_time_type, std::string>> found;
        std::error_code ec;
        for (auto const& entry : std::filesystem::directory_iterator(photoDir(), ec)) {
            if (!entry.is_regular_file(ec) || entry.path().extension() != ".png") continue;
            found.emplace_back(entry.last_write_time(ec), entry.path().stem().string());
        }
#endif
        std::sort(found.begin(), found.end(), [](auto const& a, auto const& b) { return a.first > b.first; });

        std::vector<std::string> ids;
        for (auto& [time, id] : found) ids.push_back(std::move(id));
        return ids;
    }

    Result<std::string> addPhoto(Pixels const& source, IconEdit const& edit, std::string const& name) {
        // keep file names simple so they work on every platform
        std::string clean;
        for (char c : name) {
            if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') clean += c;
        }
        while (!clean.empty() && clean.back() == ' ') clean.pop_back();
        while (!clean.empty() && clean.front() == ' ') clean.erase(clean.begin());
        if (clean.size() > 24) clean.resize(24);
        if (clean.empty()) clean = "Photo";

        auto dir = photoDir();
        std::string id = clean;
        for (int i = 2; fileExists(dir / (id + ".png")); ++i) {
            id = fmt::format("{} {}", clean, i);
        }

        // a photo cut to an icon's outline is kept square and unoutlined; its shape and outline go on when shown
        auto cut = edit;
        if (tracesIcon(edit.shape)) {
            cut.shape = Shape::Square;
            cut.outline = false;
        }
        auto mask = shapeMask(edit);
        auto saved = savePng(renderIcon(source, cut, ICON_SIZE, mask.get()), dir / (id + ".png"));
        if (saved.isErr()) return Err(saved.unwrapErr());
        Mod::get()->setSavedValue<std::string>(shapeKey(id), shapeName(edit.shape));
        Mod::get()->setSavedValue<bool>(outlineKey(id), edit.outline);
        forgetTextures(id);
        return Ok(id);
    }

    void deletePhoto(std::string const& id) {
        removeFile(photoDir() / (id + ".png"));
        forgetTextures(id);
        Mod::get()->setSavedValue<std::string>(shapeKey(id), "");
        for (auto& mode : MODES) {
            if (assignedPhoto(mode.type) == id) assignPhoto(mode.type, "");
        }
    }

    std::string assignedPhoto(IconType mode) {
        auto info = infoFor(mode);
        if (!info) return "";
        return Mod::get()->getSavedValue<std::string>(savedKey(*info), "");
    }

    void assignPhoto(IconType mode, std::string const& id) {
        auto info = infoFor(mode);
        if (!info) return;
        Mod::get()->setSavedValue<std::string>(savedKey(*info), id);
        saveNow();
    }

    void saveNow() {
        if (auto saved = Mod::get()->saveData(); saved.isErr()) {
            log::warn("Couldn't save Skin Studio choices: {}", saved.unwrapErr());
        }
    }

    std::string activePhoto(IconType mode) {
        if (!Mod::get()->getSettingValue<bool>("show-photos")) return "";
        return assignedPhoto(mode);
    }

    PhotoArt photoArt(std::string const& id, IconType mode, int iconId) {
        if (id.empty()) return {};
        auto savedShape = shapeFromName(Mod::get()->getSavedValue<std::string>(shapeKey(id), ""));
        bool byMode = savedShape && tracesIcon(*savedShape);

        // A Gamemode photo takes the exact outline of the icon showing, a Base icon photo that of the
        // gamemode's first icon; either falls back to the gamemode's plain shape if the icon couldn't
        // be traced. Photo names can't contain "|" (see addPhoto).
        std::shared_ptr<Silhouette const> outline;
        std::string key = id;
        if (byMode) {
            if (*savedShape != Shape::Gamemode || iconId <= 0) iconId = outlineIcon(*savedShape, mode);
            outline = iconSilhouette(mode, iconId);
            key = outline
                ? fmt::format("{}|{}|{}", id, int(mode), iconId)
                : fmt::format("{}|{}", id, shapeName(shapeForMode(mode)));
        }
        if (auto it = g_textures.find(key); it != g_textures.end()) return it->second.art();

        LoadedPhoto loaded;
        auto img = decodeImage(photoDir() / (id + ".png"), ICON_SIZE * 2);
        if (img.isOk()) {
            auto px = std::move(img).unwrap();
            if (byMode) {
                IconEdit edit;
                edit.shape = shapeForMode(mode);
                edit.outline = Mod::get()->getSavedValue<bool>(outlineKey(id), true);
                if (outline) {
                    loaded.side = outline->side;
                    loaded.outline = outline;
                    // a robot or spider is also cut part by part, each part outlined like GD's own
                    for (auto& part : outline->parts) {
                        CCTexture2D* piece = nullptr;
                        if (part.mask.size == ICON_SIZE) piece = PixelTexture::create(renderIcon(px, edit, ICON_SIZE, &part.mask));
                        loaded.pieces.emplace_back(piece);
                    }
                }
                px = renderIcon(px, edit, ICON_SIZE, outline ? &outline->mask : nullptr);
            }
            loaded.texture = PixelTexture::create(std::move(px));
        }
        else {
            log::warn("Photo icon \"{}\" couldn't be loaded: {}", id, img.unwrapErr());
        }
        if (!loaded.texture) loaded = {};
        g_textures[key] = loaded;
        return loaded.art();
    }

    CCTexture2D* photoTexture(std::string const& id, IconType mode) {
        return photoArt(id, mode).texture;
    }
}
