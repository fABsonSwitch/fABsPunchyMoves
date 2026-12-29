#pragma once
#include "MovesSample.h"

class LocalPlayer;

namespace punchy_moves {
// Call once after the local player's normal tick on the game thread.
// The caller supplies foreign ownership and emote input.
Sample capture(::LocalPlayer& player, Bundle const& bundle);
bool hookCapture();
bool unhookCapture();
void resetCapture();
} // namespace punchy_moves
