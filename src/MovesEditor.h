#pragma once
#include "MovesCamera.h"
#include <array>
#include <optional>
#include <string>
#include <vector>

class LocalPlayer;
namespace punchy_moves::editor {
using Settings=camera::Settings;
struct Shortcut { std::string label; int key{}; };
using Shortcuts=std::vector<Shortcut>;
bool install();
bool uninstall();
void reset();
bool visible() noexcept;
void request() noexcept;
bool key(int code,bool down,int editorKey);
void tick(LocalPlayer& player,Settings const& settings,bool enabled,Shortcuts const& shortcuts={});
std::optional<Settings> preview();
std::optional<Settings> take();
} // namespace punchy_moves::editor
