#include "silhouette.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

using namespace geode::prelude;

namespace skins {
    namespace {
        // Size of the off-screen canvas, in pixels.
        constexpr int CANVAS = 384;

        // The sprite a photo lines up with: the main layer, or the whole robot / spider.
        CCSprite* referenceSprite(SimplePlayer* player, IconType mode) {
            switch (mode) {
                case IconType::Robot: return player->m_robotSprite;
                case IconType::Spider: return player->m_spiderSprite;
                default: return player->m_firstLayer;
            }
        }

        float worldScale(CCNode* node) {
            auto t = node->nodeToWorldTransform();
            return std::sqrt(t.a * t.a + t.b * t.b);
        }

        // Draws `player` on a square canvas `span` of `ref`'s units across, with `centre` (in
        // `ref`'s units) in the middle, and reads the pixels back (top row first).
        std::optional<Pixels> draw(SimplePlayer* player, CCSprite* ref, CCPoint centre, float span) {
            float scaleFactor = CCDirector::sharedDirector()->getContentScaleFactor();
            if (scaleFactor <= 0.f) scaleFactor = 1.f;
            int points = std::max(8, int(std::ceil(CANVAS / scaleFactor)));
            auto canvas = CCRenderTexture::create(points, points, kCCTexture2DPixelFormat_RGBA8888);
            if (!canvas || !canvas->getSprite() || !canvas->getSprite()->getTexture()) return std::nullopt;
            auto pixels = canvas->getSprite()->getTexture()->getContentSizeInPixels();
            int w = int(pixels.width), h = int(pixels.height);
            if (w <= 0 || h <= 0) return std::nullopt;

            // scale the player so `span` fills the canvas, then move it so `centre` is in the middle
            player->setRotation(0.f);
            player->setPosition({0.f, 0.f});
            player->setScale(1.f);
            float inner = worldScale(ref);
            if (inner <= 0.f) return std::nullopt;
            player->setScale(points / span / inner);
            auto at = ref->convertToWorldSpace(centre);
            player->setPosition({points / 2.f - at.x, points / 2.f - at.y});

            Pixels img{w, h, std::vector<uint8_t>(size_t(w) * h * 4)};
            canvas->beginWithClear(0.f, 0.f, 0.f, 0.f);
            player->visit();
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
            canvas->end();

            // GL reads the bottom row first
            size_t row = size_t(w) * 4;
            std::vector<uint8_t> swap(row);
            for (int y = 0; y < h / 2; ++y) {
                auto a = img.rgba.data() + row * y;
                auto b = img.rgba.data() + row * (h - 1 - y);
                std::memcpy(swap.data(), a, row);
                std::memcpy(a, b, row);
                std::memcpy(b, swap.data(), row);
            }
            return img;
        }

        std::shared_ptr<Silhouette const> trace(IconType mode, int id) {
            auto gm = GameManager::sharedState();
            // Make sure the icon's sprites are loaded. They stay loaded: the game may be showing
            // the same icon, and unloading it here could pull it out from under the game.
            static int const request = gm->m_iconRequestID++;
            gm->loadIcon(id, int(mode), request);

            Ref<SimplePlayer> player = SimplePlayer::create(1);
            if (!player) return nullptr;
            player->updatePlayerFrame(id, mode);
            // the glow never shows under a photo
            if (player->m_outlineSprite) player->m_outlineSprite->setVisible(false);
            auto ref = referenceSprite(player, mode);
            if (!ref || !ref->isVisible()) return nullptr;

            auto size = ref->getContentSize();
            float unit = std::max(size.width, size.height);
            if (unit < 1.f) unit = 30.f;
            CCPoint centre{size.width / 2.f, size.height / 2.f};

            // start with room for three times the main sprite, and make room if the icon doesn't fit
            for (float span = unit * 3.f; span <= unit * 12.f; span *= 2.f) {
                auto drawn = draw(player, ref, centre, span);
                if (!drawn) return nullptr;
                auto& img = *drawn;

                int minX = img.width, minY = img.height, maxX = -1, maxY = -1;
                for (int y = 0; y < img.height; ++y) {
                    for (int x = 0; x < img.width; ++x) {
                        if (img.rgba[(size_t(y) * img.width + x) * 4 + 3] <= 8) continue;
                        minX = std::min(minX, x);
                        maxX = std::max(maxX, x);
                        minY = std::min(minY, y);
                        maxY = std::max(maxY, y);
                    }
                }
                if (maxX < 0) return nullptr;  // nothing was drawn
                bool clipped = minX == 0 || minY == 0 || maxX == img.width - 1 || maxY == img.height - 1;
                if (clipped && span * 2.f <= unit * 12.f) continue;

                // the smallest square around the middle that holds everything
                float cx = img.width / 2.f, cy = img.height / 2.f;
                float half = std::max({cx - minX, maxX + 1 - cx, cy - minY, maxY + 1 - cy, 1.f});
                auto out = std::make_shared<Silhouette>();
                out->mask = maskFromAlpha(img, cx, cy, half * 2.f);
                out->side = half * 2.f * span / img.width;
                return out;
            }
            return nullptr;
        }

        std::unordered_map<int64_t, std::shared_ptr<Silhouette const>> g_traced;
    }

    std::shared_ptr<Silhouette const> iconSilhouette(IconType mode, int id) {
        if (id <= 0) return nullptr;
        int64_t key = (int64_t(mode) << 32) | int64_t(uint32_t(id));
        if (auto it = g_traced.find(key); it != g_traced.end()) return it->second;

        auto traced = trace(mode, id);
        if (traced) {
            log::debug("Traced the outline of {} {}", int(mode), id);
        }
        else {
            log::warn("Couldn't trace the outline of icon {} of gamemode {}; using a plain shape", id, int(mode));
        }
        g_traced[key] = traced;
        return traced;
    }
}
