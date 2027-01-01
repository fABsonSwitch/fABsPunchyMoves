#include "MovesBody.h"
#include "MovesClimb.h"
#include "MovesCamera.h"
#include "MovesFaceRender.h"
#include "MovesRig.h"
#include "MovesDiagnostics.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/options/IOptionRegistry.h"
#include "mc/client/gui/screens/ScreenContext.h"
#include "mc/client/model/models/DataDrivenGeometry.h"
#include "mc/client/model/models/DataDrivenModel.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/client/renderer/BaseActorRenderContext.h"
#include "mc/client/renderer/actor/ActorRenderData.h"
#include "mc/client/renderer/actor/v2/GameplayRelatedRenderData.h"
#include "mc/client/renderer/actor/v2/RequestedDataDrivenRender.h"
#include "mc/client/renderer/actor/v2/DataDrivenRendererV2.h"
#include "mc/client/world/actor/animation/ClientAnimationComponent.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/world/actor/ActorFlags.h"
#include "mc/world/actor/RenderParams.h"
#include "mc/world/actor/animation/ActorAnimationControllerPlayer.h"
#include "mc/world/actor/animation/BoneOrientation.h"
#include "mc/world/actor/animation/BoneTransformType.h"
#include "mc/world/level/Level.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/Item.h"
#include <string>
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>
#include <mutex>

namespace punchy_moves::body {
namespace {
using Bones=std::vector<::BoneOrientation>;
using WorldPlayer=::Player;
using Raw=rig::Raw;
static_assert(sizeof(::BoneOrientationTransform)==sizeof(Raw));
static_assert(int(::BoneTransformType::Position)==0 && int(::BoneTransformType::Rotation)==1 &&
              int(::BoneTransformType::Scale)==2);
std::mutex lifecycle;
std::atomic<Lookup> lookup{};
std::atomic_uint64_t generation{},stock{},epic{},rejected{},foreign{},socketWrites{},socketPasses{};
std::atomic_uint32_t active{};
bool v2Hook{},directHook{},geometryHook{},controllerHook{};
thread_local unsigned controllers{};

struct Guard {
    Guard() { ++active; }
    ~Guard() { --active; }
};
bool foreignMode(std::uint64_t actor) {
    HMODULE module{};
    if (!GetModuleHandleExW(0,L"fABsEpicFight.dll",&module)) return false;
    auto state=std::bit_cast<int (*)()>(GetProcAddress(module,"EpicFight_InCombatV1"));
    auto emote=std::bit_cast<int(*)(std::uint64_t)>(GetProcAddress(module,"EpicFight_EmoteV1"));
    bool owns=!state || state()!=0 || (emote && emote(actor));
    FreeLibrary(module);
    return owns;
}
// Keep only the stock item sockets Punchy expects to replace. An older
// paired client used both sockets whenever its DLL was present.
std::uint32_t socketMask(::Player& player) {
    HMODULE mod{};
    if (!GetModuleHandleExW(0,L"fABsPunchy.dll",&mod)) return 0;
    struct Release { HMODULE m; ~Release(){ FreeLibrary(m); } } release{mod};
    using Query=std::uint32_t(*)(char const*,char const*,std::uint32_t);
    auto query=std::bit_cast<Query>(GetProcAddress(mod,"Punchy_ThirdItemMaskV1"));
    if (!query) return 3;
    auto name=[](ItemStack const& item) {
        return item.isNull()?std::string{}:std::string{item.getTypeName()};
    };
    auto main=name(player.getCarriedItem()),off=name(player.getOffhandSlot());
    unsigned active=0;
    if (player.getItemUseDuration()>0)
        active=player.mItemInUse->mSlot->mContainerId==ContainerID::Offhand?2u:1u;
    auto mask=query(main.c_str(),off.c_str(),active);
    return mask<=3 ? mask : 3u;
}
Raw get(BoneOrientationTransform const& transform) {
    Raw data;
    std::memcpy(data.data(),std::addressof(transform),sizeof(data));
    return data;
}
void put(BoneOrientationTransform& transform,Raw const& data) {
    for (size_t i=0;i<3;++i) {
        auto& channel=transform.mData[i].get();
        channel.x=data[3*i]; channel.y=data[3*i+1]; channel.z=data[3*i+2];
    }
}

// One submitter per hierarchy. Request only raw position/rotation channels,
// never a live game pointer. Fall back to the original result on any mismatch.
bool parkour(Frame const& f,std::span<rig::Node const> nodes,rig::Result& result) noexcept {
    if (!f.allowParkour || f.remote || f.slot || !f.actor || result.layout.kind==rig::Kind::None) return false;
    HMODULE module{};
    if (!GetModuleHandleExW(0,L"fABsParcool.dll",&module)) return false;
    struct Release { HMODULE m; ~Release(){FreeLibrary(m);} } release{module};
    using Query=std::uint32_t (*)(std::uint32_t,std::uint64_t,int,int,float,float const*,float*,std::uint32_t);
    auto sample=std::bit_cast<Query>(GetProcAddress(module,"fABsParcool_SampleBodyV1"));
    if (!sample) return false;
    static_assert(rig::RightItem==8);
    std::array<float,48> rest{},live{};
    for (unsigned i=0;i<8;++i) {
        auto& node=nodes[result.layout.index[i]];
        std::copy_n(node.rest.begin(),6,rest.begin()+6*i);
        std::copy_n(node.live.begin(),6,live.begin()+6*i);
    }
    if (sample(f.slot,f.actor,f.tick,f.dimension,f.alpha,rest.data(),live.data(),48)!=1) return false;
    for (float value:live) if (!(std::abs(value)<=1024.f)) return false;
    result.write.reset();
    for (unsigned i=0;i<rig::Count;++i) {
        if (i==rig::RightItem || i==rig::LeftItem || result.layout.index[i]<0) continue;
        auto& node=nodes[result.layout.index[i]];
        auto& target=result.target[i];
        target=node.live;
        if (i<8) std::copy_n(live.begin()+6*i,6,target.begin());
        else std::copy_n(node.rest.begin(),6,target.begin()); // Unbent Java elbows and knees
        result.write.set(i);
    }
    return true;
}

struct Edit {
    std::shared_ptr<AnimationComponent> component;
    SkeletalHierarchyIndex hierarchy;
    std::int64_t serial;
    std::size_t count;
    rig::Result pose;
    std::array<Raw,rig::Count> saved{};
    // Vanilla look-at sets the head to entity-relative rotation. This
    // rig solves a local head under the torso, including inverse body turn.
    // Keep both in the same space just for this draw and its nested passes.
    bool restoreEntityHead{},delegated{},hideRoot{};
    int capeIndex{-1};
    Raw capeBefore{},capePinned{};
    bool capeEntity{};
    void pinCape(Bones& bones) {
        if (!pose.write[rig::Body]) return;
        if (capeIndex<0) {
            for (size_t i=0;i<bones.size();++i) {
                auto& b=bones[i];
                if (rig::capeOnBody({b.mName->getString(),int(b.mParentBoneIndex),int(b.mParentSkeletalHierarchyIndex),
                                     get(*b.mDefaultTransform),{}},pose.layout,int(hierarchy))) {
                    capeIndex=int(i);
                    capeBefore=get(*b.mTransform);
                    break;
                }
            }
        }
        if (capeIndex<0) return;
        auto& b=bones[size_t(capeIndex)];
        auto live=get(*b.mTransform);
        for(int i=0;i<3;++i) if(live[i]!=capePinned[i])capeBefore[i]=live[i];
        capePinned=rig::pinCape(live,get(*b.mDefaultTransform));
        if (b.mRotationRelativeMode==BoneAnimationRelativeMode::Entity) {
            b.mRotationRelativeMode=BoneAnimationRelativeMode::Parent;
            capeEntity=true;
        }
        put(*b.mTransform,capePinned);
    }
    void inheritHead(size_t index,Bones::value_type& bone) {
        if (index!=rig::Head) return;
        auto& mode=bone.mRotationRelativeMode;
        if (mode==BoneAnimationRelativeMode::Entity) {
            restoreEntityHead=true;
            mode=BoneAnimationRelativeMode::Parent;
        }
    }
    void refresh(Bones& bones) {
        if (bones.size()!=count) return;
        pinCape(bones);
        for (size_t i=0;i<rig::Count;++i) if (pose.write[i]) {
            auto& b=bones[size_t(pose.layout.index[i])];
            if (!rig::same(b.mName->getString(),rig::names[i])) continue;
            auto live=get(*b.mTransform);
            for (size_t j=0;j<live.size();++j)
                if (live[j]!=pose.target[i][j]) {
                    saved[i][j]=live[j];
                }
            if (delegated && (i!=rig::Root || !hideRoot))
                std::copy_n(live.begin()+6,3,pose.target[i].begin()+6);
            rig::preserveMasks(rig::Part(i),live,pose.target[i]);
            inheritHead(i,b);
            put(*b.mTransform,pose.target[i]);
        }
    }
    // The client owns the hash buckets. Reacquire the same hierarchy by
    // key after origin, just as apply walks the map before the draw.
    Bones* reacquire() const noexcept {
        for (auto& [key,joints]:*component->mBoneOrientations)
            if (key==hierarchy && joints.size()==count) return &joints;
        return nullptr;
    }
    void restore() const noexcept {
        auto* joints=reacquire();
        if (!joints) return;
        auto& current=*joints;
        if (capeIndex>=0 && rig::same(current[size_t(capeIndex)].mName->getString(),"cape")) {
            auto& b=current[size_t(capeIndex)];
            auto live=get(*b.mTransform);
            for(int i=0;i<3;++i) if(live[i]==capePinned[i])live[i]=capeBefore[i];
            put(*b.mTransform,live);
            if(capeEntity && b.mRotationRelativeMode==BoneAnimationRelativeMode::Parent)
                b.mRotationRelativeMode=BoneAnimationRelativeMode::Entity;
        }
        for (size_t i=0;i<rig::Count;++i) if (pose.write[i]) {
            auto& b=current[size_t(pose.layout.index[i])];
            if (!rig::same(b.mName->getString(),rig::names[i])) continue;
            auto live=get(*b.mTransform);
#ifdef PUNCHY_MOVES_TRACE
            if (i==rig::LeftArm && std::abs(pose.target[i][3])+std::abs(pose.target[i][5])>30) {
                static thread_local unsigned sampled{};
                if (sampled++%8==0 && sampled<512)
                    trace::write("After draw",serial,live[3],live[4],live[5],"target",pose.target[i][3],
                                 pose.target[i][4],pose.target[i][5],"matrix",(*b.mMatrix->_m)[1].x,(*b.mMatrix->_m)[1].y);
            }
#endif
            // Another scope can update one component after us. Only undo
            // channels still equal to the value this scope submitted.
            for (size_t j=0;j<live.size();++j)
                if (live[j]==pose.target[i][j]) live[j]=saved[i][j];
            put(*b.mTransform,live);
            if (i==rig::Head && restoreEntityHead &&
                b.mRotationRelativeMode==BoneAnimationRelativeMode::Parent)
                b.mRotationRelativeMode=BoneAnimationRelativeMode::Entity;
        }
    }
};
struct Scope {
    static inline thread_local Scope* top{};
    Scope* previous{top};
    BaseActorRenderContext* ctx{};
    Actor* direct{};
    std::uint64_t epoch{generation.load()};
    std::vector<Edit> edits;
    BaseActorRenderContext* directContext{};
    Scope(BaseActorRenderContext* frame, Actor* actor):ctx(frame),direct(actor) { top=this; }
    void submitFace() const noexcept {
        if (previous || edits.empty() || epoch!=generation.load() || !lookup.load()) return;
        for (auto const& edit:edits) {
            if (edit.delegated) continue;
            auto& params=*edit.component->mRenderParams;
            auto* render=ctx?ctx:directContext;
            if (!render || (!ctx && render!=params.mBaseActorRenderContext)) continue;
            auto* local=render->mClientInstance.getLocalPlayer();
            if (!local || params.mActor!=local || (direct && direct!=local) ||
                local->mAnimationComponent.get()!=edit.component.get()) continue;
            if (foreignMode(std::uint64_t(local->getRuntimeID().rawID))) return;
            auto* joints=edit.reacquire();
            int i=edit.pose.layout.index[rig::Head];
            if (!joints || i<0 || size_t(i)>=edit.count) continue;
            auto const& head=(*joints)[size_t(i)];
            if (!rig::same(head.mName->getString(),"head")) continue;
            face::draw(*render,*local,edit.serial,*head.mMatrix->_m);
            return;
        }
    }
    ~Scope() {
        top=previous;
        for (auto i=edits.rbegin();i!=edits.rend();++i) i->restore();
    }
    Scope(Scope const&)=delete;

    void apply(ClientAnimationComponent& component,Bones& bones) {
        auto fn=lookup.load();
        if (!fn || generation.load()!=epoch) return;
        auto n=bones.size();
        MOVES_STEP(2);
#ifdef PUNCHY_MOVES_TRACE
        auto* owner=component.mRenderParams->mActor;
        if (owner && owner->isLocalPlayer()) {
            MOVES_STEP(3);
            thread_local std::bitset<256> sets;
            if (n<256 && !sets[n]) {
                sets.set(n);
                trace::write("Player hierarchy",n,"same",owner->mAnimationComponent.get()==&component);
                for (auto& b:bones) {
                    auto v=get(*b.mDefaultTransform);
                    trace::write(b.mName->getString(),int(b.mParentBoneIndex),int(b.mParentSkeletalHierarchyIndex),
                       v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8]);
                }
            }
        }
#endif
        if (n!=17 && n!=22 && n!=26 && n!=75) return;
        MOVES_STEP(4);
        auto& params=*component.mRenderParams;
        auto* player=params.mActor;
        auto* render=ctx?ctx:params.mBaseActorRenderContext;
        if (!player || !render || (direct && player!=direct) || player->mAnimationComponent.get()!=&component ||
            !player->isPlayer() || !player->hasRuntimeID() ||
            player->mRemoved || !player->mLevel || !player->isAlive() || player->isSleeping() ||
            player->isSpectator() || player->isInvisible() || player->getStatusFlag(ActorFlags::IsInUi)) return;
        auto& screen=render->mScreenContext;
        MOVES_STEP(5);
        if (screen.isDrawingFirstPersonObjects || screen.isCapturingPanorama || screen.isDrawingUI ||
            screen.isDrawingPersistentUIElement || screen.isDrawingEditorSelectionHighlight ||
            render->mIsRenderingOnMap) return;
        auto* viewer=render->mClientInstance.getLocalPlayer();
        if (!viewer) return;
        bool remote=!player->isLocalPlayer();
        if (remote==(viewer==player)) return;
        // A nested avatar draw can have a clear hand-pass flag while the
        // active perspective is still first-person.
        int view=render->mClientInstance.getOptions().getPlayerViewPerspective();
        if (view!=1 && view!=2 && !(remote && view==0)) return;
        auto slot=std::uint32_t(screen.subClientId);
        MOVES_STEP(6);
        if (slot>=4 || !std::isfinite(render->mFrameAlpha)) return;
        auto& rigs=*component.mBoneOrientations;
        MOVES_STEP(7);
        auto entry=std::find_if(rigs.begin(),rigs.end(),[&](auto& kv) { return &kv.second==&bones; });
        if (entry==rigs.end()) return;
        auto key=entry->first;
        MOVES_STEP(8);
        std::int64_t frame=component.mLastUpdateFrame;
        for (auto* scope=this;scope;scope=scope->previous) for (auto& edit:scope->edits)
            if (edit.component.get()==&component && edit.hierarchy==key && edit.serial==frame) {
                edit.refresh(bones);
                return;
            }
        if (edits.size()>=16) return;
        MOVES_STEP(9);
        if (!remote && foreignMode(std::uint64_t(player->getRuntimeID().rawID))) { ++foreign; return; }
        float turn{};
        RemoteRig* accepted{};
        Recorded recording;
        Frame request{slot,std::uint64_t(player->getRuntimeID().rawID),int(player->mTickCount),
                      int(player->getDimensionId()),std::clamp(float(render->mFrameAlpha),0.f,1.f),
                      remote?reinterpret_cast<std::uintptr_t>(player):0,&accepted,&turn,remote && n!=75?&recording:nullptr};
        Pose pose;
        MOVES_STEP(10);
        auto applied=fn(request,pose);
        if (!applied || generation.load()!=epoch || lookup.load()!=fn) return;
        MOVES_STEP(11);
        std::array<rig::Node,75> nodes{};
        for (size_t i=0;i<n;++i) {
            auto& bone=bones[i];
            nodes[i]={bone.mName->getString(),int(bone.mParentBoneIndex),int(bone.mParentSkeletalHierarchyIndex),
                      get(*bone.mDefaultTransform),get(*bone.mTransform)};
            if (nodes[i].rest[6]==rig::legMask && GetModuleHandleW(L"fABsPhysicsPro.dll"))
                rig::normalizeLegRest(nodes[i]);
        }
        unsigned mask=0;
        if (n!=75 && (rig::has(pose,rig::RightItem) || rig::has(pose,rig::LeftItem) ||
                      recording.has(rig::RightItem) || recording.has(rig::LeftItem)))
            mask=socketMask(static_cast<WorldPlayer&>(*player));
        auto result=recording.mask ? rig::solveRecorded({nodes.data(),n},int(key),recording,mask)
                                   : rig::solveHands({nodes.data(),n},int(key),pose,mask);
        MOVES_STEP(12);
        if (result.layout.kind==rig::Kind::None) { ++rejected;return; }
        bool delegated=parkour(request,{nodes.data(),n},result);
        if (!delegated) climb::apply(result,{nodes.data(),n},turn);
        bool hideRoot=!remote && result.layout.index[rig::Root]>=0 && camera::hideAvatar(slot,request.actor,request.tick);
        if (hideRoot) {
            auto& transform=result.target[rig::Root];
            if (!result.write[rig::Root]) transform=nodes[result.layout.index[rig::Root]].live;
            transform[6]=transform[7]=transform[8]=0.f;
            result.write.set(rig::Root);
        }
        if (!result.write.any()) return;
        MOVES_STEP(13);
        // Allocate and validate everything before editing the first bone.
        std::shared_ptr<RemoteRig::ReplayDraw const> savedReplay;
        if (recording.mask && accepted) {
            RemoteRig::Draw serial{frame,int(key),std::uint32_t(n)};
            savedReplay=std::make_shared<RemoteRig::ReplayDraw>(RemoteRig::ReplayDraw{serial,recording});
        }
        edits.push_back({player->mAnimationComponent,key,frame,n,result,{}});
        if (!ctx) directContext=render;
        auto& edit=edits.back();
        edit.delegated=delegated; edit.hideRoot=hideRoot;
        edit.pinCape(bones);
        for (size_t i=0;i<rig::Count;++i) if (result.write[i]) {
            auto index=size_t(result.layout.index[i]);
            edit.saved[i]=nodes[index].live;
            edit.inheritHead(i,bones[index]);
            put(*bones[index].mTransform,result.target[i]);
        }
        if (savedReplay) accepted->lastReplay.store(std::move(savedReplay));
        if (remote && accepted) accepted->record({frame,int(key),std::uint32_t(n)});
        // The delegated draw has no Moves sockets or prior touchdown pose.
        applied->store(delegated ? -1.f : request.alpha);
        if (result.layout.kind==rig::Kind::Stock) ++stock; else ++epic;
        for (auto p:{rig::LeftItem,rig::RightItem})
            if (result.write[p]) ++socketWrites;
            else if ((mask & (p==rig::RightItem?1u:2u)) && rig::has(pose,p)) ++socketPasses;
    }
};

// Scope starts outside the normal-priority cloth frame. The geometry
// callback applies the pose after origin and before the cloth mask returns.
LL_TYPE_INSTANCE_HOOK(BodyFrame,ll::memory::HookPriority::High,DataDrivenRendererV2,
    &DataDrivenRendererV2::generateFrame,uint,GameplayRelatedRenderData const& data) {
    Guard guard;
    if (!lookup.load() || !data.mContext) return origin(data);
    Scope scope(data.mContext,nullptr);
    auto result=origin(data);
    scope.submitFace();
    return result;
}
LL_TYPE_INSTANCE_HOOK(BodyModel,ll::memory::HookPriority::High,DataDrivenModel,&DataDrivenModel::render,
    void,std::shared_ptr<::DataDrivenRenderer> renderer,ActorRenderData& data,Vec3 const& pos,Vec3 const& camera) {
    Guard guard;
    if (!lookup.load() || Scope::top || data.mIsInUI || !data.mActor || !data.mActor->isPlayer())
        return origin(std::move(renderer),data,pos,camera);
    Scope scope(nullptr,data.mActor);
    origin(std::move(renderer),data,pos,camera);
    scope.submitFace();
}
using Map=std::unordered_map<::SkeletalHierarchyIndex,Bones>;
// Controllers compose their own channels after retrieving the geometry.
// Reapply the final body pose only at the outermost controller boundary.
LL_TYPE_INSTANCE_HOOK(BodyController,ll::memory::HookPriority::Normal,ActorAnimationControllerPlayer,
    &ActorAnimationControllerPlayer::$applyToPose,void,::ApplyAnimationContext const& context,
    ::RenderParams& params,Map& dest,float weight) {
    Guard guard;
    struct Depth { Depth(){++controllers;} ~Depth(){--controllers;} } depth;
    origin(context,params,dest,weight);
    auto* player=params.mActor;
    if (controllers!=1 || !lookup.load() || !player || !player->isPlayer() ||
        !player->mAnimationComponent || weight<=0.f) return;
    auto* component=player->mAnimationComponent->tryGetClient();
    if (!component || &*component->mBoneOrientations!=&dest) return;
#ifdef PUNCHY_MOVES_TRACE
    static thread_local unsigned calls{};
    if (++calls<=12 || calls%500==0)
        trace::write("Controller",mFriendlyName->getString(),Scope::top!=nullptr,
                     int(player->mTickCount),int64_t(component->mLastUpdateFrame));
#endif
    if (!Scope::top) return;
    try { for (auto& [key,bones]:dest) Scope::top->apply(*component,bones); }
    catch (...) { ++rejected; }
}
LL_TYPE_INSTANCE_HOOK(BodyGeometry,ll::memory::HookPriority::Low,ClientAnimationComponent,
    &ClientAnimationComponent::getBoneOrientationsFromGeometry,Bones&,DataDrivenGeometry const& geometry) {
    Guard guard;
    auto& bones=origin(geometry);
    MOVES_STEP(0);
    if (Scope::top && !controllers && lookup.load()) {
        MOVES_STEP(1);
        try { Scope::top->apply(*this,bones); }
        catch (...) { ++rejected; }
    }
    return bones;
}
bool removeHooks() {
    if (controllerHook) { if (!BodyController::unhook(true)) return false; controllerHook=false; }
    if (geometryHook) { if (!BodyGeometry::unhook()) return false; geometryHook=false; }
    if (directHook) { if (!BodyModel::unhook()) return false; directHook=false; }
    if (v2Hook) { if (!BodyFrame::unhook()) return false; v2Hook=false; }
    return true;
}
} // namespace

void reset() noexcept { ++generation; }
bool install(Lookup fn) {
    if (!fn) return false;
    std::lock_guard lock(lifecycle);
    if (lookup.load()) return lookup.load()==fn;
    if (!v2Hook) v2Hook=BodyFrame::hook()>=0;
    if (v2Hook && !directHook) directHook=BodyModel::hook()>=0;
    if (directHook && !geometryHook) geometryHook=BodyGeometry::hook()>=0;
    if (geometryHook && !controllerHook) controllerHook=BodyController::hook(true)>=0;
    if (!v2Hook || !directHook || !geometryHook || !controllerHook) { removeHooks();return false; }
    reset();
    lookup.store(fn);
    return true;
}
bool uninstall() {
    std::lock_guard lock(lifecycle);
    lookup.store(nullptr);
    reset();
    if (active.load()) return false;
    return removeHooks() && !active.load();
}
Stats stats() noexcept {
    return {stock.load(),epic.load(),rejected.load(),foreign.load(),socketWrites.load(),socketPasses.load()};
}
} // namespace punchy_moves::body
