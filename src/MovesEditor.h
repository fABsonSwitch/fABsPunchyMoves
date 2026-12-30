#pragma once
#include "MovesCamera.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class LocalPlayer;
namespace punchy_moves::editor {
using Settings=camera::Settings;
struct Shortcut { std::string label; int key{}; };
using Shortcuts=std::vector<Shortcut>;
// Count eligible player ticks, never duplicate callbacks or time spent in a modal.
struct GuideTimer {
    std::uint64_t actor{};
    int tick{},ready{};
    bool shown{};
    bool due(bool eligible,std::uint64_t id,int now) {
        if (shown || !eligible) { ready=0; return false; }
        if (ready && actor==id && tick==now) return false;
        if (actor!=id || std::int64_t(now)-tick!=1) ready=0;
        actor=id;
        tick=now;
        if (++ready<40) return false;
        ready=0;
        return true;
    }
};
struct ExitAction { bool tutorialSeen{},openControls{}; };
bool install();
bool uninstall();
void reset();
bool visible() noexcept;
void request() noexcept;
bool key(int code,bool down,int editorKey);
void tick(LocalPlayer& player,Settings const& settings,bool enabled,Shortcuts const& shortcuts={},bool showGuide=false,bool controls=false);
std::optional<Settings> preview();
std::optional<Settings> take(ExitAction* action=nullptr);
} // namespace punchy_moves::editor
