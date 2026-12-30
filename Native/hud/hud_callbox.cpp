#include "hud/hud_callbox.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace pp::hud {
namespace {

float clampToFloat(double v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    return static_cast<float>(std::clamp(v, -maxF, maxF));
}

float clampToNonNegFloat(double v) noexcept {
    if (!std::isfinite(v) || v <= 0.0) return 0.0f;
    const double maxF = static_cast<double>(std::numeric_limits<float>::max());
    return static_cast<float>(std::min(v, maxF));
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char ch : s) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

std::string_view trimAscii(std::string_view s) noexcept {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

std::vector<std::string_view> splitTokens(std::string_view s) {
    std::vector<std::string_view> tokens;
    s = trimAscii(s);
    while (!s.empty()) {
        std::size_t end = 0;
        while (end < s.size() && !std::isspace(static_cast<unsigned char>(s[end]))) {
            ++end;
        }
        tokens.push_back(s.substr(0, end));
        s.remove_prefix(end);
        s = trimAscii(s);
    }
    return tokens;
}

} // namespace

const char* callBoxPhaseName(CallBoxPhase phase) noexcept {
    switch (phase) {
    case CallBoxPhase::Inactive:
        return "inactive";
    case CallBoxPhase::Idle:
        return "stand";
    case CallBoxPhase::Calling:
        return "call";
    }
    return "inactive";
}

std::string makeCallBoxRoarStem(std::string_view dinoName) {
    if (dinoName.empty()) {
        return {};
    }
    std::string stem;
    stem.reserve(3 + dinoName.size() + 5);
    stem.append("As-");
    stem.append(dinoName);
    stem.append(kCallBoxRoarSuffix);
    return stem;
}

std::vector<CallBoxTarget> makeDefaultCallBoxTargets() {
    // Species with verified As-<Name>-roar.wav assets in verify-1215/corpus/audio.
    struct Entry {
        const char* name;
        bool special;
    };
    static constexpr Entry kEntries[] = {
        {"Gastonia", false},
        {"Iguanodon", false},
        {"Lambeosaurus", false},
        {kCallBoxQuetzalcoatlus, true},
        {"Styracosaurus", false},
        {"TRex", false},
        {"Triceratops", false},
        {"Troodon", false},
        {"Utahraptor", false},
    };

    std::vector<CallBoxTarget> out;
    out.reserve(sizeof(kEntries) / sizeof(kEntries[0]));
    for (const auto& entry : kEntries) {
        CallBoxTarget target;
        target.dinoName = entry.name;
        target.roarStem = makeCallBoxRoarStem(entry.name);
        target.lureRangeMeters = kCallBoxDefaultRangeMeters;
        target.isSpecialGroup = entry.special;
        out.push_back(std::move(target));
    }
    return out;
}

void CallBoxState::setTargets(std::vector<CallBoxTarget> targets) {
    targets_ = std::move(targets);
    if (targets_.empty()) {
        selectedIndex_ = 0;
        if (phase_ == CallBoxPhase::Calling) {
            stopCall();
        }
    } else if (selectedIndex_ >= targets_.size()) {
        selectedIndex_ = 0;
    }
}

void CallBoxState::addTarget(CallBoxTarget target) {
    if (target.roarStem.empty() && !target.dinoName.empty()) {
        target.roarStem = makeCallBoxRoarStem(target.dinoName);
    }
    targets_.push_back(std::move(target));
}

void CallBoxState::clearTargets() noexcept {
    if (phase_ == CallBoxPhase::Calling) {
        stopCall();
    }
    targets_.clear();
    selectedIndex_ = 0;
}

void CallBoxState::setCallDurationSec(double durationSec) noexcept {
    if (std::isfinite(durationSec) && durationSec > 0.0) {
        callDurationSec_ = durationSec;
    } else {
        callDurationSec_ = 0.0;
    }
}

void CallBoxState::equip(HudScreenState* screens) {
    if (phase_ == CallBoxPhase::Inactive) {
        phase_ = CallBoxPhase::Idle;
        elapsedCallSec_ = 0.0;
    }
    if (screens) {
        screens->show(ScreenLayoutSlot::HudCallbox);
    }
}

void CallBoxState::unequip(HudScreenState* screens) {
    if (phase_ == CallBoxPhase::Calling) {
        CallBoxAudioEvent ev;
        ev.kind = CallBoxAudioEventKind::LoopStop;
        ev.stem = kCallBoxLoopSoundStem;
        if (const CallBoxTarget* t = selectedTarget()) {
            ev.dinoName = t->dinoName;
        }
        pendingEvents_.push_back(std::move(ev));
    }
    phase_ = CallBoxPhase::Inactive;
    elapsedCallSec_ = 0.0;
    if (screens) {
        screens->hide(ScreenLayoutSlot::HudCallbox);
    }
}

bool CallBoxState::selectIndex(std::size_t index) {
    if (index >= targets_.size()) {
        return false;
    }
    if (index == selectedIndex_) {
        return true;
    }
    if (phase_ == CallBoxPhase::Calling) {
        stopCall();
    }
    selectedIndex_ = index;
    if (isEquipped()) {
        CallBoxAudioEvent ev;
        ev.kind = CallBoxAudioEventKind::Switch;
        ev.stem = kCallBoxSwitchSoundStem;
        ev.dinoName = targets_[selectedIndex_].dinoName;
        ev.lureRangeMeters = targets_[selectedIndex_].lureRangeMeters;
        pendingEvents_.push_back(std::move(ev));
    }
    return true;
}

bool CallBoxState::selectByName(std::string_view dinoName) {
    const std::string needle = toLowerAscii(trimAscii(dinoName));
    if (needle.empty()) {
        return false;
    }
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        if (toLowerAscii(targets_[i].dinoName) == needle) {
            return selectIndex(i);
        }
    }
    return false;
}

bool CallBoxState::cycleNext() {
    if (targets_.empty()) {
        return false;
    }
    return selectIndex((selectedIndex_ + 1) % targets_.size());
}

bool CallBoxState::cyclePrev() {
    if (targets_.empty()) {
        return false;
    }
    const std::size_t prev = (selectedIndex_ == 0) ? (targets_.size() - 1) : (selectedIndex_ - 1);
    return selectIndex(prev);
}

bool CallBoxState::triggerCall() {
    if (!isEquipped()) {
        return false;
    }
    const CallBoxTarget* target = selectedTarget();
    if (!target) {
        return false;
    }
    if (phase_ == CallBoxPhase::Calling) {
        // Restart call timer and re-trigger roar.
        elapsedCallSec_ = 0.0;
    } else {
        phase_ = CallBoxPhase::Calling;
        elapsedCallSec_ = 0.0;
        CallBoxAudioEvent loopEv;
        loopEv.kind = CallBoxAudioEventKind::LoopStart;
        loopEv.stem = kCallBoxLoopSoundStem;
        loopEv.dinoName = target->dinoName;
        loopEv.loop = true;
        loopEv.lureRangeMeters = target->lureRangeMeters;
        pendingEvents_.push_back(std::move(loopEv));
    }

    CallBoxAudioEvent roarEv;
    roarEv.kind = CallBoxAudioEventKind::Roar;
    roarEv.stem = target->roarStem.empty() ? makeCallBoxRoarStem(target->dinoName) : target->roarStem;
    roarEv.dinoName = target->dinoName;
    roarEv.loop = false;
    roarEv.lureRangeMeters = target->lureRangeMeters;
    pendingEvents_.push_back(std::move(roarEv));
    return true;
}

bool CallBoxState::stopCall() {
    if (phase_ != CallBoxPhase::Calling) {
        return false;
    }
    phase_ = CallBoxPhase::Idle;
    elapsedCallSec_ = 0.0;
    CallBoxAudioEvent ev;
    ev.kind = CallBoxAudioEventKind::LoopStop;
    ev.stem = kCallBoxLoopSoundStem;
    if (const CallBoxTarget* target = selectedTarget()) {
        ev.dinoName = target->dinoName;
    }
    pendingEvents_.push_back(std::move(ev));
    return true;
}

bool CallBoxState::update(double dtSec) {
    if (phase_ != CallBoxPhase::Calling || !std::isfinite(dtSec) || dtSec <= 0.0) {
        return false;
    }
    const double next = elapsedCallSec_ + dtSec;
    elapsedCallSec_ = std::isfinite(next) ? next : std::numeric_limits<double>::max();
    if (callDurationSec_ > 0.0 && elapsedCallSec_ >= callDurationSec_) {
        stopCall();
        return true;
    }
    return false;
}

std::vector<CallBoxAudioEvent> CallBoxState::drainAudioEvents() {
    std::vector<CallBoxAudioEvent> out;
    out.swap(pendingEvents_);
    return out;
}

void CallBoxState::applyToSnapshot(HudSnapshot& snapshot) const {
    if (!isEquipped()) {
        snapshot.callboxActive = false;
        snapshot.callboxText.clear();
        return;
    }
    snapshot.callboxActive = true;
    const CallBoxTarget* target = selectedTarget();
    if (!target) {
        snapshot.callboxText = "CALLBOX: NONE";
        return;
    }
    snapshot.callboxText = target->dinoName;
    if (phase_ == CallBoxPhase::Calling) {
        snapshot.callboxText.append(" [CALL]");
    }
}

CallBoxLayout CallBoxState::buildLayout(const HudConfig& config,
                                        const HudScreenAnchors& anchors) const {
    CallBoxLayout layout;
    layout.phase = phase_;
    HudRect r{};
    r.x = std::isfinite(anchors.hudCallbox.x) ? anchors.hudCallbox.x : 0.0f;
    r.y = std::isfinite(anchors.hudCallbox.y) ? anchors.hudCallbox.y : 0.0f;
    r.w = (std::isfinite(anchors.hudCallbox.w) && anchors.hudCallbox.w >= 0.0f)
              ? anchors.hudCallbox.w
              : 0.0f;
    r.h = (std::isfinite(anchors.hudCallbox.h) && anchors.hudCallbox.h >= 0.0f)
              ? anchors.hudCallbox.h
              : 0.0f;
    layout.anchorRect = r;
    if (!config.clHud || !isEquipped()) {
        layout.visible = false;
        return layout;
    }

    layout.visible = true;

    const float safeLineSpacing =
        (std::isfinite(config.font.lineSpacing) && config.font.lineSpacing >= 0.0f)
            ? config.font.lineSpacing
            : 0.0f;
    const float safeGlyphHeight =
        (std::isfinite(config.font.glyphHeight) && config.font.glyphHeight >= 0.0f)
            ? config.font.glyphHeight
            : 0.0f;

    HudSpriteCommand bg;
    bg.id = "callbox_panel_bg";
    bg.textureStem = "hud_icon_back";
    bg.layer = 10;
    bg.rect = r;
    bg.blend = CrosshairBlendMode::AlphaBlend;
    bg.tint = {14, 24, 18, 225};
    layout.sprites.push_back(std::move(bg));

    const double padX = 10.0;
    const double padY = 6.0;
    const double rx = static_cast<double>(r.x);
    const double ry = static_cast<double>(r.y);
    const double rw = static_cast<double>(r.w);
    const double rh = static_cast<double>(r.h);
    const CallBoxTarget* target = selectedTarget();

    HudTextCommand title;
    title.id = "callbox_title";
    title.text = target ? target->dinoName : "NONE";
    title.x = clampToFloat(rx + padX);
    title.y = clampToFloat(ry + padY);
    title.scale = 1.05f;
    title.color = {240, 255, 240, 255};
    layout.texts.push_back(std::move(title));

    HudTextCommand group;
    group.id = "callbox_group";
    if (target) {
        group.text = target->isSpecialGroup ? kCallBoxQuetzalcoatlus : kCallBoxNormalDinosGroup;
    } else {
        group.text = "inactive";
    }
    group.x = clampToFloat(rx + padX);
    group.y = clampToFloat(ry + padY + static_cast<double>(safeLineSpacing));
    group.scale = 0.85f;
    group.color = {180, 235, 190, 245};
    layout.texts.push_back(std::move(group));

    HudTextCommand status;
    status.id = "callbox_phase";
    status.text = (phase_ == CallBoxPhase::Calling) ? "CALLING" : "READY";
    status.x = clampToFloat(rx + padX);
    status.y = clampToFloat(
        std::max(ry + padY, ry + rh - static_cast<double>(safeGlyphHeight) - padY));
    status.scale = 0.85f;
    status.color.a = 255;
    layout.texts.push_back(std::move(status));

    if (phase_ == CallBoxPhase::Calling && std::isfinite(callDurationSec_) &&
        callDurationSec_ > 0.0) {
        const double ratio =
            std::isfinite(elapsedCallSec_) ? (elapsedCallSec_ / callDurationSec_) : 0.0;
        const float progress =
            std::isfinite(ratio) ? static_cast<float>(std::clamp(ratio, 0.0, 1.0)) : 0.0f;
        HudSpriteCommand bar;
        bar.id = "callbox_progress";
        bar.textureStem = hudBarSpriteStem(HudBarState::Full, true);
        bar.layer = 11;
        bar.rect.x = clampToFloat(rx + padX);
        bar.rect.y = clampToFloat(ry + rh - 6.0);
        bar.rect.w = clampToNonNegFloat((rw - padX * 2.0) * (1.0 - static_cast<double>(progress)));
        bar.rect.h = 3.0f;
        bar.fillFraction = 1.0f - progress;
        bar.blend = CrosshairBlendMode::AlphaBlend;
        bar.tint.a = 242;
        layout.sprites.push_back(std::move(bar));
    }

    return layout;
}

bool CallBoxState::executeCommand(std::string_view command,
                                  HudScreenState* screens,
                                  std::string* outMessage) {
    if (command.find_first_of("\r\n") != std::string_view::npos) {
        if (outMessage) *outMessage = "Single-line callbox command required.";
        return false;
    }
    const auto tokens = splitTokens(command);
    if (tokens.empty()) {
        if (outMessage) *outMessage = "Usage: callbox <on|off|next|prev|use|stop|select <dino>>";
        return false;
    }
    const std::string cmd = toLowerAscii(tokens[0]);
    if (cmd == "usecallbox") {
        if (tokens.size() > 2) {
            if (outMessage) *outMessage = "Usage: usecallbox [0|1|on|off]";
            return false;
        }
        bool on = !isEquipped();
        if (tokens.size() == 2) {
            const std::string arg = toLowerAscii(tokens[1]);
            if (arg == "1" || arg == "on" || arg == "true" || arg == "yes") {
                on = true;
            } else if (arg == "0" || arg == "off" || arg == "false" || arg == "no") {
                on = false;
            } else {
                if (outMessage) *outMessage = "Usage: usecallbox [0|1|on|off]";
                return false;
            }
        }
        if (on) {
            equip(screens);
        } else {
            unequip(screens);
        }
        if (outMessage) {
            *outMessage = std::string("callbox=") + callBoxPhaseName(phase_);
        }
        return true;
    }
    if (cmd != "callbox") {
        if (outMessage) *outMessage = "Unknown callbox command: " + cmd;
        return false;
    }
    if (tokens.size() < 2) {
        if (outMessage) {
            *outMessage = "Usage: callbox <on|off|equip|unequip|next|prev|use|call|stop|select <dino>>";
        }
        return false;
    }
    const std::string action = toLowerAscii(tokens[1]);
    if (action == "select") {
        if (tokens.size() != 3) {
            if (outMessage) *outMessage = "Usage: callbox select <dino>";
            return false;
        }
        if (!selectByName(tokens[2])) {
            if (outMessage) {
                *outMessage = "Unknown callbox target: " + std::string(tokens[2]);
            }
            return false;
        }
        if (outMessage) {
            *outMessage = std::string("callbox=") + callBoxPhaseName(phase_);
        }
        return true;
    }
    if (tokens.size() != 2) {
        if (outMessage) *outMessage = "Usage: callbox " + action;
        return false;
    }
    if (action == "on" || action == "equip") {
        equip(screens);
        if (outMessage) *outMessage = std::string("callbox=") + callBoxPhaseName(phase_);
        return true;
    }
    if (action == "off" || action == "unequip") {
        unequip(screens);
        if (outMessage) *outMessage = std::string("callbox=") + callBoxPhaseName(phase_);
        return true;
    }
    if (action == "next") {
        if (!cycleNext()) {
            if (outMessage) *outMessage = "Callbox has no targets";
            return false;
        }
        if (outMessage) *outMessage = std::string("callbox=") + callBoxPhaseName(phase_);
        return true;
    }
    if (action == "prev") {
        if (!cyclePrev()) {
            if (outMessage) *outMessage = "Callbox has no targets";
            return false;
        }
        if (outMessage) *outMessage = std::string("callbox=") + callBoxPhaseName(phase_);
        return true;
    }
    if (action == "use" || action == "call") {
        if (!isEquipped()) {
            equip(screens);
        }
        if (!triggerCall()) {
            if (outMessage) *outMessage = "Callbox has no targets";
            return false;
        }
        if (outMessage) *outMessage = std::string("callbox=") + callBoxPhaseName(phase_);
        return true;
    }
    if (action == "stop") {
        if (!stopCall()) {
            if (outMessage) *outMessage = "Callbox is not calling";
            return false;
        }
        if (outMessage) *outMessage = std::string("callbox=") + callBoxPhaseName(phase_);
        return true;
    }
    if (outMessage) *outMessage = "Unknown callbox action: " + action;
    return false;
}

void CallBoxState::reset() noexcept {
    targets_.clear();
    selectedIndex_ = 0;
    phase_ = CallBoxPhase::Inactive;
    callDurationSec_ = 4.0;
    elapsedCallSec_ = 0.0;
    pendingEvents_.clear();
}

const CallBoxTarget* CallBoxState::selectedTarget() const noexcept {
    if (selectedIndex_ >= targets_.size()) {
        return nullptr;
    }
    return &targets_[selectedIndex_];
}

} // namespace pp::hud
