// Draws photo icons on your own player (in levels and the editor) and on the icon kit preview.
//
// GD keeps moving, rotating, scaling and fading its own icon sprite, so the photo rides on that
// sprite as a child while the sprite itself draws nothing. Everything we change is recorded and put
// back before GD redraws the icon, so switching icons or gamemodes always starts from GD's own state.

#include "photos.hpp"
#include "silhouette.hpp"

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

    // Puts an affine transform on a node as its position, scale and the separate turns of its two
    // axes, which is how cocos2d builds a node's transform (with the anchor point at 0,0).
    void setTransform(CCNode* node, CCAffineTransform const& t) {
        constexpr float DEGREES = 180.f / 3.14159265f;
        node->setPosition({t.tx, t.ty});
        node->setScaleX(std::hypot(t.a, t.b));
        node->setScaleY(std::hypot(t.c, t.d));
        node->setRotationY(-std::atan2(t.b, t.a) * DEGREES);
        node->setRotationX(-std::atan2(-t.c, t.d) * DEGREES);
    }

    // From a photo sprite's own units to a square `side` across centred on `centre`.
    CCAffineTransform squareAt(CCPoint centre, float side, CCTexture2D* tex) {
        float k = side / tex->getContentSize().width;
        return CCAffineTransformMake(k, 0.f, 0.f, k, centre.x - side / 2.f, centre.y - side / 2.f);
    }

    // How much darker `color` is than `brightest`, if it's the same colour only darker; else 1.
    // GD draws a robot's and spider's far legs darker than the rest.
    float shadeOf(ccColor3B color, ccColor3B brightest) {
        float c[3] = {float(color.r), float(color.g), float(color.b)};
        float b[3] = {float(brightest.r), float(brightest.g), float(brightest.b)};
        float low = 1.f, high = 0.f;
        for (int i = 0; i < 3; ++i) {
            if (b[i] < 24.f) continue;
            low = std::min(low, c[i] / b[i]);
            high = std::max(high, c[i] / b[i]);
        }
        if (high < low || high - low > 0.08f || high > 0.97f) return 1.f;
        return std::clamp((low + high) / 2.f, 0.3f, 1.f);
    }

    // The photo, whole or in pieces, each piece riding on the sprite it was cut from. GD animates
    // those sprites (the robot's and spider's legs), so the pieces are lined up again right before
    // every draw.
    class PieceLayer : public CCNodeRGBA {
        struct Piece {
            Ref<CCSprite> follows;
            CCAffineTransform base;  // from the piece's own units to the picture `follows` draws
            bool isPart = false;     // `follows` is one of GD's animated parts: copy its flips and hiding
            Ref<CCSprite> sprite;
        };
        std::vector<Piece> m_pieces;

    public:
        static PieceLayer* create() {
            auto ret = new PieceLayer();
            if (ret->init()) {
                ret->autorelease();
                ret->setCascadeOpacityEnabled(true);
                return ret;
            }
            delete ret;
            return nullptr;
        }

        bool empty() const {
            return m_pieces.empty();
        }

        void add(CCSprite* follows, CCAffineTransform const& base, bool isPart, CCTexture2D* tex) {
            if (!follows || !tex) return;
            auto spr = CCSprite::createWithTexture(tex);
            if (!spr) return;
            spr->setAnchorPoint({0.f, 0.f});
            this->addChild(spr, follows->getZOrder());
            m_pieces.push_back({follows, base, isPart, spr});
        }

        void lineUp() {
            if (m_pieces.empty()) return;
            auto toLayer = this->worldToNodeTransform();
            ccColor3B brightest{0, 0, 0};
            for (auto& piece : m_pieces) {
                auto c = piece.follows->getDisplayedColor();
                if (c.r + c.g + c.b > brightest.r + brightest.g + brightest.b) brightest = c;
            }

            for (auto& piece : m_pieces) {
                auto part = piece.follows.data();
                auto spr = piece.sprite.data();
                if (piece.isPart) {
                    spr->setVisible(part->isVisible());
                    if (!part->isVisible()) continue;
                }

                auto t = piece.base;
                if (piece.isPart) t = CCAffineTransformConcat(t, skins::spriteFlip(part));
                t = CCAffineTransformConcat(t, part->nodeToWorldTransform());
                setTransform(spr, CCAffineTransformConcat(t, toLayer));
                if (spr->getZOrder() != part->getZOrder()) this->reorderChild(spr, part->getZOrder());

                float shade = m_pieces.size() > 1 ? shadeOf(part->getDisplayedColor(), brightest) : 1.f;
                auto grey = GLubyte(shade * 255.f + 0.5f);
                spr->setColor({grey, grey, grey});
            }
        }

        void visit() override {
            if (this->isVisible()) this->lineUp();
            CCNodeRGBA::visit();
        }
    };

    bool sameParts(skins::Silhouette const& outline, std::vector<CCSprite*> const& parts) {
        if (outline.parts.size() != parts.size()) return false;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (outline.parts[i].tag != parts[i]->getTag()) return false;
        }
        return true;
    }

    // Robots and spiders are many animated parts in a sprite batch, and a batch can't draw a
    // sprite with another texture. So the robot or spider is hidden and the photo goes next to it.
    struct StandIn {
        Ref<CCSprite> body;
        bool wasVisible = false;
        Ref<PieceLayer> layer;

        bool active() const {
            return layer.data() != nullptr;
        }

        // A photo cut to the robot's own outline goes on in pieces, one per part, so it moves like
        // the robot does. Any other photo is centred on `worldCentre`, `worldSide` across, and
        // rides on the head.
        void show(GJRobotSprite* robot, IconType mode, int id, skins::PhotoArt const& art, CCPoint worldCentre, float worldSide) {
            if (!robot || !art.texture) return;
            CCNode* sibling = robot;
            if (auto batch = robot->getBatchNode()) sibling = batch;
            auto parent = sibling->getParent();
            auto pieces = PieceLayer::create();
            if (!parent || !pieces) return;

            auto parts = skins::robotParts(robot);
            if (art.side > 0.f && art.outline) {
                auto& outline = *art.outline;
                if (sameParts(outline, parts) && art.pieces.size() == parts.size()) {
                    for (size_t i = 0; i < parts.size(); ++i) {
                        auto tex = art.pieces[i];
                        if (!tex) continue;
                        auto base = CCAffineTransformConcat(squareAt(outline.centre, outline.side, tex), outline.parts[i].toPart);
                        pieces->add(parts[i], base, true, tex);
                    }
                }
                // no parts to follow: the whole photo on the whole robot
                if (pieces->empty()) pieces->add(robot, squareAt(outline.centre, outline.side, art.texture), false, art.texture);
            }
            else {
                float scale = worldScale(robot);
                if (scale <= 0.f || worldSide <= 0.f) return;
                auto base = squareAt(robot->convertToNodeSpace(worldCentre), worldSide / scale, art.texture);
                auto outline = skins::iconSilhouette(mode, id);
                if (outline && sameParts(*outline, parts) && outline->head >= 0 && size_t(outline->head) < parts.size()) {
                    auto& head = outline->parts[outline->head];
                    pieces->add(parts[outline->head], CCAffineTransformConcat(base, head.toPart), true, art.texture);
                }
                else {
                    pieces->add(robot, base, false, art.texture);
                }
            }
            if (pieces->empty()) return;

            body = robot;
            wasVisible = robot->isVisible();
            robot->setVisible(false);
            pieces->setID("photo-icon"_spr);
            pieces->setOpacity(robot->getOpacity());
            parent->addChild(pieces, sibling->getZOrder() + 1);
            layer = pieces;
        }

        void setOpacity(GLubyte opacity) {
            if (layer) layer->setOpacity(opacity);
        }

        void undo() {
            if (layer) layer->removeFromParent();
            if (body) body->setVisible(wasVisible);
            layer = nullptr;
            body = nullptr;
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

    void standIn(IconType mode, GJRobotSprite* body, CCNode* batch) {
        auto f = m_fields.self();
        if (f->parts.active() || !body || !body->isVisible() || (batch && !batch->isVisible())) return;
        auto photo = skins::activePhoto(mode);
        if (photo.empty()) return;
        int id = GameManager::sharedState()->activeIconForType(mode);
        if (auto it = f->ids.find(int(mode)); it != f->ids.end()) id = it->second;
        auto art = skins::photoArt(photo, mode, id);
        if (!art.texture) return;
        auto centre = this->convertToWorldSpace(this->getAnchorPointInPoints());
        f->parts.show(body, mode, id, art, centre, photoWorldSide(m_iconSprite, body));
        if (f->parts.active()) this->logShown(photo, mode);
    }

    // Traces the outline of each icon you have a photo for, so switching gamemodes mid-level
    // doesn't have to.
    void prepareOutlines() {
        auto gm = GameManager::sharedState();
        for (auto mode : skins::photoModes()) {
            auto photo = skins::activePhoto(mode);
            if (photo.empty()) continue;
            int id = gm->activeIconForType(mode);
            skins::photoArt(photo, mode, id);
            // robot and spider photos follow the parts, whatever their shape
            if (isPartsMode(mode)) skins::iconSilhouette(mode, id);
        }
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
        if (f->parts.active()) f->parts.setOpacity(opacity);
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
            GJRobotSprite* body = f->type == IconType::Robot ? m_robotSprite : m_spiderSprite;
            if (!body || !body->isVisible()) {
                this->retryPhoto();
                return;
            }
            f->retries = 0;
            auto art = skins::photoArt(photo, f->type, f->id);
            if (!art.texture) return;
            auto centre = m_firstLayer->getParent()
                ? m_firstLayer->getParent()->convertToWorldSpace(m_firstLayer->getPosition())
                : this->convertToWorldSpace(this->getAnchorPointInPoints());
            f->parts.show(body, f->type, f->id, art, centre, photoWorldSide(m_firstLayer, body));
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
