#include "MovesAmbientSensor.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/entity/components/FreezingComponent.h"
#include "mc/world/effect/MobEffectIds.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/biome/Biome.h"
#include "mc/world/level/block/actor/BlockActorType.h"
#include "mc/world/level/block/actor/JukeboxBlockActor.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/AABB.h"

namespace punchy_moves::ambient {
void observe(::LocalPlayer& p,Sample& s,Bundle const& bundle,Scan& scan) {
    if (s.spectator) {scan={};return;}
    s.nausea=p.getEffect(unsigned(::MobEffectIds::Confusion))!=nullptr;
    if (auto f=p.getEntityContext().tryGetComponent<::FreezingComponent>())
        s.freezing=f->mFreezingEffectStrength;
    auto& r=p.getDimension().getBlockSourceFromMainChunkSource();
    auto pos=p.getFeetBlockPos();
    if (pos.y<r.getMinHeight() || pos.y>=r.getMaxHeight() || !r.hasChunksAt(pos,0,false)) {
        scan={};
        return;
    }
    s.temperature=r.getBiome(pos).mTemperature;
    auto music=detail::find(bundle.compat.at("defaults").at("animations"),"music_listening");
    if (!music) return;
    auto source=detail::find(*music,"source");
    if (source && *source!="active_jukebox" && *source!="activejukebox") return;
    int delay=int(std::round(std::clamp(detail::setting(*music,"scan_interval_ticks",10.),1.,100.)));
    if (scan.due(s.tick,delay)) {
        scan={s.tick,true,false};
        auto radius=std::clamp(detail::setting(*music,"radius",12.),1.,32.);
        float d=float(radius+1.),x=float(pos.x),y=float(pos.y),z=float(pos.z);
        ::AABB box{{x-d,y-d,z-d},{x+d,y+d,z+d}};
        // The Java fallback checks HAS_RECORD even when playback just ended.
        // Fetch loaded block actors once per interval. Never retain SDK pointers.
        for (auto* a:r.fetchBlockEntities(::BlockActorType::Jukebox,box)) {
            if (!a || a->getType()!=::BlockActorType::Jukebox) continue;
            auto const& j=*static_cast<::JukeboxBlockActor const*>(a);
            auto cell=j.getPosition();
            if (Scan::inRange(double(cell.x)-pos.x,double(cell.y)-pos.y,double(cell.z)-pos.z,radius) &&
                !j.mRecord->isNull()) {scan.nearby=true;break;}
        }
    }
    s.jukebox=scan.nearby;
}
} // namespace punchy_moves::ambient
