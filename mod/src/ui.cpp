// The "Photos" button in the icon kit, the photo icon manager, and the photo editor.

#include "photos.hpp"
#include "silhouette.hpp"

#include <Geode/modify/GJGarageLayer.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <algorithm>
#include <functional>
#include <optional>

using namespace geode::prelude;

namespace {
    ButtonSprite* smallButton(char const* text) {
        return ButtonSprite::create(text, 90, true, "goldFont.fnt", "GJ_button_04.png", 28.f, .55f);
    }
}

// Paint your own shape over the photo with a finger or the mouse. What you paint is kept, the rest
// is cut off. The last shape you drew is remembered for next time.
class DrawShapePopup : public Popup {
protected:
    static constexpr int SIZE = skins::ICON_SIZE;
    static constexpr float CANVAS = 190.f;  // on screen, in points
    static constexpr size_t MAX_UNDO = 30;

    skins::Pixels m_photo;  // the photo as cropped in the editor, SIZE square
    std::vector<float> m_cover;
    std::vector<std::vector<float>> m_undo;
    std::function<void()> m_onDone;
    CCSprite* m_canvas = nullptr;
    ButtonSprite* m_drawButton = nullptr;
    ButtonSprite* m_eraseButton = nullptr;
    CCTouch* m_touch = nullptr;
    CCPoint m_last;
    bool m_erase = false;
    float m_brush = 7.f;  // radius, in shape pixels
    bool m_dirty = true;

    void addButton(CCNode* spr, CCPoint offset, geode::Function<void(CCMenuItemSpriteExtra*)> callback) {
        m_buttonMenu->addChildAtPosition(CCMenuItemExt::createSpriteExtra(spr, std::move(callback)), Anchor::Center, offset);
    }

    bool init(skins::Pixels photo, std::function<void()> onDone) {
        if (!Popup::init(400.f, 280.f)) return false;
        this->setTitle("Draw a shape");
        m_photo = std::move(photo);
        m_onDone = std::move(onDone);
        if (auto drawn = skins::drawnShape()) m_cover = drawn->cover;
        if (m_cover.size() != size_t(SIZE) * SIZE) m_cover.assign(size_t(SIZE) * SIZE, 0.f);

        auto backdrop = CCScale9Sprite::create("square02b_001.png", {0.f, 0.f, 80.f, 80.f});
        backdrop->setContentSize({CANVAS + 10.f, CANVAS + 10.f});
        backdrop->setColor({0, 0, 0});
        backdrop->setOpacity(90);
        m_mainLayer->addChildAtPosition(backdrop, Anchor::Left, {110.f, -2.f});

        auto hint = CCLabelBMFont::create("Paint over the photo. The faded part gets cut off.", "chatFont.fnt");
        hint->limitLabelWidth(CANVAS + 10.f, .6f, .2f);
        m_mainLayer->addChildAtPosition(hint, Anchor::Left, {110.f, -113.f});

        m_drawButton = smallButton("Draw");
        this->addButton(m_drawButton, {60.f, 78.f}, [this](CCMenuItemSpriteExtra*) { this->setErase(false); });
        m_eraseButton = smallButton("Erase");
        this->addButton(m_eraseButton, {150.f, 78.f}, [this](CCMenuItemSpriteExtra*) { this->setErase(true); });
        this->setErase(false);

        auto sizeText = CCLabelBMFont::create("Brush size", "goldFont.fnt");
        sizeText->setScale(.45f);
        m_mainLayer->addChildAtPosition(sizeText, Anchor::Center, {105.f, 48.f});
        auto slider = ::Slider::create(this, menu_selector(DrawShapePopup::onBrush), .65f);
        slider->setValue((m_brush - 2.f) / 18.f);
        m_mainLayer->addChildAtPosition(slider, Anchor::Center, {105.f, 33.f});

        this->addButton(smallButton("Undo"), {60.f, -10.f}, [this](CCMenuItemSpriteExtra*) {
            if (m_undo.empty()) return;
            m_cover = std::move(m_undo.back());
            m_undo.pop_back();
            m_dirty = true;
        });
        this->addButton(smallButton("Clear"), {150.f, -10.f}, [this](CCMenuItemSpriteExtra*) {
            this->change([](float) { return 0.f; });
        });
        this->addButton(smallButton("Fill"), {60.f, -44.f}, [this](CCMenuItemSpriteExtra*) {
            this->change([](float) { return 1.f; });
        });
        this->addButton(smallButton("Invert"), {150.f, -44.f}, [this](CCMenuItemSpriteExtra*) {
            this->change([](float v) { return 1.f - v; });
        });
        this->addButton(
            ButtonSprite::create("Done", "goldFont.fnt", "GJ_button_01.png", .8f), {105.f, -95.f},
            [this](CCMenuItemSpriteExtra*) { this->onDone(); }
        );

        this->redraw();
        this->scheduleUpdate();
        return true;
    }

    void setErase(bool erase) {
        m_erase = erase;
        m_drawButton->updateBGImage(erase ? "GJ_button_04.png" : "GJ_button_01.png");
        m_eraseButton->updateBGImage(erase ? "GJ_button_01.png" : "GJ_button_04.png");
    }

    void onBrush(CCObject* sender) {
        m_brush = 2.f + static_cast<::SliderThumb*>(sender)->getValue() * 18.f;
    }

    void pushUndo() {
        m_undo.push_back(m_cover);
        if (m_undo.size() > MAX_UNDO) m_undo.erase(m_undo.begin());
    }

    void change(float (*fn)(float)) {
        this->pushUndo();
        for (auto& v : m_cover) v = fn(v);
        m_dirty = true;
    }

    // Paints (or erases) a line from `a` to `b`, in shape pixels, with a soft edge.
    void paint(CCPoint a, CCPoint b) {
        float r = m_brush;
        int x0 = std::max(0, int(std::floor(std::min(a.x, b.x) - r - 1.f)));
        int x1 = std::min(SIZE - 1, int(std::ceil(std::max(a.x, b.x) + r + 1.f)));
        int y0 = std::max(0, int(std::floor(std::min(a.y, b.y) - r - 1.f)));
        int y1 = std::min(SIZE - 1, int(std::ceil(std::max(a.y, b.y) + r + 1.f)));
        float ex = b.x - a.x, ey = b.y - a.y, len2 = ex * ex + ey * ey;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float px = x + .5f - a.x, py = y + .5f - a.y;
                float h = len2 > 0.f ? std::clamp((px * ex + py * ey) / len2, 0.f, 1.f) : 0.f;
                float c = std::clamp(r - std::hypot(px - ex * h, py - ey * h) + .5f, 0.f, 1.f);
                if (c <= 0.f) continue;
                float& v = m_cover[size_t(y) * SIZE + x];
                v = m_erase ? std::min(v, 1.f - c) : std::max(v, c);
            }
        }
        m_dirty = true;
    }

    // Where a touch is on the canvas, in shape pixels (top row first).
    std::optional<CCPoint> canvasPoint(CCTouch* touch, bool insideOnly) {
        if (!m_canvas) return std::nullopt;
        auto local = m_canvas->convertToNodeSpace(touch->getLocation());
        auto size = m_canvas->getContentSize();
        if (size.width <= 0.f || size.height <= 0.f) return std::nullopt;
        CCPoint p{local.x / size.width * SIZE, (1.f - local.y / size.height) * SIZE};
        if (insideOnly && (p.x < 0.f || p.y < 0.f || p.x > SIZE || p.y > SIZE)) return std::nullopt;
        return p;
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent* event) override {
        if (!m_touch) {
            if (auto p = this->canvasPoint(touch, true)) {
                m_touch = touch;
                this->pushUndo();
                this->paint(*p, *p);
                m_last = *p;
                return true;
            }
        }
        return Popup::ccTouchBegan(touch, event);
    }

    void ccTouchMoved(CCTouch* touch, CCEvent* event) override {
        if (touch != m_touch) return Popup::ccTouchMoved(touch, event);
        if (auto p = this->canvasPoint(touch, false)) {
            this->paint(m_last, *p);
            m_last = *p;
        }
    }

    void ccTouchEnded(CCTouch* touch, CCEvent* event) override {
        if (touch == m_touch) {
            m_touch = nullptr;
            return;
        }
        Popup::ccTouchEnded(touch, event);
    }

    void ccTouchCancelled(CCTouch* touch, CCEvent* event) override {
        if (touch == m_touch) {
            m_touch = nullptr;
            return;
        }
        Popup::ccTouchCancelled(touch, event);
    }

    void update(float) override {
        if (m_dirty) this->redraw();
    }

    // The photo, faded outside the shape, with the shape's edge in yellow.
    void redraw() {
        m_dirty = false;
        skins::Pixels out{SIZE, SIZE, std::vector<uint8_t>(size_t(SIZE) * SIZE * 4, 0)};
        auto inside = [&](int x, int y) {
            return x >= 0 && y >= 0 && x < SIZE && y < SIZE && m_cover[size_t(y) * SIZE + x] >= .5f;
        };
        for (int y = 0; y < SIZE; ++y) {
            for (int x = 0; x < SIZE; ++x) {
                size_t i = size_t(y) * SIZE + x;
                auto dst = &out.rgba[i * 4];
                if (inside(x, y) && !(inside(x - 1, y) && inside(x + 1, y) && inside(x, y - 1) && inside(x, y + 1))) {
                    dst[0] = 255, dst[1] = 220, dst[2] = 0, dst[3] = 255;
                    continue;
                }
                float c = m_cover[i];
                auto src = &m_photo.rgba[i * 4];
                float lit = .4f + .6f * c;
                for (int k = 0; k < 3; ++k) dst[k] = uint8_t(src[k] * lit);
                dst[3] = uint8_t(src[3] * (.3f + .7f * c));
            }
        }
        auto tex = skins::PixelTexture::create(std::move(out));
        if (!tex) return;
        if (!m_canvas) {
            m_canvas = CCSprite::createWithTexture(tex);
            m_canvas->setScale(CANVAS / m_canvas->getContentSize().width);
            m_mainLayer->addChildAtPosition(m_canvas, Anchor::Left, {110.f, -2.f});
        }
        else {
            m_canvas->setTexture(tex);
        }
    }

    void onDone() {
        bool any = std::any_of(m_cover.begin(), m_cover.end(), [](float v) { return v >= .5f; });
        if (!any) {
            Notification::create("Paint a shape first (or tap Fill)", NotificationIcon::Info)->show();
            return;
        }
        skins::setDrawnShape(m_cover);
        if (m_onDone) m_onDone();
        this->onClose(nullptr);
    }

public:
    static DrawShapePopup* create(skins::Pixels photo, std::function<void()> onDone) {
        auto ret = new DrawShapePopup();
        if (ret->init(std::move(photo), std::move(onDone))) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

// Every icon in the game, one gamemode per tab. Tapping one picks it.
class IconPickerPopup : public Popup {
protected:
    IconType m_mode = IconType::Cube;
    IconType m_pickedMode = IconType::Cube;
    int m_picked = 1;
    int m_page = 0;
    std::function<void(IconType, int)> m_onPick;
    CCMenu* m_content = nullptr;
    CCNode* m_labels = nullptr;

    static constexpr int COLUMNS = 8;
    static constexpr int ROWS = 4;
    static constexpr int PER_PAGE = COLUMNS * ROWS;

    bool init(IconType mode, int id, std::function<void(IconType, int)> onPick) {
        if (!Popup::init(440.f, 280.f)) return false;
        this->setTitle("Pick an icon to use as the shape");
        m_mode = m_pickedMode = mode;
        m_picked = id;
        m_page = std::max(0, id - 1) / PER_PAGE;
        m_onPick = std::move(onPick);

        m_content = CCMenu::create();
        m_content->ignoreAnchorPointForPosition(false);
        m_content->setContentSize(m_size);
        m_mainLayer->addChildAtPosition(m_content, Anchor::Center);

        m_labels = CCNode::create();
        m_labels->setContentSize(m_size);
        m_labels->setAnchorPoint({.5f, .5f});
        m_mainLayer->addChildAtPosition(m_labels, Anchor::Center);

        this->refresh();
        return true;
    }

    void addButton(CCNode* spr, Anchor anchor, CCPoint offset, geode::Function<void(CCMenuItemSpriteExtra*)> callback) {
        m_content->addChildAtPosition(CCMenuItemExt::createSpriteExtra(spr, std::move(callback)), anchor, offset);
    }

    void refresh() {
        m_content->removeAllChildren();
        m_labels->removeAllChildren();
        auto gm = GameManager::sharedState();
        auto const& modes = skins::photoModes();

        float tabGap = 46.f;
        float firstX = -tabGap * float(modes.size() - 1) / 2.f;
        for (size_t i = 0; i < modes.size(); ++i) {
            auto mode = modes[i];
            auto spr = ButtonSprite::create(
                skins::modeName(mode), 42, true, "bigFont.fnt", mode == m_mode ? "GJ_button_01.png" : "GJ_button_04.png",
                24.f, .4f
            );
            this->addButton(spr, Anchor::Top, {firstX + tabGap * float(i), -48.f}, [this, mode](CCMenuItemSpriteExtra*) {
                if (mode == m_mode) return;
                m_mode = mode;
                m_page = mode == m_pickedMode ? std::max(0, m_picked - 1) / PER_PAGE : 0;
                this->refreshSoon();
            });
        }

        int count = std::max(0, gm->countForType(m_mode));
        int pages = std::max(1, (count + PER_PAGE - 1) / PER_PAGE);
        m_page = std::clamp(m_page, 0, pages - 1);
        auto unlock = gm->iconTypeToUnlockType(m_mode);
        for (int i = 0; i < PER_PAGE; ++i) {
            int id = m_page * PER_PAGE + i + 1;
            if (id > count) break;
            int col = i % COLUMNS, row = i / COLUMNS;
            CCPoint offset{(col - (COLUMNS - 1) / 2.f) * 46.f, 50.f - row * 44.f};
            m_content->addChildAtPosition(this->iconButton(unlock, id), Anchor::Center, offset);
        }

        if (pages > 1) {
            auto left = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            left->setScale(.6f);
            this->addButton(left, Anchor::Left, {22.f, -14.f}, [this, pages](CCMenuItemSpriteExtra*) {
                m_page = (m_page + pages - 1) % pages;
                this->refreshSoon();
            });
            auto right = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            right->setFlipX(true);
            right->setScale(.6f);
            this->addButton(right, Anchor::Right, {-22.f, -14.f}, [this, pages](CCMenuItemSpriteExtra*) {
                m_page = (m_page + 1) % pages;
                this->refreshSoon();
            });
        }
        auto status = fmt::format("{}: {} icons, page {}/{}", skins::modeName(m_mode), count, m_page + 1, pages);
        auto label = CCLabelBMFont::create(status.c_str(), "chatFont.fnt");
        label->limitLabelWidth(300.f, .65f, .2f);
        m_labels->addChildAtPosition(label, Anchor::Bottom, {0.f, 16.f});
    }

    CCNode* iconButton(UnlockType unlock, int id) {
        bool picked = m_mode == m_pickedMode && id == m_picked;
        auto cell = CCSprite::create();
        cell->setContentSize({40.f, 40.f});
        auto frame = CCScale9Sprite::create("square02b_001.png", {0.f, 0.f, 80.f, 80.f});
        frame->setContentSize({40.f, 40.f});
        frame->setColor(picked ? ccColor3B{90, 255, 90} : ccColor3B{0, 0, 0});
        frame->setOpacity(picked ? 150 : 60);
        frame->setPosition({20.f, 20.f});
        cell->addChild(frame);
        if (auto icon = GJItemIcon::createBrowserItem(unlock, id)) {
            icon->setScale(.8f);
            icon->setPosition({20.f, 20.f});
            cell->addChild(icon);
        }
        return CCMenuItemExt::createSpriteExtra(cell, [this, id](CCMenuItemSpriteExtra*) {
            if (m_onPick) m_onPick(m_mode, id);
            this->onClose(nullptr);
        });
    }

    // rebuilding removes the button that was just tapped, so wait until its tap has finished
    void refreshSoon() {
        this->scheduleOnce(schedule_selector(IconPickerPopup::onRefresh), 0.f);
    }

    void onRefresh(float) {
        this->refresh();
    }

public:
    static IconPickerPopup* create(IconType mode, int id, std::function<void(IconType, int)> onPick) {
        auto ret = new IconPickerPopup();
        if (ret->init(mode, id, std::move(onPick))) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

class PhotoEditorPopup : public Popup {
protected:
    skins::Pixels m_source;
    skins::IconEdit m_edit;
    IconType m_mode = IconType::Cube;
    std::function<void()> m_onSaved;
    CCSprite* m_preview = nullptr;
    TextInput* m_name = nullptr;
    ButtonSprite* m_shapeLabel = nullptr;
    ButtonSprite* m_outlineLabel = nullptr;
    // "Pick icon" or "Draw shape", for the shapes that have one
    ButtonSprite* m_shapeTool = nullptr;
    CCMenuItemSpriteExtra* m_shapeToolItem = nullptr;
    CCLabelBMFont* m_shapeNote = nullptr;
    bool m_dirty = true;

    void addButton(ButtonSprite* spr, CCPoint offset, geode::Function<void(CCMenuItemSpriteExtra*)> callback) {
        m_buttonMenu->addChildAtPosition(CCMenuItemExt::createSpriteExtra(spr, std::move(callback)), Anchor::Center, offset);
    }

    void addSlider(char const* label, CCPoint offset, SEL_MenuHandler callback, float value) {
        auto text = CCLabelBMFont::create(label, "goldFont.fnt");
        text->setScale(.45f);
        m_mainLayer->addChildAtPosition(text, Anchor::Center, offset + CCPoint(0.f, 15.f));
        auto slider = ::Slider::create(this, callback, .65f);
        slider->setValue(value);
        m_mainLayer->addChildAtPosition(slider, Anchor::Center, offset);
    }

    bool init(skins::Pixels source, IconType mode, std::string const& name, std::function<void()> onSaved) {
        if (!Popup::init(420.f, 270.f)) return false;
        m_source = std::move(source);
        m_mode = mode;
        m_onSaved = std::move(onSaved);
        // Any icon starts from the icon you have equipped
        m_edit.iconMode = mode;
        m_edit.iconId = std::max(1, GameManager::sharedState()->activeIconForType(mode));
        this->setTitle(fmt::format("New {} photo icon", skins::modeName(mode)));

        // preview on the left
        auto backdrop = CCScale9Sprite::create("square02b_001.png", {0.f, 0.f, 80.f, 80.f});
        backdrop->setContentSize({136.f, 136.f});
        backdrop->setColor({0, 0, 0});
        backdrop->setOpacity(90);
        m_mainLayer->addChildAtPosition(backdrop, Anchor::Left, {95.f, 12.f});

        m_name = TextInput::create(150.f, "Name", "bigFont.fnt");
        m_name->setMaxCharCount(24);
        m_name->setFilter("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_");
        m_name->setString(name);
        m_mainLayer->addChildAtPosition(m_name, Anchor::Left, {95.f, -82.f});

        m_shapeNote = CCLabelBMFont::create("", "chatFont.fnt");
        m_mainLayer->addChildAtPosition(m_shapeNote, Anchor::Left, {95.f, -61.f});

        // controls on the right
        this->addSlider("Zoom", {85.f, 72.f}, menu_selector(PhotoEditorPopup::onZoom), 0.f);
        this->addSlider("Move left / right", {85.f, 34.f}, menu_selector(PhotoEditorPopup::onPanX), .5f);
        this->addSlider("Move down / up", {85.f, -4.f}, menu_selector(PhotoEditorPopup::onPanY), .5f);

        this->addButton(smallButton("Rotate"), {35.f, -40.f}, [this](CCMenuItemSpriteExtra*) {
            m_edit.rotation = (m_edit.rotation + 1) % 4;
            m_dirty = true;
        });
        this->addButton(smallButton("Flip"), {135.f, -40.f}, [this](CCMenuItemSpriteExtra*) {
            m_edit.flip = !m_edit.flip;
            m_dirty = true;
        });

        // the shape button steps forward through the shapes, the arrow next to it steps back
        m_shapeLabel = smallButton(skins::shapeName(m_edit.shape));
        this->addButton(m_shapeLabel, {35.f, -74.f}, [this](CCMenuItemSpriteExtra*) { this->cycleShape(1); });
        auto back = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        back->setScale(.45f);
        m_buttonMenu->addChildAtPosition(
            CCMenuItemExt::createSpriteExtra(back, [this](CCMenuItemSpriteExtra*) { this->cycleShape(-1); }),
            Anchor::Center, {-24.f, -74.f}
        );
        m_outlineLabel = smallButton(m_edit.outline ? "Outline" : "No outline");
        this->addButton(m_outlineLabel, {135.f, -74.f}, [this](CCMenuItemSpriteExtra*) {
            m_edit.outline = !m_edit.outline;
            m_outlineLabel->setString(m_edit.outline ? "Outline" : "No outline");
            m_dirty = true;
        });

        m_shapeTool = smallButton("Pick icon");
        m_shapeToolItem = CCMenuItemExt::createSpriteExtra(m_shapeTool, [this](CCMenuItemSpriteExtra*) { this->onShapeTool(); });
        m_buttonMenu->addChildAtPosition(m_shapeToolItem, Anchor::Bottom, {35.f, 24.f});

        auto save = CCMenuItemExt::createSpriteExtra(
            ButtonSprite::create("Save", "goldFont.fnt", "GJ_button_01.png", .7f),
            [this](CCMenuItemSpriteExtra*) { this->onSave(); }
        );
        m_buttonMenu->addChildAtPosition(save, Anchor::Bottom, {135.f, 24.f});
        this->updateShapeControls();

        // the preview redraws at most once per frame, however fast the sliders move
        this->scheduleUpdate();
        return true;
    }

    void cycleShape(int step) {
        auto const& shapes = skins::shapeChoices();
        int count = int(shapes.size());
        auto it = std::find(shapes.begin(), shapes.end(), m_edit.shape);
        int index = it == shapes.end() ? 0 : int(it - shapes.begin());
        m_edit.shape = shapes[((index + step) % count + count) % count];
        m_shapeLabel->setString(skins::shapeName(m_edit.shape));
        m_dirty = true;
        this->updateShapeControls();
    }

    // the Pick icon / Draw shape button, and what the shape is cut from
    void updateShapeControls() {
        bool picks = m_edit.shape == skins::Shape::AnyIcon;
        bool draws = m_edit.shape == skins::Shape::Drawn;
        m_shapeToolItem->setVisible(picks || draws);
        m_shapeToolItem->setEnabled(picks || draws);
        m_shapeTool->setString(picks ? "Pick icon" : "Draw shape");

        std::string note;
        if (picks) note = fmt::format("Shape: {} {}", skins::modeName(m_edit.iconMode), m_edit.iconId);
        else if (draws && !skins::drawnShape()) note = "Tap Draw shape to draw one";
        m_shapeNote->setString(note.c_str());
        m_shapeNote->limitLabelWidth(130.f, .55f, .2f);
    }

    void onShapeTool() {
        Ref<PhotoEditorPopup> self = this;
        if (m_edit.shape == skins::Shape::AnyIcon) {
            auto picker = IconPickerPopup::create(m_edit.iconMode, m_edit.iconId, [self](IconType mode, int id) {
                self->m_edit.iconMode = mode;
                self->m_edit.iconId = id;
                self->m_dirty = true;
                self->updateShapeControls();
            });
            if (picker) picker->show();
        }
        else if (m_edit.shape == skins::Shape::Drawn) {
            // drawn over the photo as it's cropped now
            auto edit = m_edit;
            edit.shape = skins::Shape::Square;
            edit.outline = false;
            auto pad = DrawShapePopup::create(skins::renderIcon(m_source, edit, skins::ICON_SIZE), [self] {
                self->m_dirty = true;
                self->updateShapeControls();
            });
            if (pad) pad->show();
        }
    }

    void update(float) override {
        if (m_dirty) this->render();
    }

    void render() {
        m_dirty = false;
        // "Gamemode" and "Base icon" preview cut to that icon of the gamemode this photo is being made for
        auto edit = m_edit;
        edit.shape = skins::resolveShape(m_edit.shape, m_mode);
        std::shared_ptr<skins::Mask const> mask;
        if (int icon = skins::outlineIcon(m_edit.shape, m_mode)) {
            if (auto outline = skins::iconSilhouette(m_mode, icon)) mask = std::shared_ptr<skins::Mask const>(outline, &outline->mask);
        }
        else {
            mask = skins::shapeMask(m_edit);
        }
        skins::Pixels px;
        if (m_edit.shape == skins::Shape::Drawn && !mask) {
            // nothing drawn yet: the whole photo, faded
            edit.shape = skins::Shape::Square;
            edit.outline = false;
            px = skins::renderIcon(m_source, edit, skins::ICON_SIZE);
            for (size_t i = 3; i < px.rgba.size(); i += 4) px.rgba[i] = uint8_t(px.rgba[i] * .3f);
        }
        else {
            px = skins::renderIcon(m_source, edit, skins::ICON_SIZE, mask.get());
        }
        auto tex = skins::PixelTexture::create(std::move(px));
        if (!tex) return;
        if (m_preview) m_preview->removeFromParent();
        m_preview = CCSprite::createWithTexture(tex);
        m_preview->setScale(120.f / m_preview->getContentSize().width);
        m_mainLayer->addChildAtPosition(m_preview, Anchor::Left, {95.f, 12.f});
    }

    void onZoom(CCObject* sender) {
        m_edit.zoom = 1.f + static_cast<::SliderThumb*>(sender)->getValue() * 4.f;
        m_dirty = true;
    }

    void onPanX(CCObject* sender) {
        m_edit.panX = static_cast<::SliderThumb*>(sender)->getValue() * 2.f - 1.f;
        m_dirty = true;
    }

    void onPanY(CCObject* sender) {
        m_edit.panY = static_cast<::SliderThumb*>(sender)->getValue() * 2.f - 1.f;
        m_dirty = true;
    }

    void onSave() {
        if (m_edit.shape == skins::Shape::Drawn && !skins::drawnShape()) {
            Notification::create("Draw a shape first: tap Draw shape", NotificationIcon::Info)->show();
            return;
        }
        auto saved = skins::addPhoto(m_source, m_edit, std::string(m_name->getString()));
        if (saved.isErr()) {
            Notification::create(fmt::format("Couldn't save the photo: {}", saved.unwrapErr()), NotificationIcon::Error)->show();
            return;
        }
        auto id = std::move(saved).unwrap();
        skins::assignPhoto(m_mode, id);
        auto message = fmt::format("\"{}\" is now your {}", id, skins::modeName(m_mode));
        if (m_edit.shape == skins::Shape::Gamemode) message += ". It takes the exact shape of your icon in each gamemode.";
        else if (m_edit.shape == skins::Shape::BaseIcon) message += ". It takes the shape of the first icon of each gamemode.";
        else if (m_edit.shape == skins::Shape::AnyIcon) {
            message += fmt::format(", in the shape of {} {}.", skins::modeName(m_edit.iconMode), m_edit.iconId);
        }
        else if (m_edit.shape == skins::Shape::Drawn) message += ", in the shape you drew.";
        Notification::create(message, NotificationIcon::Success)->show();
        if (m_onSaved) m_onSaved();
        this->onClose(nullptr);
    }

public:
    static PhotoEditorPopup* create(
        skins::Pixels source, IconType mode, std::string const& name, std::function<void()> onSaved
    ) {
        auto ret = new PhotoEditorPopup();
        if (ret->init(std::move(source), mode, name, std::move(onSaved))) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

class PhotoIconsPopup : public Popup {
protected:
    Ref<SimplePlayer> m_garagePlayer;
    IconType m_mode = IconType::Cube;
    int m_page = 0;
    bool m_deleteMode = false;
    CCMenu* m_content = nullptr;  // tabs, photos and buttons; rebuilt after every change
    CCNode* m_labels = nullptr;
    async::TaskHolder<file::PickResult> m_pick;

    static constexpr int COLUMNS = 5;
    static constexpr int PER_PAGE = 10;

    bool init(SimplePlayer* garagePlayer, IconType mode) {
        if (!Popup::init(460.f, 270.f)) return false;
        m_garagePlayer = garagePlayer;
        auto const& modes = skins::photoModes();
        m_mode = std::find(modes.begin(), modes.end(), mode) != modes.end() ? mode : IconType::Cube;
        this->setTitle("Photo Icons");

        m_content = CCMenu::create();
        m_content->ignoreAnchorPointForPosition(false);
        m_content->setContentSize(m_size);
        m_mainLayer->addChildAtPosition(m_content, Anchor::Center);

        m_labels = CCNode::create();
        m_labels->setContentSize(m_size);
        m_labels->setAnchorPoint({.5f, .5f});
        m_mainLayer->addChildAtPosition(m_labels, Anchor::Center);

        this->refresh();
        return true;
    }

    void addButton(CCNode* spr, Anchor anchor, CCPoint offset, geode::Function<void(CCMenuItemSpriteExtra*)> callback) {
        m_content->addChildAtPosition(CCMenuItemExt::createSpriteExtra(spr, std::move(callback)), anchor, offset);
    }

    void addLabel(std::string const& text, char const* font, float width, float scale, Anchor anchor, CCPoint offset) {
        auto label = CCLabelBMFont::create(text.c_str(), font);
        label->setAlignment(kCCTextAlignmentCenter);
        label->limitLabelWidth(width, scale, .2f);
        m_labels->addChildAtPosition(label, anchor, offset);
    }

    void refresh() {
        m_content->removeAllChildren();
        m_labels->removeAllChildren();
        auto const& modes = skins::photoModes();
        auto current = skins::assignedPhoto(m_mode);

        // one tab per gamemode; gold text = that gamemode already uses a photo
        float tabGap = 48.f;
        float firstX = -tabGap * float(modes.size() - 1) / 2.f;
        for (size_t i = 0; i < modes.size(); ++i) {
            auto mode = modes[i];
            auto spr = ButtonSprite::create(
                skins::modeName(mode), 44, true, skins::assignedPhoto(mode).empty() ? "bigFont.fnt" : "goldFont.fnt",
                mode == m_mode ? "GJ_button_01.png" : "GJ_button_04.png", 24.f, .4f
            );
            this->addButton(spr, Anchor::Top, {firstX + tabGap * float(i), -50.f}, [this, mode](CCMenuItemSpriteExtra*) {
                m_mode = mode;
                m_deleteMode = false;
                this->refreshSoon();
            });
        }

        std::string status;
        if (m_deleteMode) {
            status = "Tap a photo to delete it";
        }
        else if (current.empty()) {
            status = fmt::format("{}: your normal icon. Tap a photo to use it.", skins::modeName(m_mode));
        }
        else {
            status = fmt::format("{}: {}", skins::modeName(m_mode), current);
        }
        this->addLabel(status, "chatFont.fnt", 380.f, .7f, Anchor::Top, {0.f, -76.f});

        auto photos = skins::listPhotos();
        int pages = std::max(1, int((photos.size() + PER_PAGE - 1) / PER_PAGE));
        m_page = std::clamp(m_page, 0, pages - 1);

        if (photos.empty()) {
            this->addLabel(
                "No photos yet.\nTap Import Photo to pick one.\nOnly you can see photo icons.",
                "bigFont.fnt", 340.f, .45f, Anchor::Center, {0.f, 0.f}
            );
        }
        for (int i = 0; i < PER_PAGE; ++i) {
            size_t index = size_t(m_page) * PER_PAGE + size_t(i);
            if (index >= photos.size()) break;
            int col = i % COLUMNS, row = i / COLUMNS;
            CCPoint offset{(col - (COLUMNS - 1) / 2.f) * 66.f, 22.f - row * 66.f};
            m_content->addChildAtPosition(this->photoButton(photos[index], photos[index] == current), Anchor::Center, offset);
        }

        if (pages > 1) {
            auto left = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            left->setScale(.6f);
            this->addButton(left, Anchor::Left, {22.f, -8.f}, [this, pages](CCMenuItemSpriteExtra*) {
                m_page = (m_page + pages - 1) % pages;
                this->refreshSoon();
            });
            auto right = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            right->setFlipX(true);
            right->setScale(.6f);
            this->addButton(right, Anchor::Right, {-22.f, -8.f}, [this, pages](CCMenuItemSpriteExtra*) {
                m_page = (m_page + 1) % pages;
                this->refreshSoon();
            });
            this->addLabel(fmt::format("{}/{}", m_page + 1, pages), "chatFont.fnt", 40.f, .6f, Anchor::Right, {-22.f, -38.f});
        }

        this->addButton(
            ButtonSprite::create("Import Photo", "goldFont.fnt", "GJ_button_01.png", .55f), Anchor::Bottom, {-125.f, 22.f},
            [this](CCMenuItemSpriteExtra*) { this->onImport(); }
        );
        if (!current.empty()) {
            this->addButton(
                ButtonSprite::create("Normal Icon", "goldFont.fnt", "GJ_button_04.png", .55f), Anchor::Bottom, {20.f, 22.f},
                [this](CCMenuItemSpriteExtra*) {
                    skins::assignPhoto(m_mode, "");
                    this->changed();
                }
            );
        }
        if (!photos.empty()) {
            this->addButton(
                ButtonSprite::create(
                    m_deleteMode ? "Done" : "Delete", "goldFont.fnt", m_deleteMode ? "GJ_button_06.png" : "GJ_button_04.png", .55f
                ),
                Anchor::Bottom, {140.f, 22.f},
                [this](CCMenuItemSpriteExtra*) {
                    m_deleteMode = !m_deleteMode;
                    this->refreshSoon();
                }
            );
        }
    }

    CCNode* photoButton(std::string const& id, bool selected) {
        // an empty sprite is the container: menu items expect a node that has colour and opacity
        auto cell = CCSprite::create();
        cell->setContentSize({54.f, 54.f});

        auto frame = CCScale9Sprite::create("square02b_001.png", {0.f, 0.f, 80.f, 80.f});
        frame->setContentSize({54.f, 54.f});
        frame->setColor(
            m_deleteMode ? ccColor3B{255, 60, 60} : selected ? ccColor3B{90, 255, 90} : ccColor3B{0, 0, 0}
        );
        frame->setOpacity(selected || m_deleteMode ? 150 : 70);
        frame->setPosition({27.f, 27.f});
        cell->addChild(frame);

        // shown as it looks on the gamemode of the open tab
        if (auto tex = skins::photoTexture(id, m_mode)) {
            auto spr = CCSprite::createWithTexture(tex);
            spr->setScale(44.f / spr->getContentSize().width);
            spr->setPosition({27.f, 27.f});
            cell->addChild(spr);
        }

        auto name = CCLabelBMFont::create(id.c_str(), "chatFont.fnt");
        name->limitLabelWidth(60.f, .5f, .2f);
        name->setPosition({27.f, -7.f});
        cell->addChild(name);

        return CCMenuItemExt::createSpriteExtra(cell, [this, id](CCMenuItemSpriteExtra*) { this->onPhoto(id); });
    }

    void onPhoto(std::string const& id) {
        if (!m_deleteMode) {
            skins::assignPhoto(m_mode, id);
            this->changed();
            return;
        }
        Ref<PhotoIconsPopup> self = this;
        createQuickPopup(
            "Delete photo",
            fmt::format("Delete <cy>{}</c>? Gamemodes using it go back to your normal icon.", id),
            "Cancel", "Delete",
            [self, id](FLAlertLayer*, bool yes) {
                if (!yes) return;
                skins::deletePhoto(id);
                self->changed();
            }
        );
    }

    void onImport() {
        if (m_pick.isPending()) return;
        file::FilePickOptions options;
        options.filters.push_back({"Images", {"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.gif"}});
        m_pick.spawn(file::pick(file::PickMode::OpenFile, std::move(options)), [this](file::PickResult result) {
            if (result.isErr()) {
                Notification::create(
                    fmt::format("Couldn't open the file picker: {}", result.unwrapErr()), NotificationIcon::Error
                )->show();
                return;
            }
            auto path = std::move(result).unwrap();
            if (!path) return;  // cancelled

            auto image = skins::decodeImage(*path);
            if (image.isErr()) {
                FLAlertLayer::create("Can't use this photo", image.unwrapErr(), "OK")->show();
                return;
            }
#ifdef SKINS_GEODE_V6
            auto name = std::string(path->stem().value_or("Photo"));
#else
            auto name = utils::string::pathToString(path->stem());
#endif
            Ref<PhotoIconsPopup> self = this;
            auto editor = PhotoEditorPopup::create(
                std::move(image).unwrap(), m_mode, name, [self] { self->changed(); }
            );
            if (editor) editor->show();
        });
    }

    // a photo or assignment changed: redraw the icon kit preview and this list
    void changed() {
        if (m_garagePlayer) skins::refreshPhoto(m_garagePlayer);
        this->refreshSoon();
    }

    // rebuilding removes the button that was just tapped, so wait until its tap has finished
    void refreshSoon() {
        this->scheduleOnce(schedule_selector(PhotoIconsPopup::onRefresh), 0.f);
    }

    void onRefresh(float) {
        this->refresh();
    }

public:
    static PhotoIconsPopup* create(SimplePlayer* garagePlayer, IconType mode) {
        auto ret = new PhotoIconsPopup();
        if (ret->init(garagePlayer, mode)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
};

class $modify(PhotoGarageLayer, GJGarageLayer) {
    bool init() {
        if (!GJGarageLayer::init()) return false;
        skins::showPhotosOn(m_playerObject);

        auto spr = ButtonSprite::create("Photos", "goldFont.fnt", "GJ_button_01.png", .65f);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(PhotoGarageLayer::onPhotoIcons));
        btn->setID("photo-icons-button"_spr);
        // our own menu, so the button stays put whatever other mods do to the icon kit's menus
        auto menu = CCMenu::create();
        menu->setID("photo-icons-menu"_spr);
        menu->addChild(btn);
        menu->setPosition({spr->getScaledContentSize().width / 2.f + 8.f, 22.f});
        this->addChild(menu, 10);
        return true;
    }

    void onPhotoIcons(CCObject*) {
        if (auto popup = PhotoIconsPopup::create(m_playerObject, m_iconType)) popup->show();
    }
};
