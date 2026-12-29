#include "MovesClimb.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/VanillaStates.h"
#include "mc/world/level/dimension/Dimension.h"

namespace punchy_moves::climb {
namespace {
float facing(::LocalPlayer& player,float fallback) {
    auto& region=player.getDimension().getBlockSourceFromMainChunkSource();
    auto pos=player.getFeetBlockPos();
    auto feet=player.getFeetPos();
    if (!std::isfinite(feet.x) || !std::isfinite(feet.z)) return fallback;
    // Bedrock can still report onClimbableBlock at the upper half of a
    // ladder. Prefer the feet cell and never fetch an unloaded column.
    for (int i=0;i<2;++i) {
        auto cell=pos;
        cell.y+=i;
        if (!region.hasChunksAt(cell,0,false)) return fallback;
        auto const& block=region.getBlock(cell);
        if (block.getTypeName()=="minecraft:ladder")
            if (auto yaw=ladder(block.getState<int>(VanillaStates::FacingDirection()).value_or(-1)))
                return *yaw;
    }
    Supports walls{};
    constexpr int dx[]{0,1,0,-1},dz[]{-1,0,1,0};
    for (unsigned i=0;i<4;++i) {
        auto neighbor=pos;
        neighbor.x+=dx[i];
        neighbor.z+=dz[i];
        walls[i]=region.hasChunksAt(neighbor,0,false) && region.isSolidBlockingBlock(neighbor);
    }
    return nearest(walls,double(feet.x)-pos.x,double(feet.z)-pos.z,fallback);
}
} // namespace

State sample(::LocalPlayer& player,State previous,int elapsed,bool climbing) {
    if (elapsed<=0) return previous;
    if (!climbing && !previous.active()) return {};
    auto current=player.getInterpolatedBodyRot(1.f);
    std::optional<float> face;
    if (climbing) face=facing(player,previous.attached?previous.target:current);
    previous.advance(elapsed,player.getInterpolatedBodyRot(0.f),current,player.getRotation().y,face);
    return previous;
}
} // namespace punchy_moves::climb
