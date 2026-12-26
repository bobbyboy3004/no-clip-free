#include <Geode/Geode.hpp>
#include <Geode/modify/EndLevelLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;

// Touching a hazard calls destroyPlayer on every physics step, so hits this
// close together are treated as one death.
static constexpr double SAME_HIT_GAP = 0.15;
// Staying inside something counts as another death every second.
static constexpr double STUCK_INTERVAL = 1.0;
// Keeps the red flash from strobing.
static constexpr double FLASH_INTERVAL = 0.4;

class $modify(NoclipPlayLayer, PlayLayer) {
    struct Fields {
        bool noclip = false;
        // True once noclip was used in this run, even if it was turned off
        // again. Nothing is saved until the level restarts from the beginning.
        bool unsaved = false;
        int deaths = 0;
        double clock = 0.0;
        double lastHit = -10.0;
        double lastDeath = -10.0;
        double lastFlash = -10.0;
        CCLabelBMFont* counter = nullptr;
        CCLabelBMFont* status = nullptr;
        CCLayerColor* flash = nullptr;
    };

    bool isNoclipOn() {
        return m_fields->noclip;
    }

    bool isUnsaved() {
        return m_fields->unsaved;
    }

    int wouldHaveDied() {
        return m_fields->deaths;
    }

    void setNoclip(bool on) {
        m_fields->noclip = on;
        if (on) {
            m_fields->unsaved = true;
        }
        this->updateCounter();
    }

    void createOverlay() {
        auto fields = m_fields.self();
        if (fields->counter) return;

        auto win = CCDirector::get()->getWinSize();
        auto corner = Mod::get()->getSettingValue<std::string>("counter-corner");
        bool right = corner.ends_with("Right");
        bool bottom = corner.starts_with("Bottom");

        fields->flash = CCLayerColor::create({ 255, 0, 0, 0 }, win.width, win.height);
        fields->flash->setID("death-flash"_spr);
        this->addChild(fields->flash, 1000);

        float x = right ? win.width - 6.f : 6.f;
        float y = bottom ? 20.f : win.height - 5.f;
        CCPoint anchor = { right ? 1.f : 0.f, 1.f };

        fields->counter = CCLabelBMFont::create("", "bigFont.fnt");
        fields->counter->setAnchorPoint(anchor);
        fields->counter->setPosition({ x, bottom ? y + 9.f : y });
        fields->counter->setScale(0.4f);
        fields->counter->setID("death-counter"_spr);
        this->addChild(fields->counter, 1001);

        fields->status = CCLabelBMFont::create("", "bigFont.fnt");
        fields->status->setAnchorPoint(anchor);
        fields->status->setPosition({ x, bottom ? y - 5.f : y - 15.f });
        fields->status->setScale(0.25f);
        fields->status->setOpacity(170);
        fields->status->setID("noclip-status"_spr);
        this->addChild(fields->status, 1001);
    }

    void updateCounter() {
        this->createOverlay();
        auto fields = m_fields.self();

        fields->counter->setVisible(fields->unsaved);
        fields->status->setVisible(fields->unsaved);
        fields->counter->setString(
            fmt::format("Would have died: {}", fields->deaths).c_str()
        );
        fields->counter->setColor(
            fields->deaths > 0 ? ccColor3B { 255, 90, 90 } : ccColor3B { 255, 255, 255 }
        );
        fields->status->setString(
            fields->noclip ? "Noclip on - not saving" : "Noclip off - restart to save again"
        );
    }

    void registerHit() {
        auto fields = m_fields.self();
        double now = fields->clock;
        bool newHit = now - fields->lastHit > SAME_HIT_GAP;
        fields->lastHit = now;
        if (!newHit && now - fields->lastDeath < STUCK_INTERVAL) return;

        fields->lastDeath = now;
        fields->deaths += 1;
        this->updateCounter();

        fields->counter->stopAllActions();
        fields->counter->setScale(0.52f);
        fields->counter->runAction(CCScaleTo::create(0.2f, 0.4f));

        auto strength = Mod::get()->getSettingValue<int64_t>("flash-strength");
        if (strength > 0 && now - fields->lastFlash >= FLASH_INTERVAL) {
            fields->lastFlash = now;
            fields->flash->stopAllActions();
            fields->flash->setOpacity(static_cast<GLubyte>(strength * 255 / 100));
            fields->flash->runAction(CCFadeTo::create(0.35f, 0));
        }
    }

    void postUpdate(float dt) {
        m_fields->clock += dt;
        PlayLayer::postUpdate(dt);
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // The game "kills" the player with a hidden spike at the start of a
        // level as a cheat check. That one always has to go through.
        bool isCheatCheck = object && object == m_anticheatSpike;

        if (!m_fields->unsaved || isCheatCheck) {
            PlayLayer::destroyPlayer(player, object);
            return;
        }

        if (m_fields->noclip) {
            if (!m_hasCompletedLevel && !m_levelEndAnimationStarted) {
                this->registerHit();
            }
            return;
        }

        // Noclip was turned off mid-run: die normally, without a new best.
        bool testMode = m_isTestMode;
        m_isTestMode = true;
        PlayLayer::destroyPlayer(player, object);
        m_isTestMode = testMode;
    }

    void resetLevel() {
        // With no checkpoint to go back to, this is a fresh run.
        bool fresh = !m_checkpointArray || m_checkpointArray->count() == 0;

        PlayLayer::resetLevel();

        auto fields = m_fields.self();
        fields->lastHit = -10.0;
        fields->lastDeath = -10.0;
        fields->lastFlash = -10.0;
        fields->clock = 0.0;
        if (fresh) {
            fields->deaths = 0;
            fields->unsaved = fields->noclip;
        }
        if (fields->counter) {
            this->updateCounter();
        }
    }

    void levelComplete() {
        if (!m_fields->unsaved) {
            PlayLayer::levelComplete();
            return;
        }
        // Test mode is what the game uses for start positions: the level ends
        // as usual, but gives no completion, stars, orbs or coins.
        bool testMode = m_isTestMode;
        m_isTestMode = true;
        PlayLayer::levelComplete();
        m_isTestMode = testMode;
    }

    // Saved checkpoints in platformer levels
    void writePersistentSave() {
        if (!m_fields->unsaved) {
            PlayLayer::writePersistentSave();
        }
    }
};

// Second safety net: never write a percentage from a noclip run.
class $modify(GJGameLevel) {
    void savePercentage(int percent, bool isPracticeMode, int clicks, int attempts, bool isChkValid) {
        auto playLayer = static_cast<NoclipPlayLayer*>(PlayLayer::get());
        if (playLayer && playLayer->m_level == this && playLayer->isUnsaved()) return;
        GJGameLevel::savePercentage(percent, isPracticeMode, clicks, attempts, isChkValid);
    }
};

static ButtonSprite* createNoclipSprite(bool on) {
    auto sprite = ButtonSprite::create(
        on ? "Noclip: ON" : "Noclip: OFF", "bigFont.fnt", "GJ_button_06.png", 0.8f
    );
    sprite->setScale(0.6f);
    return sprite;
}

class $modify(PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        auto playLayer = static_cast<NoclipPlayLayer*>(PlayLayer::get());
        if (!playLayer) return;

        auto win = CCDirector::get()->getWinSize();
        auto button = CCMenuItemExt::createSpriteExtra(
            createNoclipSprite(playLayer->isNoclipOn()),
            [](CCMenuItemSpriteExtra* sender) {
                auto playLayer = static_cast<NoclipPlayLayer*>(PlayLayer::get());
                if (!playLayer) return;
                playLayer->setNoclip(!playLayer->isNoclipOn());
                sender->setNormalImage(createNoclipSprite(playLayer->isNoclipOn()));
                sender->updateSprite();
            }
        );
        button->setID("noclip-button"_spr);

        // Sits on the top edge of the pause menu, above the level name
        auto menu = CCMenu::create();
        menu->setPosition({ win.width / 2, win.height - 13.f });
        menu->setID("noclip-menu"_spr);
        menu->addChild(button);
        this->addChild(menu, 20);
    }
};

class $modify(EndLevelLayer) {
    void customSetup() {
        EndLevelLayer::customSetup();

        auto playLayer = static_cast<NoclipPlayLayer*>(m_playLayer);
        if (!playLayer || !m_mainLayer || !playLayer->isUnsaved()) return;

        auto win = CCDirector::get()->getWinSize();
        float y = win.height / 2 - 51.f;

        // Our text takes the place of the "Awesome!" style message
        for (auto child : CCArrayExt<CCNode*>(m_mainLayer->getChildren())) {
            bool isMessage = typeinfo_cast<TextArea*>(child) != nullptr;
            if (auto label = typeinfo_cast<CCLabelBMFont*>(child)) {
                std::string_view text = label->getString();
                isMessage = !text.starts_with("Attempts") && !text.starts_with("Jumps")
                    && !text.starts_with("Time") && !text.starts_with("Points");
            }
            if (isMessage) child->setVisible(false);
        }

        int deaths = playLayer->wouldHaveDied();
        auto result = CCLabelBMFont::create(
            fmt::format("Would have died: {} {}", deaths, deaths == 1 ? "time" : "times").c_str(),
            "goldFont.fnt"
        );
        result->setPosition({ win.width / 2, y });
        result->setColor(deaths > 0 ? ccColor3B { 255, 90, 90 } : ccColor3B { 90, 255, 90 });
        result->limitLabelWidth(280.f, 0.75f, 0.1f);
        result->setID("death-result"_spr);
        m_mainLayer->addChild(result, 10);

        auto note = CCLabelBMFont::create("Noclip run - not saved", "bigFont.fnt");
        note->setPosition({ win.width / 2, y - 16.f });
        note->setScale(0.3f);
        note->setOpacity(180);
        note->setID("not-saved-note"_spr);
        m_mainLayer->addChild(note, 10);
    }
};

$execute {
    listenForKeybindSettingPresses("toggle-key", [](Keybind const&, bool down, bool repeat, double) {
        if (!down || repeat) return;
        auto playLayer = static_cast<NoclipPlayLayer*>(PlayLayer::get());
        if (!playLayer || playLayer->m_isPaused || playLayer->m_hasCompletedLevel) return;
        playLayer->setNoclip(!playLayer->isNoclipOn());
    });
}
