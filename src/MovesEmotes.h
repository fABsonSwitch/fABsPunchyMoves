#pragma once
#include "MovesBundle.h"
#include <array>
#include <cstddef>
#include <string>

class LocalPlayer;
namespace punchy_moves::emotes {
// Direct shortcuts in wheel order. Zero leaves an entry accessible by tile.
using Bindings=std::array<int,4>;
bool install();
bool uninstall();
void reset();
bool visible() noexcept;
void request() noexcept;
bool key(int code,bool down,int wheelKey);
void tick(LocalPlayer& player,Bundle const& bundle,bool enabled,Bindings const& bindings={});
bool trigger(Bundle const& bundle,std::size_t index);
std::string take();
} // namespace punchy_moves::emotes
