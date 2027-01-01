#include "MovesCameraState.h"
#include "MovesMotion.h"
#include "MovesAim.h"
#include "MovesDiagnostics.h"
#include "ll/api/Versions.h"
#include "mc/client/hitresult/HitDetectSystem.h"
#include "mc/world/phys/HitDetection.h"
#include <cstring>
#include "ll/api/memory/Hook.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/options/IOptionRegistry.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/client/renderer/game/LevelRendererPlayer.h"
#include "mc/deps/renderer/Camera.h"
#include "mc/entity/systems/VanillaOffsetSystem.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/options/option_types/FloatOption.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ShapeType.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/phys/HitResult.h"
#include <Windows.h>
#include <bit>
#include <mutex>

namespace punchy_moves::camera {
namespace {
using namespace detail;
constexpr unsigned slots=4;
// localPlayerTurn receives sensitivity-adjusted degrees. Its vertical input
// has the opposite sign to actor pitch. The same convention applies on exit.
Angles orbitInput(float horizontal,float vertical) {
    return {horizontal,-vertical};
}
Angles orbitRelease(Angles current,Angles desired) {
    return {std::remainder(desired.yaw-current.yaw,360.f),current.pitch-desired.pitch};
}
float fractionOfStep(float rate,float seconds,float alpha) {
    if (!(seconds>0.f) || alpha==0.f || alpha==1.f) return alpha;
    return std::expm1(-rate*seconds*alpha)/std::expm1(-rate*seconds);
}
using aim::Snapshot;
struct Frame {
    std::mutex rayLock;
    std::optional<Snapshot> rendered;
    unsigned slot{};
    std::uintptr_t token{};
    std::uint64_t actor{};
    int dimension{},tick{};
    Output output{};
    movement::SwimHeightFrame swimming;
    Angles offset{};
    bool orbit{};
    std::atomic<Angles> freeView{};
    float interval{};
    float fov{},width{};
    std::atomic<bool> applied{},hide{},oriented{};
    Angles target(Angles a) const {
        return (orbit?freeView.load():a).offset(offset.yaw,offset.pitch);
    }
    // CameraMixin and CameraCollisionRecovery use continuous exponential
    // responses. Preserve tick endpoints and interpolate the same response
    // for intervening frames. The activation transition has its own easing.
    Output at(float alpha) const {
        auto lens=output.at(output.moving?alpha:fractionOfStep(12.f,interval,alpha));
        lens.fov=output.at(alpha).fov;
        auto travel=output.travel(fractionOfStep(7.f,interval,alpha));
        return {lens,lens,travel,travel,output.moving};
    }
    bool recent(int now) {
        if (applied && oriented) return true;
        std::lock_guard lock(rayLock);
        return rendered && rendered->tick<=now && static_cast<long long>(now)-rendered->tick<=4;
    }
};
std::array<std::atomic<std::shared_ptr<Frame>>,slots> frames;
std::array<State,slots> states;
std::mutex lifecycle,control;
std::atomic<unsigned> inFlight{};
std::atomic<bool> enabled{};
bool positionHook{},viewHook{},fovHook{},inputHook{};
Profiles library;
thread_local bool sampling{},aligning{},probingPivot{};
struct Guard {
    Guard() { ++inFlight; }
    ~Guard() { --inFlight; }
};
struct Scope {
    bool& flag;
    bool previous;
    explicit Scope(bool& flag):flag(flag),previous(flag) { flag=true; }
    ~Scope() { flag=previous; }
};
V vec(::Vec3 a) { return {a.x,a.y,a.z}; }
::Vec3 native(V v) { return {v.x,v.y,v.z}; }
std::uintptr_t token(::Actor const& actor) { return reinterpret_cast<std::uintptr_t>(&actor); }
// Combat owns body and camera. A build-mode TPS offset owns only the
// camera and can change between the player tick and the render hooks.
constexpr std::uint32_t shoulder=1u, setup=2u, combat=4u;
std::uint32_t authority(unsigned slot,std::uint64_t actor) noexcept {
    HMODULE module{};
    if (!GetModuleHandleExW(0,L"fABsEpicFight.dll",&module)) return 0;
    using CameraQuery=std::uint32_t (*)(std::uint32_t,std::uint64_t);
    auto mode=std::bit_cast<int (*)()>(GetProcAddress(module,"EpicFight_InCombatV1"));
    auto query=std::bit_cast<CameraQuery>(GetProcAddress(module,"EpicFight_CameraV1"));
    auto flags=query?query(slot,actor):0u;
    // Older Epic Fight builds report build mode but still shift the
    // bow camera. Without a pivot query only the body can opt in safely.
    if (!mode || mode()!=0 || !query || flags>3u) flags|=combat;
    FreeLibrary(module);
    return flags;
}
bool local(::LocalPlayer const& p) {
    auto& c=p.mClient;
    auto* camera=c.getCameraActor();
    if (!camera) camera=c.getCameraTargetActor();
    return c.getLocalPlayer()==&p && camera==&p && p.hasRuntimeID() && !p.mRemoved && p.mLevel &&
           p.isAlive() && !p.isSleeping() && !p.isSpectator();
}
std::shared_ptr<Frame> find(::Actor const* actor) {
    if (!actor || !enabled.load()) return {};
    for (auto& slot:frames) {
        auto frame=slot.load();
        if (!frame || frame->token!=token(*actor)) continue;
        if (!actor->isLocalPlayer() || !currentFrame(int(actor->mTickCount),frame->tick) ||
            int(actor->getDimensionId())!=frame->dimension || !actor->hasRuntimeID() ||
            std::uint64_t(actor->getRuntimeID().rawID)!=frame->actor) return {};
        auto& p=static_cast<::LocalPlayer const&>(*actor);
        if (!local(p) || p.mClient.getOptions().getPlayerViewPerspective()!=1 ||
            authority(frame->slot,frame->actor)) return {};
        return frame;
    }
    return {};
}
float fovOption(::IOptionRegistry const& options) {
    auto opt=options.getIfValid(::OptionID::FieldOfView);
    if (opt && *opt && (*opt)->mImpl && (*opt)->mImpl->mOptionType==::OptionType::Float) {
        float value=static_cast<::FloatOption const*>(*opt)->mValue;
        if (value>=1.f && value<=179.f) return value;
    }
    return 70.f;
}
Angles angles(::Actor const& actor,float alpha) {
    auto look=actor.getViewVector(alpha);
    float yaw=look.x*look.x+look.z*look.z<.0000001f?actor.getRotation().y:
              glm::degrees(std::atan2(-look.x,look.z));
    return {yaw,glm::degrees(std::asin(std::clamp(-look.y,-1.f,1.f)))};
}

V eyeOf(::LocalPlayer const& player,float alpha) {
    return vec(player.getInterpolatedPosition(alpha))+(vec(player.getEyePos())-vec(player.getPosition()));
}

aim::Ray shoulderRay(Frame const& f,float alpha,Axes const& target,V eye) {
    auto pose=f.at(alpha);
    eye.y+=float(f.swimming.cameraShift(eye.y,alpha));
    return {eye+target.offset(pose.current)*pose.fraction,target.forward};
}

void record(Frame& f,::LocalPlayer const& player,float alpha,Axes const& target,
            V camera,::mce::Camera& viewport,glm::mat4 const& view) {
    V eye=eyeOf(player,alpha);
    auto fallback=shoulderRay(f,alpha,target,eye);
    auto matrix=viewport.projectionMatrixStack->stack->empty()?std::optional<aim::Ray>{}:
                aim::unproject(view,viewport.getProjectionMatrix());
    auto ray=aim::rendered(fallback,camera,matrix);
    std::lock_guard lock(f.rayLock);
    f.rendered=Snapshot{ray,eye,f.tick};
}

bool correct(Frame& f,::LocalPlayer& player,float alpha,aim::Reach reach,::HitResult& solid) {
    std::optional<Snapshot> snap;
    {
        std::lock_guard lock(f.rayLock);
        snap=f.rendered;
    }
    auto eye=eyeOf(player,alpha);
    auto ray=aim::forPick(snap,f.tick,eye,[&] {
        return shoulderRay(f,alpha,Axes(f.target(angles(player,alpha))),eye);
    });
    auto scan=aim::scan(ray,eye,reach);
    if (!scan) return false;
    auto& region=player.getDimension().getBlockSourceFromMainChunkSource();
    auto clip=[&](V from,V to,::ShapeType type) {
        return region.clip(native(from),native(to),false,type,int(glm::length(to-from)*2.f)+4,
            false,false,&player,[](::BlockSource const&,::Block const&,bool) { return true; },false);
    };
    auto block=clip(scan->from,scan->to,::ShapeType::Outline);
    std::optional<V> wall,victim;
    if (block.mType==HitResultType::Tile) wall=vec(block.mPos);
    auto entity=::HitDetection::getClosestHitResult(region,&player,&player,native(scan->from),
                                                    native(wall.value_or(scan->to)));
    if (entity.mType==HitResultType::Entity) {
        auto* actor=entity.getEntity();
        if (actor && actor!=&player && !actor->isSpectator() && !actor->mRemoved &&
            !player.isRiding(actor)) victim=vec(entity.mPos);
    }
    auto choice=aim::choose(*scan,wall,victim,
        [&](V start,V end) {
            auto result=clip(start,end,::ShapeType::Outline);
            return result.mType==HitResultType::Tile && result.mBlock==block.mBlock;
        },
        [&](V start,V end)->std::optional<V> {
            auto result=clip(start,end,::ShapeType::Collision);
            if (result.mType==HitResultType::Tile) return vec(result.mPos);
            return {};
        });
    if (choice==aim::Choice::Block) solid=block;
    else if (choice==aim::Choice::Entity) solid=entity;
    else {
        ::HitResult miss{};
        miss.mType=HitResultType::NoHit;
        miss.mStartPos=native(scan->from);
        miss.mRayDir=native(ray.forward);
        miss.mPos=native(scan->to);
        solid=miss;
    }
#ifdef PUNCHY_MOVES_TRACE
    static std::atomic<unsigned> traces{};
    if (traces++<6 || f.tick%80==0)
        trace::write("Shoulder ray",f.tick,snap?snap->tick:-1,reach.block,reach.entity,
                     scan->from.x,scan->from.y,scan->from.z,int(solid.mType),
                     solid.mPos.x,solid.mPos.y,solid.mPos.z);
#endif
    return true;
}

std::uintptr_t evaluateAddress{};
bool aimHook{},aimAttempted{};
// Run the native evaluation first, outside our pivot shift. The separate
// cursor, liquid and Physics Pro water selections stay with their owners.
LL_TYPE_INSTANCE_HOOK(MovesSelection,ll::memory::HookPriority::High,HitDetectSystem,evaluateAddress,void,
    ::IClientInstance& client,float alpha,::Actor& camera,::LocalPlayer& player,bool picking,
    ::HitResult& solid,::HitResult& liquid) {
    Guard guard;
    bool nested=sampling;
    Scope scope(sampling);
    origin(client,alpha,camera,player,picking,solid,liquid);
    if (nested || !enabled || !(alpha>=0.f && alpha<=1.f) || picking || &camera!=&player) return;
    auto f=find(&player);
    if (!f) return;
    auto* vehicle=player.getVehicle();
    bool water=player.isInWater() || (vehicle && vehicle->isInWater());
    bool owned=aim::eligible(picking,client.getHitDetectSystem()==this && client.getLocalPlayer()==&player,
            client.isInGameInputEnabled() && client.getMouseGrabbed(),client.getCurrentInputMode()==InputMode::Touch,
            solid.mIndirectHit,solid.mIsHitLiquid || liquid.mIsHitLiquid,
            water && GetModuleHandleW(L"fABsPhysicsPro.dll"));
#ifdef PUNCHY_MOVES_TRACE
    static std::atomic<unsigned> evaluations{};
    if (evaluations++<5) trace::write("Shoulder view",f->tick,owned,solid.mIndirectHit,solid.mIsHitLiquid,
                                    liquid.mIsHitLiquid,water,mPickRange,mInteractRange,player.getPickRange());
#endif
    if (!owned) return;
    try {
        auto range=aim::reach(mPickRange,mInteractRange,player.getPickRange());
        if (!correct(*f,player,alpha,range,solid)) {
#ifdef PUNCHY_MOVES_TRACE
            static std::atomic<unsigned> skips{};
            if (skips++<5) trace::write("Shoulder native",f->tick,mPickRange,mInteractRange,range.block);
#endif
        }
    } catch (...) {
        // Retain the original pick on a failed world query.
    }
}

// The pinned client has no exported _evaluateType thunk. Match the SDK
// virtual signature and layout used by Physics Pro's WaterPick. LL hooks
// the method itself, leaving the shared dispatch table unchanged.
bool attachSelection(::IClientInstance& client) {
#if defined(_WIN32) && defined(_MSC_VER) && defined(_M_X64)
    using Evaluate=void (HitDetectSystem::*)(::IClientInstance&,float,::Actor&,::LocalPlayer&,
                                             bool,::HitResult&,::HitResult&);
    static_assert(std::is_same_v<decltype(&HitDetectSystem::_evaluateType),Evaluate>);
    static_assert(sizeof(HitDetectSystem)==1120 && alignof(HitDetectSystem)==8 && sizeof(Evaluate)==8);
    auto version=ll::getLoaderVersion();
    if (!ll::isClient() || version.major!=26 || version.minor!=60 || version.patch!=14) return false;
    auto* system=client.getHitDetectSystem();
    if (!system) return false;
    using ll::memory::getVtableIndex;
    if (getVtableIndex(&HitDetectSystem::reset).value_or(1)!=1 ||
        getVtableIndex(&HitDetectSystem::tick).value_or(2)!=2 ||
        getVtableIndex(&HitDetectSystem::evaluate).value_or(3)!=3 ||
        getVtableIndex(&HitDetectSystem::_evaluateType).value_or(4)!=4) return false;
    void const* table{};
    std::memcpy(&table,static_cast<void const*>(system),sizeof(table));
    if (!table) return false;
    std::array<std::uintptr_t,5> entries{};
    std::memcpy(entries.data(),table,sizeof(entries));
    auto address=entries.back();
    if (!address || (evaluateAddress && evaluateAddress!=address) ||
        std::count(entries.begin(),entries.end(),address)!=1) return false;
    evaluateAddress=address;
    return MovesSelection::hook()>=0;
#else
    return false;
#endif
}

LL_STATIC_HOOK(MovesPivot,ll::memory::HookPriority::Normal,&VanillaOffsetSystem::getCameraPosition,
               ::Vec3,::Actor const& actor,float alpha) {
    Guard guard;
    auto eye=origin(actor,alpha);
    if (sampling || !(alpha>=0.f && alpha<=1.f)) return eye;
    auto f=find(&actor);
    if (!f) return eye;
    auto a=angles(actor,alpha);
    auto pose=f->at(alpha);
    auto delta=pivotShift(Axes(a),Axes(f->target(a)),pose.current,pose.fraction);
    delta.y+=float(f->swimming.cameraShift(eye.y,alpha));
    if (!std::isfinite(glm::dot(delta,delta))) return eye;
    f->hide=pose.hide(1.f,f->width);
    f->applied=true;
    return eye+native(delta);
}
LL_TYPE_INSTANCE_HOOK(MovesFov,ll::memory::HookPriority::Normal,LevelRendererPlayer,
                      &LevelRendererPlayer::getFov,float,float alpha,bool variable) {
    Guard guard;
    auto value=origin(alpha,variable);
    if (!variable || !(alpha>=0.f && alpha<=1.f) || !std::isfinite(value)) return value;
    auto f=find(mClientInstance.getLocalPlayer());
    if (!f || !f->applied) return value;
    return value*(f->output.at(alpha).fov/f->fov);
}
LL_TYPE_INSTANCE_HOOK(MovesOrientation,ll::memory::HookPriority::Normal,LevelRendererPlayer,
                      &LevelRendererPlayer::setupCamera,void,::mce::Camera& camera,float alpha) {
    Guard guard;
    origin(camera,alpha);
    if (!(alpha>=0.f && alpha<=1.f) || &camera!=&mClientInstance.getCamera()) return;
    auto* player=mClientInstance.getLocalPlayer();
    auto f=find(player);
    if (!f || !f->applied || camera.viewMatrixStack->stack->empty()) return;
    f->oriented=true;
    auto a=angles(*player,alpha);
    if (!std::isfinite(a.yaw) || !std::isfinite(a.pitch)) return;
    auto& view=*camera.viewMatrixStack->getTop()._m;
    auto target=Axes(f->target(a));
    if (f->orbit || f->offset.yaw!=0.f || f->offset.pitch!=0.f) {
        view=orient(view,Axes(a),target);
        camera.updateViewMatrixDependencies();
    }
    record(*f,*player,alpha,target,vec(*mCameraPos),camera,view);
}
LL_TYPE_INSTANCE_HOOK(MovesTurn,ll::memory::HookPriority::Normal,LocalPlayer,
                      &LocalPlayer::localPlayerTurn,void,::Vec2 const& delta) {
    Guard guard;
    if (!aligning && !sampling && mClient.isInGameInputEnabled() && mClient.getMouseGrabbed()) {
        auto f=find(this);
        if (f && f->orbit) {
            auto input=orbitInput(delta.y,delta.x);
            if (turnFreeCamera(f->slot,input.yaw,input.pitch)) return;
        }
    }
    origin(delta);
}

bool removeHooks() {
    if (aimHook) { if (!MovesSelection::unhook()) return false;aimHook=false; }
    aimAttempted=false;
    if (inputHook) { if (!MovesTurn::unhook()) return false;inputHook=false; }
    if (viewHook) { if (!MovesOrientation::unhook()) return false;viewHook=false; }
    if (fovHook) { if (!MovesFov::unhook()) return false;fovHook=false; }
    if (positionHook) { if (!MovesPivot::unhook()) return false;positionHook=false; }
    return true;
}
} // namespace

// Only the current thread's raw camera sample requests an unshifted eye.
extern "C" __declspec(dllexport) std::uint32_t PunchyMoves_CameraProbeV1() noexcept {
    return probingPivot?1u:0u;
}
bool cameraKeysAvailable() noexcept {
    return !authority(0,0);
}
bool foreignEditor() noexcept {
    return (authority(0,0)&setup)!=0;
}

void publish(unsigned slot,::LocalPlayer& player,Sample const& sample,
             Settings const& settings,ModeSignal epic,bool activeWorld,
             movement::SwimHeightFrame const& swimming) {
    if (slot>=slots) return;
    std::lock_guard lock(control);
    auto old=frames[slot].load();
    auto& s=states[slot];
    auto owner=authority(slot,sample.actor);
    if (!enabled || !activeWorld || !sample.actor || sample.foreign || sample.spectator ||
        slot!=unsigned(player.getClientSubId()) ||
        epic==ModeSignal::Combat || epic==ModeSignal::Unknown || !local(player) ||
        std::uint64_t(player.getRuntimeID().rawID)!=sample.actor ||
        int(player.mTickCount)!=sample.tick || int(player.getDimensionId())!=sample.dimension ||
        (owner&(combat|setup))) {
        frames[slot].store(nullptr);
        s.suspend();
        return;
    }
    s.bind(sample,token(player));
    // Keep a fresh standby frame for the exit tick in either hook order.
    // Home and F5 still control the player's preference outside TPS Setup.
    if (owner&shoulder) s.stopOrbit(false);
    // A catch-up tick or slow frame may have no new camera setup.
    if (s.orbit && old && old->orbit && !old->recent(sample.tick)) s.stopOrbit(false);
    auto& options=player.mClient.getOptions();
    int view=options.getPlayerViewPerspective();
    auto dt=s.ready?float(std::clamp(std::int64_t(sample.tick)-s.tick,std::int64_t(0),std::int64_t(2)))*.05f:.05f;
    int desired=s.perspective(sample,settings,view,dt);
    if (s.release) {
        Scope scope(aligning);
        auto current=player.getRotation();
        auto input=orbitRelease({current.y,current.x},*s.release);
        player.localPlayerTurn({input.pitch,input.yaw});
        s.release.reset();
    }
    if (desired!=view) options.setPlayerViewPerspective(desired);
    if (!s.transition.active || options.getPlayerViewPerspective()!=1) {
        frames[slot].store(nullptr);
        return;
    }
    if (!aimAttempted && player.mClient.getHitDetectSystem()) {
        aimAttempted=true;
        aimHook=attachSelection(player.mClient);
#ifdef PUNCHY_MOVES_TRACE
        trace::write("Shoulder selection hook",aimHook);
#endif
    }
    Scope scope(sampling);
    s.look=angles(player,1);
    if (!std::isfinite(s.look.yaw) || !std::isfinite(s.look.pitch)) { s.suspend();return; }
    auto f=std::make_shared<Frame>();
    f->slot=slot;f->token=s.token;f->actor=sample.actor;f->dimension=s.dimension;f->tick=s.tick;
    // Input evaluation can precede this tick's first render, as in Java.
    if (!(owner&shoulder) && old && old->actor==f->actor && old->dimension==f->dimension && old->token==f->token) {
        std::lock_guard rayLock(old->rayLock);
        f->rendered=old->rendered;
    }
    f->interval=dt;
    f->swimming=swimming;
    f->orbit=s.orbit.has_value();
    if (s.orbit) {
        if (!old || !old->orbit) s.orbit=s.look;
        f->freeView.store(*s.orbit);
    }
    f->offset={safe(settings.rotationYaw,-30,30,0),safe(settings.rotationPitch,-30,30,0)};
    f->fov=fovOption(options);
    auto eye=[&]{
        Scope raw(probingPivot);
        return vec(::VanillaOffsetSystem::getCameraPosition(player,1));
    }();
    auto& region=player.getDimension().getBlockSourceFromMainChunkSource();
    bool fence=false;
    if (sample.grounded && settings.fenceCamera && library.fence.speed) {
        auto const& name=region.getBlock(player.getBlockPosCurrentlyStandingOn(&player)).getTypeName();
        fence=name=="minecraft:fence" || name.ends_with("_fence");
    }
    auto const& box=player.getAABB();
    f->width=box.max.x-box.min.x;
    auto clip=[&](V a,V b,::ShapeType type)->std::optional<V> {
        auto hit=region.clip(native(a),native(b),false,type,int(glm::length(b-a)*2.f)+4,
            false,false,&player,[](::BlockSource const&,::Block const&,bool) { return true; },false);
        if (hit.mType==HitResultType::Tile) return vec(hit.mPos);
        return {};
    };
    eye.y+=float(swimming.cameraShift(eye.y,1.));
    s.advance(library,sample,settings,dt,eye,Axes(f->target(s.look)),f->fov,fence,
              vec(box.min),vec(box.max),eyeOf(player,1.f),player.getPickRange(),
              [&](V a,V b) { return clip(a,b,::ShapeType::Collision); },
              [&](V a,V b) { return clip(a,b,::ShapeType::Outline); });
    f->output=s.output;
    // A world body pass can precede the first pivot query for this tick.
    // Pre-arm only if both ends of this transition step are inside the mask.
    f->hide=f->output.moving && f->output.hide(0.f,f->width) && f->output.hide(1.f,f->width);
    frames[slot].store(std::move(f));
}

void profiles(Bundle const& bundle) {
    Profiles imported(bundle);
    std::lock_guard lock(control);
    library=std::move(imported);
}
void reset() {
    std::lock_guard lock(control);
    for (auto& f:frames) f.store(nullptr);
    states={};
}
bool orbiting(unsigned slot,std::uint64_t actor,int tick) {
    if (slot>=slots || !enabled) return false;
    auto f=frames[slot].load();
    return f && f->actor==actor && f->tick==tick && f->orbit && !authority(slot,actor);
}
bool applied(unsigned slot,std::uint64_t actor,int tick) {
    if (slot>=slots || !enabled) return false;
    auto f=frames[slot].load();
    return f && f->actor==actor && f->tick==tick && f->applied && !authority(slot,actor);
}
bool hideAvatar(unsigned slot,std::uint64_t actor,int tick) {
    if (slot>=slots || !enabled) return false;
    auto f=frames[slot].load();
    return f && f->actor==actor && f->tick==tick && f->hide &&
           (f->applied || f->output.moving) && !authority(slot,actor);
}
std::optional<bool> toggle(unsigned slot) {
    std::lock_guard lock(control);
    if (slot>=slots || !enabled) return {};
    return states[slot].toggle();
}
void setEnabled(unsigned slot,bool on) {
    std::lock_guard lock(control);
    if (slot<slots && enabled && states[slot].actor) states[slot].command=on;
}
void vanillaPerspective(unsigned slot) {
    std::lock_guard lock(control);
    if (slot>=slots) return;
    states[slot].manual();
    frames[slot].store(nullptr);
}
bool toggleFreeCamera(unsigned slot,bool* active) {
    std::lock_guard lock(control);
    if (slot>=slots || !enabled) return false;
    auto f=frames[slot].load();
    if (!states[slot].toggleOrbit(f && !authority(slot,f->actor) && f->recent(f->tick))) return false;
    if (active) *active=states[slot].orbit.has_value();
    return true;
}
bool turnFreeCamera(unsigned slot,float yawDegrees,float pitchDegrees) {
    std::lock_guard lock(control);
    if (slot>=slots || !enabled || !states[slot].turn(yawDegrees,pitchDegrees)) return false;
    // Java reads the latest orbit every render, including between game ticks.
    auto f=frames[slot].load();
    if (f && f->orbit) f->freeView.store(*states[slot].orbit);
    return true;
}
bool install() {
    std::lock_guard lock(lifecycle);
    if (enabled) return true;
    if (!positionHook) positionHook=MovesPivot::hook()>=0;
    if (positionHook && !fovHook) fovHook=MovesFov::hook()>=0;
    if (fovHook && !viewHook) viewHook=MovesOrientation::hook()>=0;
    if (viewHook && !inputHook) inputHook=MovesTurn::hook()>=0;
    if (!positionHook || !fovHook || !viewHook || !inputHook) { removeHooks();return false; }
    reset();
    enabled=true;
    return true;
}
bool uninstall() {
    std::lock_guard lock(lifecycle);
    enabled=false;
    reset();
    return !inFlight && removeHooks() && !inFlight;
}
} // namespace punchy_moves::camera
