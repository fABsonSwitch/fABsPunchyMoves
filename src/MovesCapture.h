#pragma once
#include "MovesSample.h"

class Player;
class LocalPlayer;

namespace punchy_moves {
// Call once after the local player's normal tick on the game thread.
// The caller supplies foreign ownership and emote input.
Sample capture(::LocalPlayer& player, Bundle const& bundle,bool epic=false);
Sample captureReplicated(::Player& player,Bundle const& bundle,ReplicatedMotion& previous,int timelineTick=-1,
                         bool epic=false);
std::array<int,2> replicatedHands(::Player& player);
bool hookCapture();
bool unhookCapture();
void resetCapture();
} // namespace punchy_moves
