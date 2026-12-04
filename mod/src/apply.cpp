// Draws photo icons on your own player (in levels and the editor) and on the icon kit preview.
//
// GD keeps moving, rotating, scaling and fading its own icon sprite, so the photo rides on that
// sprite as a child while the sprite itself draws nothing. Everything we change is recorded and put
// back before GD redraws the icon, so switching icons or gamemodes always starts from GD's own state.

#include "photos.hpp"

#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/SimplePlayer.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

using namespace geode::prelude;

namespace {
    struct PhotoState {
        Ref<CCSprite> target;
        Ref<CCSpriteFrame> frame;
        Ref<CCSprite> photo;
        bool cascadeColor = false;
        bool cascadeOpacity = false;
        std::vector<std::pair<Ref<CCNode>, bool>> hidden;

        bool active() const {
            return target.data() != nullptr;
        }

        // Hides a node, remembering the visibility GD wanted for it.
        void hide(CCNode* node) {
            if (!node) return;
            auto it = std::find_if(hidden.begin(), hidden.end(), [&](auto const& entry) { return entry.first == node; });
            if (it != hidden.end()) {
                it->second = node->isVisible();
            }
            else {
                hidden.emplace_back(node, node->isVisible());
            }
            node->setVisible(false);
        }

        void apply(CCSprite* sprite, std::initializer_list<CCNode*> extras, skins::PhotoArt const& art) {
            auto tex = art.texture;
            if (!sprite || !tex || sprite->getBatchNode()) return;
            auto size = sprite->getContentSize();
            // a photo cut to the icon's exact outline knows its own size; others fill the sprite
            float side = art.side > 0.f ? art.side : std::max(size.width, size.height);
            if (side <= 0.f) return;

            target = sprite;
            frame = sprite->displayFrame();
            cascadeColor = sprite->isCascadeColorEnabled();
            cascadeOpacity = sprite->isCascadeOpacityEnabled();

            // colour layers, glow, details: everything that belongs to the normal icon
            if (auto children = sprite->getChildren()) {
                for (auto child : CCArrayExt<CCNode*>(children)) this->hide(child);
            }
            for (auto node : extras) this->hide(node);

            sprite->setTextureRect(CCRect(0.f, 0.f, 0.f, 0.f));
            // keep the photo's real colours, but let it fade with the player
            sprite->setCascadeColorEnabled(false);
            sprite->setCascadeOpacityEnabled(true);

            auto spr = CCSprite::createWithTexture(tex);
            spr->setScale(side / spr->getContentSize().width);
            spr->setID("photo-icon"_spr);
            sprite->addChild(spr, 10);
            spr->updateDisplayedOpacity(sprite->getDisplayedOpacity());
            photo = spr;
        }

        void undo() {
            if (photo) photo->removeFromParent();
            if (auto sprite = target.data()) {
                if (frame) sprite->setDisplayFrame(frame);
                sprite->setCascadeColorEnabled(cascadeColor);
                sprite->setCascadeOpacityEnabled(cascadeOpacity);
            }
            for (auto& [node, visible] : hidden) node->setVisible(visible);

            photo = nullptr;
            target = nullptr;
            frame = nullptr;
            hidden.clear();
        }
    };

    float worldScale(CCNode* node) {
        auto t = node->nodeToWorldTransform();
        return std::sqrt(t.a * t.a + t.b * t.b);
    }

    // How big a photo should be on screen: the size of the cube (`cube`), checked against
    // a block-sized icon on `body` in case GD has shrunk or hidden the cube some odd way.
    float photoWorldSide(CCSprite* cube, CCNode* body) {
        float expected = 30.f * worldScale(body);
        if (!cube) return expected;
        auto size = cube->getContentSize();
        float side = std::max(size.width, size.height) * worldScale(cube);
        return side < expected * 0.6f || side > expected * 1.6f ? expected : side;
    }

    // Robots and spiders are many animated parts in a sprite batch, and a batch can't draw a
    // sprite with another texture. So the robot or spider is hidden and the photo goes next to it.
    struct StandIn {
        Ref<CCSprite> body;
        bool wasVisible = false;
        Ref<CCSprite> photo;
        float side = 0.f;  // set when the photo is lined up with the robot's own outline

        bool active() const {
            return photo.data() != nullptr;
        }

        // Hides `replaced` and adds the photo next to it; the photo's parent, or null.
        CCNode* attach(CCSprite* replaced, CCTexture2D* tex) {
            if (!replaced || !tex) return nullptr;
            CCNode* sibling = replaced;
            if (auto batch = replaced->getBatchNode()) sibling = batch;
            auto parent = sibling->getParent();
            if (!parent) return nullptr;

            body = replaced;
            wasVisible = replaced->isVisible();
            replaced->setVisible(false);

            auto spr = CCSprite::createWithTexture(tex);
            spr->setOpacity(replaced->getOpacity());
            spr->setID("photo-icon"_spr);
            parent->addChild(spr, sibling->getZOrder() + 1);
            photo = spr;
            side = 0.f;
            return parent;
        }

        // Centred on the player and as big as the cube (photos cut to a plain shape).
        void apply(CCSprite* replaced, CCPoint worldCentre, float worldSide, CCTexture2D* tex) {
            if (worldSide <= 0.f) return;
            auto parent = this->attach(replaced, tex);
            if (!parent) return;
            float scale = worldScale(parent);
            if (scale <= 0.f) {
                this->undo();
                return;
            }
            photo->setScale(worldSide / scale / photo->getContentSize().width);
            photo->setPosition(parent->convertToNodeSpace(worldCentre));
        }

        // Exactly over the robot or spider, `localSide` of its own units across (photos cut to its
        // exact outline).
        void applyExact(CCSprite* replaced, float localSide, CCTexture2D* tex) {
            if (localSide <= 0.f || !this->attach(replaced, tex)) return;
            side = localSide;
            this->follow();
        }

        // GD moves, flips and turns the robot as you play; the photo copies it.
        void follow() {
            if (!photo || !body || side <= 0.f) return;
            auto parent = photo->getParent();
            if (!parent) return;
            // from the robot's own units to the photo's parent's
            auto t = CCAffineTransformConcat(body->nodeToWorldTransform(), parent->worldToNodeTransform());
            float sx = std::hypot(t.a, t.b);
            if (sx <= 0.f) return;
            float sy = (t.a * t.d - t.b * t.c) / sx;  // negative when flipped
            auto size = body->getContentSize();
            float k = side / photo->getContentSize().width;
            photo->setPosition(CCPointApplyAffineTransform(CCPoint(size.width / 2.f, size.height / 2.f), t));
            photo->setRotation(-std::atan2(t.b, t.a) * 180.f / 3.14159265f);
            photo->setScaleX(sx * k);
            photo->setScaleY(sy * k);
        }

        void undo() {
            if (photo) photo->removeFromParent();
            if (body) body->setVisible(wasVisible);
            photo = nullptr;
            body = nullptr;
            side = 0.f;
        }
    };

    CCSpriteFrame* findFrame(IconType mode, int id) {
        auto name = skins::mainFrameName(mode, id);
        if (name.empty()) return nullptr;
        return CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName(name.c_str());
    }

    bool isPartsMode(IconType mode) {
        return mode == IconType::Robot || mode == IconType::Spider;
    }
}

class $modify(PhotoPlayerObject, PlayerObject) {
    struct Fields {
        PhotoState icon;     // on m_iconSprite (cube, ball, wave, swing; the cube inside ships and UFOs)
        PhotoState vehicle;  // on m_vehicleSprite (ship, UFO, jetpack)
        StandIn parts;       // in place of the robot or spider
        std::unordered_map<int, int> ids;  // last icon GD drew for each gamemode
        std::string shown;   // last photo logged, so the log says it once rather than on every redraw
        int depth = 0;
        bool ready = false;
    };

    bool isLocalPlayer() {
        auto layer = m_gameLayer;
        if (!layer) return false;
        if (layer->m_player1 == this || layer->m_player2 == this) return true;
        // the level's own players draw themselves before the level has stored them
        return !layer->m_player1 || !layer->m_player2;
    }

    void beginDraw() {
        auto f = m_fields.self();
        if (f->depth++ == 0) {
            f->icon.undo();
            f->vehicle.undo();
            f->parts.undo();
        }
    }

    void endDraw() {
        auto f = m_fields.self();
        if (--f->depth == 0) this->applyPhotos();
    }

    void applyPhotos() {
        auto f = m_fields.self();
        if (!f->ready || !this->isLocalPlayer()) return;

        auto gm = GameManager::sharedState();
        for (auto mode : skins::photoModes()) {
            if (isPartsMode(mode)) continue;
            auto photo = skins::activePhoto(mode);
            if (photo.empty()) continue;

            // The icon GD last drew for this gamemode. When a level starts GD builds the player
            // straight from your icon kit choice without going through the update functions,
            // so that choice is checked too.
            int ids[2] = {-1, gm->activeIconForType(mode)};
            if (auto it = f->ids.find(int(mode)); it != f->ids.end()) ids[0] = it->second;

            for (int id : ids) {
                if (id <= 0) continue;
                auto frame = findFrame(mode, id);
                if (!frame) continue;

                bool onIcon = !f->icon.active() && m_iconSprite && m_iconSprite->isFrameDisplayed(frame);
                bool onVehicle = !onIcon && !f->vehicle.active() && m_vehicleSprite && m_vehicleSprite->isFrameDisplayed(frame);
                if (!onIcon && !onVehicle) continue;

                // cut to the outline of the icon actually showing
                auto art = skins::photoArt(photo, mode, id);
                if (!art.texture) break;
                if (onIcon) {
                    f->icon.apply(m_iconSprite, {m_iconSpriteSecondary, m_iconSpriteWhitener, m_iconGlow}, art);
                }
                else {
                    f->vehicle.apply(
                        m_vehicleSprite, {m_vehicleSpriteSecondary, m_birdVehicle, m_vehicleSpriteWhitener, m_vehicleGlow}, art
                    );
                }
                this->logShown(photo, mode);
                break;
            }
        }

        if (m_isRobot) this->standIn(IconType::Robot, m_robotSprite, m_robotBatchNode);
        else if (m_isSpider) this->standIn(IconType::Spider, m_spiderSprite, m_spiderBatchNode);
    }

    void standIn(IconType mode, CCSprite* body, CCNode* batch) {
        auto f = m_fields.self();
        if (f->parts.active() || !body || !body->isVisible() || (batch && !batch->isVisible())) return;
        auto photo = skins::activePhoto(mode);
        if (photo.empty()) return;
        int id = GameManager::sharedState()->activeIconForType(mode);
        if (auto it = f->ids.find(int(mode)); it != f->ids.end()) id = it->second;
        auto art = skins::photoArt(photo, mode, id);
        if (!art.texture) return;
        if (art.side > 0.f) {
            f->parts.applyExact(body, art.side, art.texture);
        }
        else {
            auto centre = this->convertToWorldSpace(this->getAnchorPointInPoints());
            f->parts.apply(body, centre, photoWorldSide(m_iconSprite, body), art.texture);
        }
        if (f->parts.active()) this->logShown(photo, mode);
    }

    // Traces the outline of each icon you have a Gamemode photo for, so switching gamemodes
    // mid-level doesn't have to.
    void prepareOutlines() {
        auto gm = GameManager::sharedState();
        for (auto mode : skins::photoModes()) {
            auto photo = skins::activePhoto(mode);
            if (!photo.empty()) skins::photoArt(photo, mode, gm->activeIconForType(mode));
        }
    }

    // keeps the robot or spider photo lined up as GD moves and flips it
    void update(float dt) {
        PlayerObject::update(dt);
        auto f = m_fields.self();
        if (f->parts.active()) f->parts.follow();
    }

    void logShown(std::string const& photo, IconType mode) {
        auto f = m_fields.self();
        auto what = fmt::format("{} as your {}", photo, skins::modeName(mode));
        if (what == f->shown) return;
        f->shown = what;
        log::debug("Showing photo icon {}", what);
    }

    bool init(int player, int ship, GJBaseGameLayer* gameLayer, CCLayer* layer, bool playLayer) {
        if (!PlayerObject::init(player, ship, gameLayer, layer, playLayer)) return false;
        auto f = m_fields.self();
        // init sets these two icons up directly, without the update functions below
        if (!f->ids.contains(int(IconType::Cube))) f->ids[int(IconType::Cube)] = player;
        if (!f->ids.contains(int(IconType::Ship))) f->ids[int(IconType::Ship)] = ship;
        f->ready = true;
        if (this->isLocalPlayer()) this->prepareOutlines();
        this->beginDraw();
        this->endDraw();
        return true;
    }

    // These set up or switch the player's art without always going through the update functions
    // below (level start, respawn, start positions, dual mode, mode toggles), so the photo is taken
    // off before each one and put back once it's done.
    void resetObject() {
        this->beginDraw();
        PlayerObject::resetObject();
        this->endDraw();
    }

    void resetPlayerIcon() {
        this->beginDraw();
        PlayerObject::resetPlayerIcon();
        this->endDraw();
    }

    void updatePlayerArt() {
        this->beginDraw();
        PlayerObject::updatePlayerArt();
        this->endDraw();
    }

    void switchedToMode(GameObjectType type) {
        this->beginDraw();
        PlayerObject::switchedToMode(type);
        this->endDraw();
    }

    void toggleVisibility(bool visible) {
        this->beginDraw();
        PlayerObject::toggleVisibility(visible);
        this->endDraw();
    }

    void playerDestroyed(bool noEffects) {
        this->beginDraw();
        PlayerObject::playerDestroyed(noEffects);
        this->endDraw();
    }

    void createRobot(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Robot)] = frame;
        PlayerObject::createRobot(frame);
        this->endDraw();
    }

    void createSpider(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Spider)] = frame;
        PlayerObject::createSpider(frame);
        this->endDraw();
    }

    // fading the player (triggers, dying) fades the stand-in photo with it
    void setOpacity(GLubyte opacity) {
        PlayerObject::setOpacity(opacity);
        auto f = m_fields.self();
        if (f->parts.active()) f->parts.photo->setOpacity(opacity);
    }

    void copyAttributes(PlayerObject* other) {
        // the other player's sprites are read, so take its photo off while GD copies from it
        auto source = other && other != this ? static_cast<PhotoPlayerObject*>(other) : nullptr;
        this->beginDraw();
        if (source) source->beginDraw();
        PlayerObject::copyAttributes(other);
        if (source) source->endDraw();
        this->endDraw();
    }

    void toggleFlyMode(bool enable, bool noEffects) {
        this->beginDraw();
        PlayerObject::toggleFlyMode(enable, noEffects);
        this->endDraw();
    }

    void toggleRollMode(bool enable, bool noEffects) {
        this->beginDraw();
        PlayerObject::toggleRollMode(enable, noEffects);
        this->endDraw();
    }

    void toggleBirdMode(bool enable, bool noEffects) {
        this->beginDraw();
        PlayerObject::toggleBirdMode(enable, noEffects);
        this->endDraw();
    }

    void toggleDartMode(bool enable, bool noEffects) {
        this->beginDraw();
        PlayerObject::toggleDartMode(enable, noEffects);
        this->endDraw();
    }

    void toggleRobotMode(bool enable, bool noEffects) {
        this->beginDraw();
        PlayerObject::toggleRobotMode(enable, noEffects);
        this->endDraw();
    }

    void toggleSpiderMode(bool enable, bool noEffects) {
        this->beginDraw();
        PlayerObject::toggleSpiderMode(enable, noEffects);
        this->endDraw();
    }

    void toggleSwingMode(bool enable, bool noEffects) {
        this->beginDraw();
        PlayerObject::toggleSwingMode(enable, noEffects);
        this->endDraw();
    }

    void updatePlayerFrame(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Cube)] = frame;
        PlayerObject::updatePlayerFrame(frame);
        this->endDraw();
    }

    void updatePlayerShipFrame(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Ship)] = frame;
        PlayerObject::updatePlayerShipFrame(frame);
        this->endDraw();
    }

    void updatePlayerRollFrame(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Ball)] = frame;
        PlayerObject::updatePlayerRollFrame(frame);
        this->endDraw();
    }

    void updatePlayerBirdFrame(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Ufo)] = frame;
        PlayerObject::updatePlayerBirdFrame(frame);
        this->endDraw();
    }

    void updatePlayerDartFrame(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Wave)] = frame;
        PlayerObject::updatePlayerDartFrame(frame);
        this->endDraw();
    }

    void updatePlayerSwingFrame(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Swing)] = frame;
        PlayerObject::updatePlayerSwingFrame(frame);
        this->endDraw();
    }

    void updatePlayerJetpackFrame(int frame) {
        this->beginDraw();
        m_fields->ids[int(IconType::Jetpack)] = frame;
        PlayerObject::updatePlayerJetpackFrame(frame);
        this->endDraw();
    }

    // GD can switch the glow back on without redrawing the icon; keep it off under a photo
    void updatePlayerGlow() {
        PlayerObject::updatePlayerGlow();
        auto f = m_fields.self();
        if (f->icon.active()) f->icon.hide(m_iconGlow);
        if (f->vehicle.active()) f->vehicle.hide(m_vehicleGlow);
    }
};

class $modify(PhotoSimplePlayer, SimplePlayer) {
    struct Fields {
        bool enabled = false;
        PhotoState state;
        StandIn parts;
        IconType type = IconType::Cube;
        int id = -1;
        int retries = 0;
    };

    void refreshPhoto() {
        auto f = m_fields.self();
        f->state.undo();
        f->parts.undo();
        if (!f->enabled || f->id < 0 || !m_firstLayer) return;
        auto photo = skins::activePhoto(f->type);
        if (photo.empty()) return;

        if (isPartsMode(f->type)) {
            CCSprite* body = f->type == IconType::Robot ? static_cast<CCSprite*>(m_robotSprite) : m_spiderSprite;
            if (!body || !body->isVisible()) {
                this->retryPhoto();
                return;
            }
            f->retries = 0;
            auto art = skins::photoArt(photo, f->type, f->id);
            if (!art.texture) return;
            if (art.side > 0.f) {
                f->parts.applyExact(body, art.side, art.texture);
                return;
            }
            auto centre = m_firstLayer->getParent()
                ? m_firstLayer->getParent()->convertToWorldSpace(m_firstLayer->getPosition())
                : this->convertToWorldSpace(this->getAnchorPointInPoints());
            f->parts.apply(body, centre, photoWorldSide(m_firstLayer, body), art.texture);
            return;
        }

        if (!m_firstLayer->isVisible()) return;
        auto frame = findFrame(f->type, f->id);
        if (!frame || !m_firstLayer->isFrameDisplayed(frame)) {
            this->retryPhoto();
            return;
        }
        f->retries = 0;
        auto art = skins::photoArt(photo, f->type, f->id);
        if (!art.texture) return;
        f->state.apply(m_firstLayer, {m_secondLayer, m_birdDome, m_outlineSprite, m_detailSprite}, art);
    }

    // GD loads icon kit icons in the background; try again once this one has arrived
    void retryPhoto() {
        if (m_fields->retries++ < 30) {
            this->scheduleOnce(schedule_selector(PhotoSimplePlayer::onRetryPhoto), 0.1f);
        }
    }

    void onRetryPhoto(float) {
        this->refreshPhoto();
    }

    void updatePlayerFrame(int id, IconType type) {
        auto f = m_fields.self();
        f->state.undo();
        f->parts.undo();
        SimplePlayer::updatePlayerFrame(id, type);
        f->id = id;
        f->type = type;
        f->retries = 0;
        this->refreshPhoto();
    }
};

namespace skins {
    void showPhotosOn(SimplePlayer* player) {
        if (!player) return;
        auto photoPlayer = static_cast<PhotoSimplePlayer*>(player);
        auto f = photoPlayer->m_fields.self();
        f->enabled = true;

        if (f->id < 0 && player->m_firstLayer) {
            // drawn before we were watching: work out which of your icons it shows
            auto gm = GameManager::sharedState();
            if (player->m_robotSprite && player->m_robotSprite->isVisible()) {
                f->type = IconType::Robot;
                f->id = gm->activeIconForType(IconType::Robot);
            }
            else if (player->m_spiderSprite && player->m_spiderSprite->isVisible()) {
                f->type = IconType::Spider;
                f->id = gm->activeIconForType(IconType::Spider);
            }
            else for (auto mode : photoModes()) {
                int id = gm->activeIconForType(mode);
                auto frame = findFrame(mode, id);
                if (frame && player->m_firstLayer->isFrameDisplayed(frame)) {
                    f->type = mode;
                    f->id = id;
                    break;
                }
            }
        }
        photoPlayer->refreshPhoto();
    }

    void refreshPhoto(SimplePlayer* player) {
        if (player) static_cast<PhotoSimplePlayer*>(player)->refreshPhoto();
    }
}
