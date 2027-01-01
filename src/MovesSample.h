#pragma once
#include "MovesPlayer.h"
#include "MovesDive.h"
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <cmath>
#include <numbers>

namespace punchy_moves {
// Raw world samples for the local actor, never retained by the draw thread.
struct Waterline {
    static constexpr double missing=std::numeric_limits<double>::quiet_NaN();
    double feet{missing},eye{missing},level{missing},scale{1.};

    // Columns inside the footprint (duplicates when wholly in one block).
    // Return 0 for air, a negative value for an obstacle and (0,1] for water.
    template<class Loaded,class Read>
    void measure(double x0,double x1,double z0,double z1,double grace,Loaded loaded,Read read) {
        if (!(std::abs(feet)<1.e5 && std::abs(x0)<1.e8 && std::abs(z0)<1.e8 &&
              x1>x0 && x1-x0<4. && z1>z0 && z1-z0<4. && grace>=.25 && grace<=4.)) return;
        auto axis=[](double a,double b) {
            auto pad=std::min(.15,(b-a)*.25);
            return std::array{int(std::floor((a+b)*.5)),int(std::floor(a+pad)),int(std::floor(b-pad))};
        };
        auto xs=axis(x0,x1),zs=axis(z0,z1);
        int top=int(std::floor(feet+.35)),bottom=int(std::floor(feet-grace-1.));
        for (size_t i=0;i<xs.size();++i) for (size_t j=0;j<zs.size();++j) {
            int x=xs[i],z=zs[j];
            if ((i && (x==xs[0] || (i==2 && x==xs[1]))) ||
                (j && (z==zs[0] || (j==2 && z==zs[1]))) || !loaded(x,top,z)) continue;
            for (int h=top;h>=bottom;--h) {
                double height=read(x,h,z);
                if (height==0.) continue;
                if (!(height>0. && height<=1.)) break;
                for (int up=0;up<16;++up) {
                    double next=read(x,h+1,z);
                    if (!(next>0. && next<=1.)) break;
                    ++h;
                    height=next;
                }
                auto y=h+height;
                if (y>=feet-grace-.05 && (!std::isfinite(level) || y>level)) level=y;
                break;
            }
        }
    }
};

// Signal history for a replicated player. No local control/slot state or
// model pointers are shared with the observer.
struct ReplicatedMotion {
    double x{},y{},z{};
    int tick{},hurt{},swing{};
    bool ready{},blocked{},fishing{};
    std::string held;
};

struct Sample {
    std::uint64_t actor{};
    std::int32_t dimension{}, tick{};
    // Measured motion in blocks per tick. Right and forward are relative
    // to the facing of the player. Positive vertical values indicate ascent.
    double forward{}, right{}, vertical{}, fallDistance{};
    bool grounded{true}, sprint{}, crouch{}, swimming{}, underwater{}, climbing{}, crawling{}, flying{}, gliding{};
    bool attack{}, mining{}, usingItem{}, hurt{}, shield{}, charged{}, left{}, occupied{}, foreign{};
    std::string group, item, emote, phase;
    // A hit can be accepted on the last airborne tick and sampled after landing.
    struct Strike { bool grounded{}; double fall{}; };
    std::optional<Strike> attackStart;
    // Only the local shoulder camera consumes these. The body still uses
    // the active hand's charge and attack state.
    std::optional<std::chrono::steady_clock::time_point> spearStart;
    bool chargedCrossbow{};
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
        std::string mainGroup,offGroup,mainItem,offItem;
    } equipment;
    Waterline line;
    bool fence{},wading{},nearShallow{};
    float freezing{},temperature{1.f};
    bool nausea{},jukebox{};
    double yaw{};
    float bodyYaw{};
    bool mainRocket{};
    // Selected hotbar slot of the local player. Stays -1 for other players.
    int slot{-1};
    // Control axes and displacement differ while coasting or pushing into a wall.
    double inputForward{},inputRight{},vehicleSpeed{-1.};
    bool hasAxes{},flightSprint{};
    std::uint64_t vehicleActor{};
    float vehicleHorizontal{},vehicleVertical{},vehicleYaw{};

    // Other avatars don't send local jump, crouch or movement axes. Use
    // the same displacement cutoff as ClientPlayerMotion, including seeks.
    bool replicated{};
    unsigned replayAge{};
    void trackRemote(double dx,double dy,double dz) noexcept {
        replicated=true;
        forward=right=vertical=0.;
        if (!(dx*dx+dy*dy+dz*dz<=64.) || !std::isfinite(yaw)) return;
        auto radians=yaw*(std::numbers::pi/180.);
        auto sine=std::sin(radians),cosine=std::cos(radians);
        forward=cosine*dz-sine*dx;
        right=-cosine*dx-sine*dz;
        vertical=dy;
    }
};
} // namespace punchy_moves
