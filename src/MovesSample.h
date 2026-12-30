#pragma once
#include "MovesPlayer.h"
#include "MovesDive.h"
#include <cstdint>

namespace punchy_moves {
struct Sample {
    std::uint64_t actor{};
    std::int32_t dimension{}, tick{};
    // Measured motion in blocks per tick. Right and forward are relative
    // to the facing of the player. Positive vertical values indicate ascent.
    double forward{}, right{}, vertical{}, fallDistance{};
    bool grounded{true}, sprint{}, crouch{}, swimming{}, underwater{}, climbing{}, crawling{}, flying{}, gliding{};
    bool attack{}, mining{}, usingItem{}, hurt{}, shield{}, charged{}, left{}, occupied{}, foreign{};
    std::string group, item, emote, phase;
    // Optional host signals. Pitch is in degrees, positive down.
    double projectedFall{}, pitch{}, useSpeed{.2}, directionMagnitude{};
    std::string riding;
    bool spectator{}, hurtBackward{}, fishing{};
    dive::Input dive{};
    struct Instant { std::string group; bool left{},occupied{}; } instant;
    bool brokenShield{},brokenLeft{};
    struct Equipment {
        int main{-1},off{-1};
        std::array<int,4> worn{-1,-1,-1,-1};
        std::string mainGroup,offGroup;
    } equipment;
    bool fence{},wading{},nearShallow{};
    float freezing{},temperature{1.f};
    bool nausea{},jukebox{};
    double yaw{};
    float bodyYaw{};
    bool mainRocket{};
    // Control axes and displacement differ while coasting or pushing into a wall.
    double inputForward{},inputRight{},vehicleSpeed{-1.};
    bool hasAxes{},flightSprint{};
    std::uint64_t vehicleActor{};
    float vehicleHorizontal{},vehicleVertical{},vehicleYaw{};
};
} // namespace punchy_moves
