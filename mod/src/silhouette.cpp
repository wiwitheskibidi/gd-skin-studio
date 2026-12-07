#include "silhouette.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <unordered_map>

using namespace geode::prelude;

namespace skins {
    namespace {
        // Size of the off-screen canvas, in pixels.
        constexpr int CANVAS = 384;

        bool isPartsMode(IconType mode) {
            return mode == IconType::Robot || mode == IconType::Spider;
        }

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

        struct Canvas {
            Ref<CCRenderTexture> texture;
            float points = 0.f;  // size in points
            int width = 0;       // and in pixels
            int height = 0;
        };

        std::optional<Canvas> makeCanvas() {
            float scaleFactor = CCDirector::sharedDirector()->getContentScaleFactor();
            if (scaleFactor <= 0.f) scaleFactor = 1.f;
            int points = std::max(8, int(std::ceil(CANVAS / scaleFactor)));
            auto texture = CCRenderTexture::create(points, points, kCCTexture2DPixelFormat_RGBA8888);
            if (!texture || !texture->getSprite() || !texture->getSprite()->getTexture()) return std::nullopt;
            auto pixels = texture->getSprite()->getTexture()->getContentSizeInPixels();
            Canvas canvas{texture, float(points), int(pixels.width), int(pixels.height)};
            if (canvas.width <= 0 || canvas.height <= 0) return std::nullopt;
            return canvas;
        }

        // Draws `player` on the canvas, `span` of `ref`'s units across, with `centre` (in `ref`'s
        // units) in the middle, and reads the pixels back (top row first).
        std::optional<Pixels> draw(Canvas& canvas, SimplePlayer* player, CCSprite* ref, CCPoint centre, float span) {
            int w = canvas.width, h = canvas.height;

            // scale the player so `span` fills the canvas, then move it so `centre` is in the middle
            player->setRotation(0.f);
            player->setPosition({0.f, 0.f});
            player->setScale(1.f);
            float inner = worldScale(ref);
            if (inner <= 0.f) return std::nullopt;
            player->setScale(canvas.points / span / inner);
            auto at = ref->convertToWorldSpace(centre);
            player->setPosition({canvas.points / 2.f - at.x, canvas.points / 2.f - at.y});

            Pixels img{w, h, std::vector<uint8_t>(size_t(w) * h * 4)};
            canvas.texture->beginWithClear(0.f, 0.f, 0.f, 0.f);
            player->visit();
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, img.rgba.data());
            canvas.texture->end();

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

        // Traces each part of the robot or spider on its own, with the same framing as the whole
        // outline, and notes where it stood, so a photo cut the same way can follow it later.
        void traceParts(Silhouette& out, Canvas& canvas, SimplePlayer* player, GJRobotSprite* robot, float span, float cx, float cy, float half) {
            auto parts = robotParts(robot);
            if (parts.empty()) return;
            int head = 0;
            for (size_t i = 0; i < parts.size(); ++i) {
                if (parts[i] == robot->m_headSprite) head = int(i);
            }

            // The glow never shows under a photo. Anything else drawn with the robot (colour layers,
            // details) goes with the part it follows around, or with the head.
            if (robot->m_glowSprite) robot->m_glowSprite->setVisible(false);
            std::vector<std::pair<CCNode*, int>> others;
            auto collect = [&](CCNode* parent) {
                if (!parent || !parent->getChildren()) return;
                for (auto child : CCArrayExt<CCNode*>(parent->getChildren())) {
                    if (child == robot->m_paSprite || child == robot->m_glowSprite || !child->isVisible()) continue;
                    if (std::find(parts.begin(), parts.end(), child) != parts.end()) continue;
                    int owner = head;
                    if (auto plus = typeinfo_cast<CCSpritePlus*>(child)) {
                        for (size_t i = 0; i < parts.size(); ++i) {
                            if (plus->m_followingSprite == parts[i]) owner = int(i);
                        }
                    }
                    others.emplace_back(child, owner);
                }
            };
            collect(robot);
            collect(robot->m_paSprite);

            for (size_t i = 0; i < parts.size(); ++i) {
                auto part = parts[i];
                PartShape shape;
                shape.tag = part->getTag();
                auto drawn = CCAffineTransformConcat(
                    spriteFlip(part), CCAffineTransformConcat(part->nodeToWorldTransform(), robot->worldToNodeTransform())
                );
                shape.toPart = CCAffineTransformInvert(drawn);

                for (size_t j = 0; j < parts.size(); ++j) parts[j]->setVisible(j == i);
                for (auto& [node, owner] : others) node->setVisible(owner == int(i));
                if (auto img = draw(canvas, player, robot, out.centre, span)) {
                    shape.mask = maskFromAlpha(*img, cx, cy, half * 2.f);
                    bool any = std::any_of(shape.mask.cover.begin(), shape.mask.cover.end(), [](float c) { return c > 0.02f; });
                    if (!any) shape.mask = {};
                }
                out.parts.push_back(std::move(shape));
            }
            out.head = head;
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
            auto canvas = makeCanvas();
            if (!canvas) return nullptr;

            auto size = ref->getContentSize();
            float unit = std::max(size.width, size.height);
            if (unit < 1.f) unit = 30.f;
            CCPoint centre{size.width / 2.f, size.height / 2.f};

            // start with room for three times the main sprite, and make room if the icon doesn't fit
            for (float span = unit * 3.f; span <= unit * 12.f; span *= 2.f) {
                auto drawn = draw(*canvas, player, ref, centre, span);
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
                out->centre = centre;
                // a hair of room around the icon so its edge stays smooth
                float tightSide = std::max(maxX + 1 - minX, maxY + 1 - minY) * 1.03f + 2.f;
                out->tight = maskFromAlpha(img, (minX + maxX + 1) / 2.f, (minY + maxY + 1) / 2.f, tightSide);
                if (isPartsMode(mode)) {
                    traceParts(*out, *canvas, player, static_cast<GJRobotSprite*>(ref), span, cx, cy, half);
                }
                return out;
            }
            return nullptr;
        }

        std::unordered_map<int64_t, std::shared_ptr<Silhouette const>> g_traced;
    }

    std::vector<CCSprite*> robotParts(GJRobotSprite* robot) {
        std::vector<CCSprite*> parts;
        if (!robot || !robot->m_paSprite || !robot->m_paSprite->m_spriteParts) return parts;
        for (auto part : CCArrayExt<CCSprite*>(robot->m_paSprite->m_spriteParts)) {
            if (part) parts.push_back(part);
        }
        return parts;
    }

    CCAffineTransform spriteFlip(CCSprite* sprite) {
        // cocos2d mirrors a flipped sprite's picture across the middle of the sprite
        auto size = sprite->getContentSize();
        bool x = sprite->isFlipX(), y = sprite->isFlipY();
        return CCAffineTransformMake(x ? -1.f : 1.f, 0.f, 0.f, y ? -1.f : 1.f, x ? size.width : 0.f, y ? size.height : 0.f);
    }

    std::shared_ptr<Silhouette const> iconSilhouette(IconType mode, int id) {
        if (id <= 0) return nullptr;
        int64_t key = (int64_t(mode) << 32) | int64_t(uint32_t(id));
        if (auto it = g_traced.find(key); it != g_traced.end()) return it->second;

        auto traced = trace(mode, id);
        if (traced) {
            log::debug("Traced the outline of {} {} ({} parts)", int(mode), id, traced->parts.size());
        }
        else {
            log::warn("Couldn't trace the outline of icon {} of gamemode {}; using a plain shape", id, int(mode));
        }
        g_traced[key] = traced;
        return traced;
    }
}
