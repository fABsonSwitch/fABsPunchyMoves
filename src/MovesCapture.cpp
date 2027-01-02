#include "MovesCapture.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/entity/components/MobHurtTimeComponent.h"
#include "mc/entity/components/MoveInputComponent.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/world/actor/ActorFlags.h"
#include "mc/deps/shared_types/legacy/actor/ArmorSlot.h"
#include "mc/world/actor/ActorSwingSource.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/level/material/Material.h"
#include "mc/world/phys/HitResult.h"

#include <array>
#include "MovesEvents.h"
#include "MovesAmbientSensor.h"
#include <cmath>
#include <mutex>
#include <numbers>
#include <string_view>
#include <utility>

namespace punchy_moves {
namespace {
using Animation = SharedTypes::Legacy::UseAnimation;

// Check the player's occupied cells, then the shorter airborne grace probe.
// Read only loaded columns and require a single supported layer of water.
template<class Avatar>
void waterSurface(Avatar& player,Sample& s,double grace) {
    auto& line=s.line;
    line.feet=player.getAABB().min.y;
    line.eye=double(player.getEyePos().y)-line.feet;
    line.scale=float(player.mScale);
    if (s.swimming) {
        if (s.spectator || s.climbing || s.flying || s.gliding || s.crawling || !s.riding.empty()) return;
        auto const& bounds=player.getAABB();
        auto& region=player.getDimension().getBlockSourceFromMainChunkSource();
        using Material=SharedTypes::v1_26_20::MaterialType;
        line.measure(bounds.min.x,bounds.max.x,bounds.min.z,bounds.max.z,grace,
            [&](int x,int y,int z) { return region.hasChunksAt({x,y,z},0,false); },
            [&](int x,int y,int z) {
                if (y<region.getMinHeight() || y>=region.getMaxHeight()) return -1.;
                ::BlockPos cell{x,y,z};
                auto const& block=region.getBlock(cell);
                auto const& fluid=block.getMaterial().mLiquid?block:region.getLiquidBlock(cell);
                if (fluid.getMaterial().mType==Material::Water) return (8.-(fluid.getData()&7u))/9.;
                return block.getMaterial().mType==Material::Air?0.:-1.;
            });
        return;
    }

    if ((s.grounded && !s.dive.inWater) || s.spectator || s.underwater ||
        s.climbing || s.flying || s.gliding || s.crawling || !s.riding.empty()) return;
    auto box=player.getAABB();
    double x0=box.min.x,x1=box.max.x,z0=box.min.z,z1=box.max.z,y=box.min.y,eye=player.getEyePos().y;
    if (!(std::abs(y)<1.e5 && std::abs(x0)<1.e8 && std::abs(z0)<1.e8 &&
          x1>x0 && x1-x0<4. && z1>z0 && z1-z0<4. && std::isfinite(eye))) return;
    using Material=SharedTypes::v1_26_20::MaterialType;
    auto& r=player.getDimension().getBlockSourceFromMainChunkSource();
    auto layer=[&](::BlockPos cell) {
        auto const& solid=r.getBlock(cell);
        auto const& fluid=solid.getMaterial().mLiquid?solid:r.getLiquidBlock(cell);
        return fluid.getMaterial().mType==Material::Water?double(cell.y)+(8.-(fluid.getData()&7u))/9.:-1.e10;
    };
    auto insetX=std::min(.2,(x1-x0)*.25),insetZ=std::min(.2,(z1-z0)*.25);
    double contact=-1.e10,below=-1.e10;
    for (int x=int(std::floor(x0+.001));x<=int(std::floor(x1-.001));++x)
    for (int z=int(std::floor(z0+.001));z<=int(std::floor(z1-.001));++z) {
        if (!r.hasChunksAt({x,int(std::floor(y)),z},0,false)) continue;
        bool graceColumn=x>=std::floor(x0+insetX) && x<=std::floor(x1-insetX) &&
                         z>=std::floor(z0+insetZ) && z<=std::floor(z1-insetZ);
        for (int h=int(std::floor(std::min(double(box.max.y)-.001,y+1.)));
             h>=int(std::floor(y-grace-1.));--h) {
            if (h<=r.getMinHeight() || h+1>=r.getMaxHeight()) continue;
            auto height=layer({x,h,z});
            if (height<-1.e9) {
                if (h<=std::floor(y+.2) && r.getBlock({x,h,z}).getMaterial().mBlocksMotion) break;
                continue;
            }
            if (layer({x,h+1,z})>-1.e9 || layer({x,h-1,z})>-1.e9 ||
                !r.getBlock({x,h-1,z}).getMaterial().mBlocksMotion) break;
            if (height>y+.001 && h<box.max.y-.001) contact=std::max(contact,height);
            if (graceColumn && h<=std::floor(y+.2) && height>=y-grace-.05) below=std::max(below,height);
            break;
        }
    }
    s.wading=contact>-1.e9 && eye>contact+.02;
    s.nearShallow=below>-1.e9 && eye>below+.02;
}

template<class Avatar>
void captureEntry(Avatar& player,Sample& s) {
    if (s.spectator || s.flying || s.gliding || !s.riding.empty()) return;
    auto& in=s.dive;
    in.inWater=player.isInWater();
    if (in.inWater || s.crawling || s.climbing) return;
    auto& region=player.getDimension().getBlockSourceFromMainChunkSource();
    if (s.grounded) {
        auto const& id=region.getBlock(player.getBlockPosCurrentlyStandingOn(&player)).getTypeName();
        s.fence=id=="minecraft:fence" || id.ends_with("_fence");
        in.traversal=s.fence || id.ends_with("_stairs");
        return;
    }
    auto const& bounds=player.getAABB();
    auto center=bounds.center();
    dive::Point feet{center.x,bounds.min.y,center.z};
    auto v=player.getPosDelta();
    if (!std::isfinite(feet.x) || !std::isfinite(feet.y) || !std::isfinite(feet.z) ||
        !(std::hypot(v.x,v.z)<8.) || !(std::abs(v.y)<8.f)) return;
    in.vertical=v.y;
    using Material=SharedTypes::v1_26_20::MaterialType;
    using dive::Cell;
    using dive::Crossing;
    auto low=region.getMinHeight(), high=region.getMaxHeight();
    auto cell=[&](int x,int y,int z)->dive::Surface {
        ::BlockPos pos{x,y,z};
        if (y<low || !region.hasChunksAt(pos,0,false)) return {Cell::Obstacle};
        if (y>=high) return {Cell::Air};
        auto const& block=region.getBlock(pos);
        auto const& mat=block.getMaterial();
        if (mat.mType==Material::Air) return {Cell::Air};
        auto const& liquid=mat.mLiquid?block:region.getLiquidBlock(pos);
        if ((!mat.mLiquid && mat.mBlocksMotion) || !liquid.getMaterial().mLiquid) return {Cell::Obstacle};
        auto kind=liquid.getMaterial().mType==Material::Water?Cell::Water:
                  liquid.getMaterial().mType==Material::Lava?Cell::Lava:Cell::Obstacle;
        auto depth=liquid.getData();
        return {kind,(8.-(depth&7u))/9.,depth==0};
    };
    auto at=cell(int(std::floor(feet.x)),int(std::floor(feet.y+.01)),int(std::floor(feet.z)));
    in.inLava=at.kind==Cell::Lava;
    if (in.inLava) return;
    // The Java fall layer looks straight down from the feet, ignoring fluids.
    // Keep the ray on the local loaded column. The dive sweep remains separate.
    if (v.y<0.f && !s.swimming && !s.underwater &&
        region.hasChunksAt({int(std::floor(feet.x)),int(std::floor(feet.y)),int(std::floor(feet.z))},0,false)) {
        ::Vec3 from{center.x,bounds.min.y-.001f,center.z},to=from;
        to.y-=64.f;
        auto hit=region.clip(from,to,false,::ShapeType::Collision,65,false,false,&player,
            [](::BlockSource const&,::Block const&,bool) { return true; },false);
        if (hit.mType==HitResultType::Tile && std::isfinite(hit.mPos.y))
            s.projectedFall=std::clamp(feet.y-double(hit.mPos.y),0.,64.);
        else if (hit.mType==HitResultType::NoHit) s.projectedFall=64.;
    }
    dive::below(in,feet,cell);
    if (v.y>=0 || in.lava>=0 || (in.water<0 && at.kind!=Cell::Water)) return;
    float half=(bounds.max.x-bounds.min.x)*.5f-.001f;
    float height=bounds.max.y-bounds.min.y-.001f;
    std::vector<::AABB> shapes;
    auto sweep=[&](dive::Point a,dive::Point b) {
        ::Vec3 from{float(a.x),float(a.y)+.001f,float(a.z)};
        ::Vec3 to{float(b.x),float(b.y)-.001f,float(b.z)};
        auto hit=region.clip(from,to,true,::ShapeType::Collision,16,false,false,&player,
            [](::BlockSource const&,::Block const&,bool) { return true; },true);
        if (hit.mIsHitLiquid) to=hit.mLiquidPos;
        else if (hit.mType==HitResultType::Tile) return Crossing::Blocked;
        // Check the swept player volume too, so a clear center ray grazing
        // the edge of a ledge cannot predict an unobstructed dive.
        ::AABB swept{{std::min(from.x,to.x)-half,to.y,std::min(from.z,to.z)-half},
                     {std::max(from.x,to.x)+half,from.y+height,std::max(from.z,to.z)+half}};
        if (!region.hasChunksAt(swept,false)) return Crossing::Blocked;
        shapes.clear();
        region.fetchAABBs(shapes,swept,true);
        if (!shapes.empty()) return Crossing::Blocked;
        if (!hit.mIsHitLiquid) return Crossing::Open;
        auto const& h=hit.mLiquid;
        return dive::deep(h.x,h.y,h.z,cell)?Crossing::DeepWater:Crossing::Blocked;
    };
    in.clear=dive::trajectory(feet,{v.x,v.y,v.z},sweep);
}


// The 21.17.3.1 and 21.18.0 minecraft:swords tags contain the same 32
// Epic items. Moves tests that tag before SPEARS, including for Epic's own
// spear and glove. Bokken is not in the tag. Leave unrelated namespaces alone.
constexpr bool epicSword(std::string_view id) {
    if (!id.starts_with("epicfight:")) return false;
    id.remove_prefix(10);
    if (id=="glove" || id=="uchigatana") return true;
    auto split=id.find('_');
    if (split==id.npos) return false;
    auto material=id.substr(0,split),kind=id.substr(split+1);
    return (material=="wooden" || material=="stone" || material=="iron" ||
            material=="golden" || material=="diamond" || material=="netherite") &&
           (kind=="dagger" || kind=="greatsword" || kind=="longsword" || kind=="spear" || kind=="tachi");
}

// ItemAnimationBindings.groupFor in Punchy Moves 1.1d. Restrict material
// families to vanilla identifiers instead of guessing another mod's tags.
std::string_view groupFor(std::string_view id,Animation animation,bool food,bool epic) {
    if (epic && epicSword(id)) return "SWORD";
    if (!id.starts_with("minecraft:")) return {};
    auto name=id.substr(10);
    if (name=="shield") return "SHIELD";
    if (name=="mace") return "MACE";
    if (auto k=events::group(id);!k.empty() && k!="FIREWORK") return k;
    if (name=="fishing_rod") return "FISHING_ROD";
    if (name=="milk_bucket") return "CONSUMABLE";
    auto split=name.find('_');
    auto material=name.substr(0,split);
    if (split!=name.npos && (material=="wooden" || material=="stone" || material=="copper" ||
        material=="iron" || material=="golden" || material=="diamond" || material=="netherite")) {
        auto kind=name.substr(split+1);
        if (kind=="sword") return "SWORD";
        if (kind=="pickaxe") return "PICKAXE";
        if (kind=="axe") return "AXE";
        if (kind=="shovel") return "SHOVEL";
        if (kind=="hoe") return "HOE";
        if (kind=="spear") return "SPEAR";
    }
    if (name=="trident") return "TRIDENT";
    if (name=="lantern" || name=="soul_lantern" || name.ends_with("copper_lantern")) return "LANTERN";
    if (name=="torch" || name.ends_with("_torch")) return "TORCH";
    if (name=="goat_horn") return "HORNS";
    if (name=="bow") return "BOW";
    if (name=="crossbow") return "CROSSBOW";
    if (name=="filled_map") return "MAP";
    if (name=="spyglass") return "SPYGLASS";
    if (name=="brush") return "BRUSH";
    if (food || animation==Animation::Eat || animation==Animation::Drink ||
        name=="potion" || name=="honey_bottle" || name=="ominous_bottle") return "CONSUMABLE";
    if (name=="bundle" || name.ends_with("_bundle")) return "BUNDLE";
    return {};
}

struct Identity {
    std::uint64_t actor{};
    std::uintptr_t level{};
    int dimension{};
    bool operator==(Identity const&) const = default;
};
struct Swing {
    Identity who;
    int tick{},slot{},item{};
    bool mine{};
    Sample::Strike start{};
    std::chrono::steady_clock::time_point time{};
};
struct Track {
    Identity who;
    int tick{},hurt{};
    double x{},y{},z{};
    bool blocked{},fishing{};
    std::string held;
    Swing pending;
    ambient::Scan music;
    bool mining{};
};
std::array<Track,4> tracks{};
std::mutex lock;
bool installed{};

Identity identity(LocalPlayer& p) {
    return {std::uint64_t(p.getRuntimeID().rawID),reinterpret_cast<std::uintptr_t>(&p.getLevel()),
            int(p.getDimensionId())};
}
int token(ItemStack const& item) { return item.isNull() ? -1 : int(item.getId()); }
bool same(ItemStack const& a, ItemStack const& b) {
    return !a.isNull() && !b.isNull() && a.getId()==b.getId() && a.getAuxValue()==b.getAuxValue() &&
           a.sameItemAndAuxAndBlockData(b) && a.hasSameUserData(b);
}
void observe(LocalPlayer& player,ActorSwingSource source,HandSlot hand,bool accepted) {
    if (!accepted || hand!=HandSlot::Mainhand || !player.hasRuntimeID() || !player.mLevel) return;
    auto i=unsigned(player.getClientSubId());
    if (i>=tracks.size()) return;
    if (source!=ActorSwingSource::Attack && source!=ActorSwingSource::Mine) return;
    if (player.getItemUseDuration()>0 || player.isBlocking() || player.isSpectator()) return;
    Swing swing{identity(player),int(player.mTickCount),player.getSelectedItemSlot(),
                token(player.getCarriedItem()),source==ActorSwingSource::Mine,
                {player.isOnGround(),std::max(0.,double(player.getFallDistance()))},
                std::chrono::steady_clock::now()};
    std::lock_guard guard(lock);
    tracks[i].pending=swing;
}

LL_TYPE_INSTANCE_HOOK(MovesSwing, ll::memory::HookPriority::Normal, LocalPlayer,
    &LocalPlayer::$swing, bool, ::ActorSwingSource source, ::HandSlot hand) {
    bool accepted=origin(source,hand);
    observe(*this,source,hand,accepted);
    return accepted;
}
template<class Avatar>
void capturePosture(Avatar& p,Sample& s) {
    s.tick=int(p.mTickCount);
    s.spectator=p.isSpectator();
    auto rotation=p.getRotation();
    s.yaw=rotation.y;
    s.bodyYaw=p.getInterpolatedBodyRot(1.f);
    s.pitch=std::clamp(double(rotation.x),-90.,90.);
    s.fallDistance=std::max(0.,double(p.getFallDistance()));
    s.grounded=p.isOnGround();
    s.sprint=p.isSprinting();
    s.crouch=p.isSneaking();
    bool water=p.isInWater();
    s.swimming=p.isSwimming() && water;
    s.underwater=p.isImmersedInWater();
    s.climbing=!s.swimming && p.onClimbableBlock();
    s.crawling=!water && !s.underwater && p.isCrawling();
    s.gliding=p.isGliding();
    s.flying=!s.gliding && p.isFlying();
    if (auto ride=p.getVehicle()) {
        s.riding=ride->getTypeName();
        auto v=ride->getPosDelta();
        auto speed=std::hypot(double(v.x),double(v.y),double(v.z));
        if (speed<=8.) {
            s.vehicleSpeed=speed;
            auto yaw=ride->getRotation().y;
            if (ride->hasRuntimeID() && std::isfinite(yaw)) {
                s.vehicleActor=std::uint64_t(ride->getRuntimeID().rawID);
                s.vehicleHorizontal=std::hypot(v.x,v.z);
                s.vehicleVertical=v.y;
                s.vehicleYaw=yaw;
            }
        }
    }
}

template<class Avatar>
bool captureEquipment(Avatar& p,Sample& s,Bundle const& bundle,bool epic) {
    auto const& main=p.getCarriedItem();
    // TaCZ animates the player and both hands, including its prone stance.
    // Match only the equipped item so carrying ammo or parts changes nothing.
    s.foreign=!main.isNull() && main.getTypeName()=="tacz:modern_kinetic_gun";
    s.mainRocket=!main.isNull() && events::group(main.getTypeName())=="FIREWORK";
    auto const& off=p.getOffhandSlot();
    s.equipment.main=token(main);s.equipment.off=token(off);
    using Armor=SharedTypes::Legacy::ArmorSlot;
    for (unsigned i=0;i<s.equipment.worn.size();++i)
        s.equipment.worn[i]=token(p.getArmor(Armor(i)));
    auto family=[epic](ItemStack const& item) {
        return item.isNull()?std::string_view{}:groupFor(item.getTypeName(),
            item.mItem?item.mItem->mUseAnim:Animation::None,item.mItem && item.mItem->isFood(),epic);
    };
    s.equipment.mainGroup=family(main);
    s.equipment.offGroup=family(off);
    if (auto specific=detail::find(bundle.compat,"items");specific && !specific->empty()) {
        if (!main.isNull()) s.equipment.mainItem=main.getTypeName();
        if (!off.isNull()) s.equipment.offItem=off.getTypeName();
    }
    auto isShield=[](ItemStack const& item){return !item.isNull() && item.getTypeName()=="minecraft:shield";};
    bool blocking=p.isBlocking();
    s.shield=blocking && (isShield(main)||isShield(off));
    s.left=s.shield && !isShield(main);
    if (p.getItemUseDuration()>0) {
        auto const& use=*p.mItemInUse;
        bool left=use.mSlot->mContainerId==ContainerID::Offhand;
        if (same(*use.mItem,left?off:main)) {
            s.usingItem=true;
            s.left=left;
        }
    }
    auto const& held=s.left?off:main;
    s.occupied=!(s.left?main:off).isNull();
    if (!held.isNull()) {
        s.item=held.getTypeName();
        auto anim=held.mItem ? held.mItem->mUseAnim : Animation::None;
        auto const& group=s.left?s.equipment.offGroup:s.equipment.mainGroup;
        auto groups=detail::find(bundle.compat,"item_groups");
        if (!group.empty() && groups && detail::find(*groups,std::string(group))) s.group=group;
        if (s.group=="CONSUMABLE" && s.usingItem) {
            if (anim==Animation::Drink) s.phase="drinking";
            if (anim==Animation::Eat) s.phase="eating";
        }
        s.charged=s.group=="CROSSBOW" && held.mChargedItem && !held.mChargedItem->isNull();
        if (s.group=="FISHING_ROD" && held.mItem)
            s.fishing=held.mItem->getAnimationFrameFor(&p,false,&held,true)==1;
    }
    return blocking;
}

template<class Avatar>
void measureSurface(Avatar& p,Sample& s,Bundle const& bundle) {
    auto const& defaults=bundle.compat.at("defaults").at("animations");
    auto swim=detail::find(defaults,"swimming");
    waterSurface(p,s,swim?std::clamp(detail::setting(*swim,"surface_grace_distance",1.35),.25,4.):1.35);
}
} // namespace

std::array<int,2> replicatedHands(::Player& p) {
    return {token(p.getCarriedItem()),token(p.getOffhandSlot())};
}

Sample captureReplicated(::Player& p,Bundle const& bundle,ReplicatedMotion& prev,int timelineTick,bool epic) {
    Sample s;
    if (!p.hasRuntimeID() || !p.mLevel || !p.isAlive() || p.isLocalPlayer()) return s;
    s.actor=std::uint64_t(p.getRuntimeID().rawID);
    s.dimension=int(p.getDimensionId());
    capturePosture(p,s);
    if (timelineTick>=0) s.tick=timelineTick;
    captureEntry(p,s);
    measureSurface(p,s,bundle);
    bool blocking=captureEquipment(p,s,bundle,epic);
    auto damage=p.getEntityContext().tryGetComponent<MobHurtTimeComponent>();
    int hurt=damage ? int(damage->mValue) : 0;
    bool blocked=s.shield && (p.getStatusFlag(ActorFlags::BlockedUsingShield) ||
                              p.getStatusFlag(ActorFlags::BlockedUsingDamagedShield));
    int swing=int(p.mSwingTime);
    auto const& bounds=p.getAABB();
    auto center=bounds.center();
    double x=center.x,y=bounds.min.y,z=center.z;
    auto elapsed=std::int64_t(s.tick)-prev.tick;
    if (prev.ready && timelineTick>=0 && elapsed>1 && elapsed<=4) {
        // The Playback clock can advance several ticks between captures.
        // Reject teleports before averaging, and infer no missed action edges.
        s.trackRemote(x-prev.x,y-prev.y,z-prev.z);
        s.forward/=double(elapsed);
        s.right/=double(elapsed);
        s.vertical/=double(elapsed);
    }
    if (prev.ready && elapsed==1) {
        s.trackRemote(x-prev.x,y-prev.y,z-prev.z);
        s.hurt=hurt>prev.hurt || (blocked && !prev.blocked);
        s.hurtBackward=std::cos(double(p.mHurtDir)*(std::numbers::pi/180.))>=0.;
        if (prev.held==s.item && s.group=="FISHING_ROD" && prev.fishing!=s.fishing)
            s.phase=s.fishing?"cast":"reel";
        // Only the replicated swing edge is observable. Never substitute
        // the viewer's mouse, mining target or locally selected emote.
        s.attack=!s.spectator && !blocking && !s.usingItem && swing>0 &&
                 (prev.swing<=0 || swing<prev.swing);
    }
    prev={x,y,z,s.tick,hurt,swing,true,blocked,s.fishing,s.item};
    return s;
}


Sample capture(LocalPlayer& p,Bundle const& bundle,bool epic) {
    Sample s;
    unsigned index=unsigned(p.getClientSubId());
    if (index>=tracks.size() || !p.hasRuntimeID() || !p.mLevel || !p.isAlive()) return s;
    auto who=identity(p);
    s.actor=who.actor;
    s.dimension=who.dimension;
    capturePosture(p,s);
    auto pos=p.getPosition();
    captureEntry(p,s);
    ambient::Scan music;
    {
        std::lock_guard guard(lock);
        if (tracks[index].who==who) music=tracks[index].music;
    }
    ambient::observe(p,s,bundle,music);
    measureSurface(p,s,bundle);
    auto& ctx=p.getEntityContext();
    if (auto input=ctx.tryGetComponent<MoveInputComponent>()) {
        auto const& axes=*input->mMove;
        if (std::isfinite(double(axes.x)) && std::isfinite(double(axes.y))) {
            s.hasAxes=true;
            s.inputForward=std::clamp(double(axes.y),-1.,1.);
            s.inputRight=std::clamp(-double(axes.x),-1.,1.);
            s.directionMagnitude=std::min(1.,std::hypot(s.inputRight,s.inputForward));
        }
        using F=::MoveInputState::Flag;
        auto down=[&](F f) { return input->mRawInputState->mFlagValues->test(unsigned(f)); };
        s.dive.jump=down(F::JumpDown) || down(F::JumpInputCurrentlyDown);
        s.dive.sneak=down(F::SneakDown) || down(F::SneakInputCurrentlyDown);
        s.flightSprint=down(F::SprintDown);
    }
    auto damage=ctx.tryGetComponent<MobHurtTimeComponent>();
    int hurt=damage ? int(damage->mValue) : 0;
    bool blocking=captureEquipment(p,s,bundle,epic);
    auto const& main=p.getCarriedItem();
    auto const& off=p.getOffhandSlot();
    auto loaded=[](ItemStack const& stack) { return stack.mChargedItem && !stack.mChargedItem->isNull(); };
    s.chargedCrossbow=(s.equipment.mainGroup=="CROSSBOW" && loaded(main)) ||
                      (s.equipment.offGroup=="CROSSBOW" && loaded(off));
    bool blocked=s.shield && (p.getStatusFlag(ActorFlags::BlockedUsingShield) ||
                              p.getStatusFlag(ActorFlags::BlockedUsingDamagedShield));
    bool muted=s.spectator || p.getItemUseDuration()>0 || blocking;
    bool breaking=p.mDestroyingBlock;
    int slot=p.getSelectedItemSlot(),id=token(main);
    s.slot=slot;
    double yaw=s.yaw*(std::numbers::pi/180.);
    double hurtAngle=double(p.mHurtDir)*(std::numbers::pi/180.);
    std::lock_guard guard(lock);
    auto& prev=tracks[index];
    bool adjacent=prev.who==who && std::int64_t(s.tick)-prev.tick==1;
    if (adjacent) {
        double dx=pos.x-prev.x, dy=pos.y-prev.y, dz=pos.z-prev.z;
        // A teleport, seek or invalid coordinate must not start a stride.
        if (std::hypot(dx,dz)<=8. && std::abs(dy)<=8. && std::isfinite(yaw)) {
            s.forward=std::cos(yaw)*dz-std::sin(yaw)*dx;
            s.right=-std::cos(yaw)*dx-std::sin(yaw)*dz;
            s.vertical=dy;
        }
        s.hurt=hurt>prev.hurt || (blocked && !prev.blocked);
        s.hurtBackward=std::cos(hurtAngle)>=0.;
        if (prev.held==s.item && s.group=="FISHING_ROD" && prev.fishing!=s.fishing)
            s.phase=s.fishing?"cast":"reel";
    }
    auto swing=std::exchange(prev.pending,Swing{});
    auto age=std::int64_t(s.tick)-swing.tick;
    bool fresh=!muted && swing.who==who && swing.slot==slot && swing.item==id && age>=0 && age<=1;
    s.mining=!muted && (breaking || (fresh && swing.mine));
    s.attack=fresh && !s.mining;
    if (s.attack) s.attackStart=swing.start;
    // Java observes startAttack for both blocks and entities. Use a fresh
    // accepted main-hand swing, ignoring repeats during continuous mining.
    if (fresh && s.equipment.mainGroup=="SPEAR" && (!s.mining || !adjacent || !prev.mining))
        s.spearStart=swing.time;
    if (prev.who!=who || s.tick!=prev.tick)
        events::inbox.take(s,index,who.level,slot,main.isNull()?std::string_view{}:main.getTypeName(),
            main.isNull()?-1:main.getAuxValue(),off.isNull()?std::string_view{}:off.getTypeName(),
            off.isNull()?-1:off.getAuxValue(),muted || s.attack || s.mining);
    prev={who,s.tick,hurt,pos.x,pos.y,pos.z,blocked,s.fishing,s.item,{},music,s.mining};
    return s;
}

void resetCapture() {
    std::lock_guard guard(lock);
    tracks={};
    events::inbox.reset();
}
bool hookCapture() {
    if (!installed) installed=MovesSwing::hook()>=0;
    if (installed && events::start()) return true;
    if (installed && MovesSwing::unhook()) installed=false;
    return false;
}
bool unhookCapture() {
    if (!events::stop() || (installed && !MovesSwing::unhook())) return false;
    installed=false;
    resetCapture();
    return true;
}
} // namespace punchy_moves
