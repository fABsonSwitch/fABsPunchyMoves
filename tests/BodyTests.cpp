#include "MovesCamera.h"
#include "MovesClimb.h"
#include "MovesTurn.h"
#include "MovesController.h"
#include "MovesDiagnostics.h"
#include "RigFixtures.h"
#include <cassert>
#include <iostream>
#include <mutex>
#include <unordered_map>

// Stand-ins for the engine's render data. The scope, channel edits and
// ownership receipts are compiled directly from the current client sources.
namespace punchy_moves {
namespace host {
#include "poses.inl"
ModeSignal signal=ModeSignal::Build;
std::uint64_t gestureActor{};
ModeSignal epicState(std::uint64_t actor,bool* gesture) {
    *gesture=gestureActor && (!actor || actor==gestureActor);
    return signal;
}
#include "lookup.inl"
#include "view.inl"
}
namespace camera {
bool enabled{},hidden{};
bool applied(unsigned slot,std::uint64_t actor,int tick) {
    return enabled && slot==1 && actor==42 && tick==8;
}
bool hideAvatar(unsigned,std::uint64_t,int) { return hidden; }
}
namespace body {
// No external animation provider is loaded in the standalone body fixture.
bool parkour(Frame const&, std::span<rig::Node const>, rig::Result&) noexcept { return false; }
using Raw=rig::Raw;
using SkeletalHierarchyIndex=int;
struct Name {
    std::string_view text;
    auto getString() const { return text; }
};
enum class BoneAnimationRelativeMode { Parent, Entity };
struct BoneView {
    Name* mName;
    int mParentBoneIndex,mParentSkeletalHierarchyIndex;
    Raw *mDefaultTransform,*mTransform;
    struct Matrix { int const* _m; };
    Matrix* mMatrix{};
    BoneAnimationRelativeMode mRotationRelativeMode{};
};
using Bones=std::vector<BoneView>;
struct BoneMap : std::unordered_map<int,Bones> {
    // The game's map can be iterated even if std::hash in this client
    // build would look in a different bucket.
    bool otherBuckets{};
    iterator find(int key) {
        return otherBuckets?end():std::unordered_map<int,Bones>::find(key);
    }
};
struct Actor;
struct BaseActorRenderContext {
    struct Screen {
        bool isDrawingFirstPersonObjects{},isCapturingPanorama{},isDrawingUI{},isDrawingPersistentUIElement{},
             isDrawingEditorSelectionHighlight{};
        int subClientId{1};
    } mScreenContext;
    bool mIsRenderingOnMap{};
    float mFrameAlpha{1.f};
    struct Client {
        Actor* active{};
        Actor* getLocalPlayer() const { return active; }
        int view{1};
        Client const& getOptions() const { return *this; }
        int getPlayerViewPerspective() const { return view; }
    } mClientInstance;
};
struct RenderParams {
    Actor* mActor;
    BaseActorRenderContext* mBaseActorRenderContext;
};
struct AnimationComponent {
    BoneMap* mBoneOrientations{};
    RenderParams* mRenderParams{};
    int mLastUpdateFrame{1};
};
using ClientAnimationComponent=AnimationComponent;
enum class ActorFlags { IsInUi };
struct Actor {
    struct Identity { std::uint64_t rawID{42}; } id;
    std::shared_ptr<AnimationComponent> mAnimationComponent;
    int mTickCount{8},dimension{3};
    bool mRemoved{},mLevel{true},inUi{},spectator{},invisible{},local{true},sleeping{},alive{true};
    bool isPlayer() const { return true; }
    bool isLocalPlayer() const { return local; }
    bool hasRuntimeID() const { return id.rawID!=0; }
    bool isAlive() const { return alive; }
    bool isSleeping() const { return sleeping; }
    bool isSpectator() const { return spectator; }
    bool isInvisible() const { return invisible; }
    auto getRuntimeID() const { return id; }
    int getDimensionId() const { return dimension; }
    bool getStatusFlag(ActorFlags) const { return inUi; }
};
using WorldPlayer=Actor;
bool combat{};
unsigned protectedHands{},socketQueries{};
unsigned socketMask(Actor&) { ++socketQueries;return protectedHands; }
bool foreignMode(std::uint64_t actor) { return combat || actor==host::gestureActor; }
bool physics{};
bool GetModuleHandleW(wchar_t const* name) { return physics && std::wstring_view(name)==L"fABsPhysicsPro.dll"; }
std::atomic<Lookup> lookup{host::lookup};
std::atomic_uint64_t generation{},stock{},epic{},rejected{},foreign{},socketWrites{},socketPasses{};
Raw get(Raw const& v) { return v; }
void put(Raw& v,Raw const& data) { v=data; }
namespace face {
unsigned submissions{};
void draw(BaseActorRenderContext& ctx,Actor& player,std::int64_t serial,int const& matrix) {
    assert(ctx.mClientInstance.active==&player && serial==player.mAnimationComponent->mLastUpdateFrame);
    assert(matrix==37);
    ++submissions;
}
}
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
// The host's "bones" parameter shadows the sampler's bone count constant.
#pragma warning(disable:4459)
#endif
#include "scope.inl"
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif

void exercise(fixtures::Input nodes) {
    Actor player;
    BaseActorRenderContext render;
    render.mClientInstance.active=&player;
    RenderParams params{&player,&render};
    BoneMap map;
    auto component=std::make_shared<AnimationComponent>();
    component->mBoneOrientations=&map;
    component->mRenderParams=&params;
    player.mAnimationComponent=component;
    auto& joints=map[fixtures::hierarchy];
    std::vector<Name> names(nodes.size());
    for (size_t i=0;i<nodes.size();++i) {
        auto& n=nodes[i];
        names[i]={n.name};
        joints.push_back({&names[i],n.parent,n.hierarchy,&n.rest,&n.live});
    }
    auto layout=rig::identify(nodes,fixtures::hierarchy);
    int value=37;
    BoneView::Matrix head{&value};
    joints[layout.index[rig::Head]].mMatrix=&head;
    face::submissions=0;
    auto raw=[&](rig::Part part)->Raw& { return nodes[layout.index[part]].live; };
    auto unchanged=[&] {
        for (auto const& n:nodes) assert(n.live==n.rest);
    };
    auto publish=[] {
        auto poses=std::make_shared<host::Poses>();
        poses->actor=42;poses->dimension=3;poses->tick=8;
        poses->current.set(slot(Bone::LeftArm,Component::Rotation),{45.,0.,0.});
        poses->current.set(slot(Bone::LeftItem,Component::Position),{2.,0.,0.});
        poses->previous=poses->current;
        host::frames[1].store(poses);
        host::views.publish(1,{42,8,ModeSignal::Build,true,true,true,false});
        return poses;
    };
    host::running=true;
    auto receipt=publish();
    {
        Sample sample;
        sample.actor=42;sample.dimension=3;sample.tick=9;
        assert(receipt->previousDraw(sample)<0.f);
        receipt->drawn.store(0.f);
        assert(receipt->previousDraw(sample)==0.f);
        receipt->drawn.store(.27f);
        assert(receipt->previousDraw(sample)==.27f);
        sample.actor=41;assert(receipt->previousDraw(sample)<0.f);
        sample.actor=42;sample.dimension=1;assert(receipt->previousDraw(sample)<0.f);
        sample.dimension=3;sample.tick=10;assert(receipt->previousDraw(sample)<0.f);
        sample.tick=8;assert(receipt->previousDraw(sample)<0.f);
        receipt=publish();
    }
    auto flags=[] { return host::PunchyMoves_ViewV1(1,42,8); };
    assert(flags()==0);
    {
        auto p=publish();
        p->main=81;p->off=82;
        p->current.set(slot(Bone::RightItem,Component::Position),{1.,2.,3.});
        p->current.set(slot(Bone::RightItem,Component::Rotation),{0.,0.,20.});
        p->current.set(slot(Bone::RightItem,Component::Scale),{2.,3.,4.});
        std::array<float,16> out{};
        auto ask=[&](int hand,float alpha) {
            return host::heldMatrix(1,42,8,3,hand?82:81,unsigned(hand),alpha,out.data());
        };
        assert(!ask(0,1) && !ask(1,1));
        p->drawn.store(1.f);
        assert(ask(0,1) && out[12]==-1.f && out[13]==-3.f && out[14]==2.f && out[15]==1.f);
        assert(std::abs(out[0]-1.8793852f)<1.e-5f && std::abs(out[2]-.6840403f)<1.e-5f);
        assert(out[5]==3.f && std::abs(out[8]+1.3680806f)<1.e-5f);
        assert(ask(0,.5f) && out[12]==-.5f && out[13]==-1.5f && out[14]==1.f);
        assert(ask(1,1.f) && out[12]==-2.f && out[13]==0.f && out[14]==0.f);
        auto saved=out;
        // An earlier draw can already have published both hand channels.
        for (auto mode:{ModeSignal::Combat,ModeSignal::Unknown}) {
            host::signal=mode;
            assert(!flags() && !ask(0,1) && !ask(1,1) && out==saved);
        }
        host::signal=ModeSignal::Absent;
        assert(flags()==1 && ask(0,1));
        host::signal=ModeSignal::Build;
        assert(flags()==1 && ask(1,1) && out==saved);
        host::gestureActor=42;
        assert(!flags() && !ask(0,1) && !ask(1,1) && out==saved);
        camera::enabled=true;
        assert(flags()==2);
        camera::enabled=false;
        host::gestureActor=41;
        assert(flags()==1 && ask(1,1));
        host::gestureActor=0;
        host::Poses::Return handoff;
        Sample stamp;
        stamp.actor=42;stamp.dimension=3;stamp.tick=5;
        handoff.held(stamp);
        stamp.actor=43;assert(handoff.since(stamp)==3);
        stamp.actor=42;stamp.dimension=4;assert(handoff.since(stamp)==3);
        stamp.dimension=3;stamp.tick=4;assert(handoff.since(stamp)==3);
        stamp.tick=6;p->resumeTick=handoff.since(stamp);
        assert(p->weight(0.f)==0. && p->weight(1.f)>0. && p->weight(1.f)<.25);
        stamp.tick=7;p->resumeTick=handoff.since(stamp);
        assert(p->weight(.5f)==.5);
        assert(ask(1,.5f) && std::abs(out[12]+1.f)<.0001f);
        stamp.tick=8;p->resumeTick=handoff.since(stamp);
        assert(p->weight(1.f)==1.);
        stamp.tick=9;p->resumeTick=handoff.since(stamp);
        assert(p->resumeTick==3 && ask(1,1) && out==saved);

        assert(!ask(2,1.f) && !ask(1,-1) && !ask(1,1.1f));
        for (int i=0;i<7;++i)
            assert(!host::heldMatrix(i==0?0:1,i==1?43:42,i==2?9:8,i==3?4:3,i==4?82:81,
                                     i==5?1:0,1.f,i==6?nullptr:out.data()));
        p->current.set(slot(Bone::RightItem,Component::Scale),{19.,1.,1.});
        assert(!ask(0,1) && out==saved);
        host::views.reset();assert(!ask(1,1));
        receipt=publish();
    }
    auto& screen=render.mScreenContext;
    // A remote body belongs to its own actor even in first-person view.
    {
        Actor observer;
        observer.id.rawID=99;
        render.mClientInstance.active=&observer;
        player.local=false;
        combat=true;
        auto remote=std::make_shared<host::Poses>();
        remote->actor=42;remote->tick=8;remote->dimension=3;
        remote->current.set(slot(Bone::LeftArm,Component::Rotation),{-29.,0.,0.});
        remote->off=19;
        remote->current.set(slot(Bone::LeftItem,Component::Position),{2.,0.,0.});
        remote->previous=remote->current;
        auto list=std::make_shared<host::SeenPlayers::List>();
        (*list)[42]={reinterpret_cast<std::uintptr_t>(&player),remote};
        host::peers[1].visible.store(list);
        // Sprint touchdown reads the last successful draw. Replay and the
        // local renderer can be at different fractions of the same tick.
        Sample landing;
        landing.actor=42;landing.tick=9;landing.dimension=3;
        (*list)[42].nativeTick=8;
        render.mFrameAlpha=.875f;
        remote->previous.set(slot(Bone::LeftArm,Component::Rotation),{-5.,0.,0.});
        for (float alpha:{0.f,.375f,-1.f}) {
            (*list)[42].timeline={8,7,alpha,true};
            Scope draw(&render,nullptr);
            draw.apply(*component,joints);
            assert(!draw.edits.empty());
            auto expected=alpha<0.f?1.f:alpha;
            assert(std::abs(raw(rig::LeftArm)[3]-(-5.f-24.f*expected))<.0001f);
            assert(remote->previousDraw(landing)==expected);
        }
        unchanged();
        (*list)[42].timeline={};
        remote->previous=remote->current;
        render.mFrameAlpha=1.f;
        for (int view:{0,1,2}) for (bool direct:{false,true}) {
            render.mClientInstance.view=view;
            unchanged();
            Scope draw(direct?nullptr:&render,direct?&player:nullptr);
            draw.apply(*component,joints);
            assert(!draw.edits.empty());
            std::array<float,16> output{};
            int hierarchy=-1;
            auto grip=[&](int item,int serial,std::uintptr_t identity=0) {
                return host::remoteMatrix(1,42,identity?identity:reinterpret_cast<std::uintptr_t>(&player),
                    8,3,serial,item,1,render.mFrameAlpha,&hierarchy,output.data());
            };
            assert(grip(19,1)==(nodes.size()|256u));
            assert(hierarchy==fixtures::hierarchy && output[12]==-2.f && output[15]==1.f);
            assert(grip(19,2)==0 && grip(20,1)==0 && grip(19,1,654)==0);
            // Both models may advance in one pass. An inactive local-only
            // hierarchy must not redirect a remote weapon onto the torso.
            auto first=remote->rig.drawn.load();
            for (auto stockCount:{17u,22u,26u}) {
                remote->rig.record({2,85,75});
                assert(grip(19,2)==(75u|256u) && hierarchy==85);
                remote->rig.record({2,52,stockCount});
                assert(grip(19,2)==(stockCount|256u) && hierarchy==52);
                remote->rig.record({2,85,75});
                assert(grip(19,2)==(stockCount|256u) && hierarchy==52);
                remote->rig.record({3,52,stockCount});
                remote->rig.record({3,85,75});
                assert(grip(19,2)==0 && grip(19,3)==(stockCount|256u) && hierarchy==52);
                remote->rig.record({4,85,75});
                assert(grip(19,3)==0 && grip(19,4)==(75u|256u) && hierarchy==85);
            }
            remote->rig.drawn.store(first);

            assert(std::abs(raw(rig::LeftArm)[3]+29.f)<1.e-4f);
            draw.submitFace();assert(!face::submissions);
        }
        unchanged();
        if (layout.kind==rig::Kind::Stock) {
            remote->recording=53;
            remote->replayItem="minecraft:iron_sword";
            remote->bodySample=[](std::uint64_t who,std::uint64_t seq,std::int64_t at,
                                    char const* item,float* out,std::uint32_t count) noexcept {
                assert(who==42 && seq==53 && at==8 && std::string_view(item)=="minecraft:iron_sword");
                assert(count==90);
                for(int i=0;i<10;++i) out[9*i+6]=out[9*i+7]=out[9*i+8]=1.f;
                out[9*rig::Waist+4]=38.f;
                out[9*rig::Body+4]=16.f;
                out[9*rig::LeftArm+3]=-58.f;
                out[9*rig::LeftItem]=3.f;
                out[9*rig::LeftItem+1]=5.f;
                out[9*rig::LeftItem+2]=-1.f;
                out[9*rig::LeftItem+3]=90.f;
                return 1023u;
            };
            for (unsigned mask:{0u,2u}) {
                protectedHands=mask;
                component->mLastUpdateFrame=72+mask;
                {
                    Scope draw(&render,nullptr);
                    draw.apply(*component,joints);
                    assert(!draw.edits.empty());
                    assert(raw(rig::Waist)[4]==38.f && raw(rig::Body)[4]==16.f);
                    assert(raw(rig::LeftArm)[3]==-58.f);
                    auto wrist=nodes[layout.index[rig::LeftItem]].rest;
                    assert(raw(rig::LeftItem)[3]==wrist[3]+(mask?0.f:90.f));
                    std::array<float,16> delta{};
                    int hierarchy=-1;
                    auto count=host::remoteMatrix(1,42,reinterpret_cast<std::uintptr_t>(&player),
                        8,3,component->mLastUpdateFrame,19,1,.5f,&hierarchy,delta.data());
                    assert(count==(nodes.size()|256u) && hierarchy==fixtures::hierarchy);
                    assert(delta[12]==-3.f && delta[13]==1.f && delta[14]==5.f && delta[15]==1.f);
                    assert(std::abs(delta[6]+1.f)<1.e-5f && std::abs(delta[9]-1.f)<1.e-5f);
                }
                unchanged();
            }
            protectedHands=0;
            component->mLastUpdateFrame=1;
            remote->bodySample=nullptr;
            Recorded invalid;
            invalid.mask=1;
            assert(!invalid.valid());
            invalid.data[6]=invalid.data[7]=invalid.data[8]=1.f;
            assert(invalid.valid());
            invalid.data[0]=std::numeric_limits<float>::infinity();
            assert(!invalid.valid());
            invalid.mask=1u<<10;
            assert(!invalid.valid());
        }

        for (int tick:{7,9,10}) {
            player.mTickCount=tick;
            Scope draw(&render,nullptr);
            draw.apply(*component,joints);
            assert(draw.edits.empty()==(tick!=9));
        }
        player.mTickCount=8;
        for (int i=0;i<4;++i) {
            screen.isDrawingFirstPersonObjects=i==0;
            screen.isDrawingUI=i==1;
            player.dimension=i==2?2:3;
            if (i==3) host::peers[1].reset();
            Scope draw(&render,nullptr);
            draw.apply(*component,joints);
            assert(draw.edits.empty());
        }
        player.local=true;
        combat=false;
        render.mClientInstance.active=&player;
        unchanged();
    }

    for (int view:{0,3,-1}) for (bool nested:{true,false}) {
        render.mClientInstance.view=view;
        Scope draw(nested?nullptr:&render,&player);
        draw.apply(*component,joints);
        draw.submitFace();
        unchanged();assert(!flags() && !face::submissions);
    }
    render.mClientInstance.view=2;
    for (bool* gate:{&screen.isDrawingFirstPersonObjects,&screen.isCapturingPanorama,&screen.isDrawingUI,
                     &screen.isDrawingPersistentUIElement,&screen.isDrawingEditorSelectionHighlight,
                     &render.mIsRenderingOnMap,&player.mRemoved,&player.inUi,&player.spectator,
                     &player.invisible,&player.sleeping,&combat}) {
        *gate=true;
        Scope draw(&render,&player);
        draw.apply(*component,joints);
        draw.submitFace();
        assert(!face::submissions);
        unchanged();assert(!flags());
        *gate=false;
    }
    for (int* id:{&player.mTickCount,&player.dimension,&screen.subClientId}) {
        ++*id;
        Scope draw(&render,nullptr);
        draw.apply(*component,joints);
        draw.submitFace();
        assert(!face::submissions);
        unchanged();assert(!flags());
        --*id;
    }
    host::gestureActor=42;
    {
        Scope draw(&render,nullptr);
        draw.apply(*component,joints);
        assert(draw.edits.empty());
        unchanged();
    }
    host::gestureActor=0;
    for (bool early:{false,true}) {
        auto& leg=nodes[layout.index[rig::LeftLeg]];
        auto old=leg;
        if (early) {
            for (int i=6;i<9;++i) leg.rest[i]=leg.live[i]=1.f/4096.f;
            Scope rejectedDraw(&render,nullptr);
            rejectedDraw.apply(*component,joints);
            assert(rejectedDraw.edits.empty());
        }
        physics=true;
        receipt=publish();
        receipt->current.set(slot(Bone::LeftLeg,Component::Rotation),{37.,0.,0.});
        receipt->previous=receipt->current;
        {
            Scope draw(&render,nullptr);
            draw.apply(*component,joints);
            assert(draw.edits.size()==1);
            if (!early) {
                for (int i=6;i<9;++i) leg.live[i]=float(i-5)/16384.f;
                draw.apply(*component,joints);
            }
            assert(std::abs(raw(rig::LeftArm)[3]-45.f)<.0001f);
            assert(std::abs(leg.live[3]-37.f)<.0001f);
            for (int i=6;i<9;++i)
                assert(leg.live[i]==(early?1.f/4096.f:float(i-5)/16384.f));
            // Physics Pro ends its inner drawing scope first.
            for (int i=6;i<9;++i) leg.rest[i]=leg.live[i]=1.f;
        }
        assert(leg.live==old.live && leg.rest==old.rest);
        physics=false;
        unchanged();
    }

    for (unsigned mask:{3u,2u,1u,0u}) {
        render.mClientInstance.view=(mask%2)?2:1;
        receipt=publish();
        receipt->current.set(slot(Bone::RightItem,Component::Position),{1.,0.,0.});
        receipt->previous=receipt->current;
        protectedHands=mask;
        auto queries=socketQueries;
        auto oldSocket=raw(rig::LeftItem),oldRight=raw(rig::RightItem);
        auto prior=face::submissions;
        auto& headMode=joints[layout.index[rig::Head]].mRotationRelativeMode;
        auto original=(mask&1u) ? BoneAnimationRelativeMode::Entity : BoneAnimationRelativeMode::Parent;
        headMode=original;
        {
            Scope draw(&render,nullptr);
            draw.apply(*component,joints);
            assert(flags()==1 && receipt->drawn.load()==render.mFrameAlpha);
            assert(headMode==BoneAnimationRelativeMode::Parent);
            assert(std::abs(raw(rig::LeftArm)[3]-45.f)<1.e-4f);
            assert(socketQueries==queries+(nodes.size()!=75?1u:0u));
            assert((raw(rig::LeftItem)==oldSocket)==((mask&2u) && nodes.size()!=75));
            assert((raw(rig::RightItem)==oldRight)==((mask&1u) && nodes.size()!=75));
            // A controller changed a pose channel and a cloth pass hid an arm.
            raw(rig::LeftArm)[3]=7.f;
            // The animation controller may reassert entity mode on a later pass.
            headMode=original;
            raw(rig::LeftArm)[6]=0.f;
            {
                Scope nested(nullptr,&player);
                nested.apply(*component,joints);
                nested.submitFace();
                assert(face::submissions==prior);
                assert(nested.edits.empty() && draw.edits.size()==1);
                assert(headMode==BoneAnimationRelativeMode::Parent);
            }
            combat=true;
            draw.submitFace();
            assert(face::submissions==prior);
            combat=false;
            draw.submitFace();
            assert(face::submissions==prior+1);
            assert(std::abs(raw(rig::LeftArm)[3]-45.f)<1.e-4f && raw(rig::LeftArm)[6]==0.f);
            raw(rig::LeftArm)[4]=12.f;
            camera::enabled=true;
            assert(flags()==3);
            assert(!host::PunchyMoves_ViewV1(1,41,8) && !host::PunchyMoves_ViewV1(0,42,8));
            camera::enabled=false;
        }
        assert(headMode==original);
        headMode=BoneAnimationRelativeMode::Parent;
        assert(raw(rig::LeftArm)[3]==7.f && raw(rig::LeftArm)[4]==12.f && raw(rig::LeftArm)[6]==0.f);
        raw(rig::LeftArm)=nodes[layout.index[rig::LeftArm]].rest;
        unchanged();
    }
    {
        receipt=publish();
        auto step=std::make_shared<host::Poses>();
        step->actor=42;step->dimension=3;step->tick=8;
        step->current=step->previous=receipt->current;
        step->step.ready=true;
        step->step.currentOffset=45.f;
        host::frames[1].store(step);
        Scope draw(nullptr,&player);
        draw.apply(*component,joints);
        assert(std::abs(raw(rig::Root)[4]-45.f)<1.e-4f);
        assert(std::abs(raw(rig::Head)[4]+45.f)<1.e-4f);
    }
    unchanged();
    {
        receipt=publish();
        auto wall=std::make_shared<host::Poses>();
        wall->actor=42;wall->dimension=3;wall->tick=8;
        wall->current=wall->previous=receipt->current;
        wall->wall.advance(5,0.f,0.f,0.f,-90.f);
        host::frames[1].store(wall);
        Scope draw(nullptr,&player);
        draw.apply(*component,joints);
        assert(std::abs(raw(rig::Root)[4]+90.f)<1.e-4f);
        assert(std::abs(raw(rig::Head)[4]-90.f)<1.e-4f);
    }
    unchanged();
    receipt=publish();
    camera::hidden=true;
    {
        Scope draw(nullptr,&player);
        draw.apply(*component,joints);
        for (size_t i=6;i<9;++i) assert(raw(rig::Root)[i]==0.f);
    }
    camera::hidden=false;
    unchanged();
    {
        Scope draw(nullptr,&player);
        draw.apply(*component,joints);
        auto prior=face::submissions;
        params.mBaseActorRenderContext=nullptr;
        draw.submitFace();
        assert(face::submissions==prior);
        params.mBaseActorRenderContext=&render;
        draw.submitFace();
        assert(face::submissions==prior+1);
        ++generation;
        draw.submitFace();
        assert(face::submissions==prior+1);
    }
    unchanged();
    {
        auto prior=face::submissions;
        map.otherBuckets=true;
        assert(map.find(fixtures::hierarchy)==map.end());
        Scope draw(&render,nullptr);
        draw.apply(*component,joints);
        assert(draw.edits.size()==1 && std::abs(raw(rig::LeftArm)[3]-45.f)<1.e-4f);
        BoneMap replacement;
        replacement[fixtures::hierarchy+9]=joints;
        replacement[fixtures::hierarchy].resize(joints.size()-1);
        component->mBoneOrientations=&replacement;
        draw.submitFace();
        assert(face::submissions==prior);
        component->mBoneOrientations=&map;
        auto& headName=names[layout.index[rig::Head]].text;
        auto saved=headName;headName="hat";
        draw.submitFace();
        assert(face::submissions==prior);
        headName=saved;
        draw.submitFace();
        assert(face::submissions==prior+1);
    }
    map.otherBuckets=false;
    unchanged();
    {
        Pose pose;
        Frame request{1,42,8,3,.5f};
        auto stale=host::lookup(request,pose);
        assert(stale);
        receipt=publish();
        stale->store(.5f);
        assert(receipt->drawn.load()<0.f && !flags());
        Scope draw(nullptr,&player);
        ++generation;
        draw.apply(*component,joints);
        unchanged();assert(!flags());
    }
    host::frames[1].store(nullptr);
    host::views.reset();
}

// The log of a real client lists every parent as -2 at the first evaluation.
void cape(fixtures::Input nodes,int relation,bool reduced) {
    Actor player;
    BaseActorRenderContext render;
    render.mClientInstance.active=&player;
    RenderParams params{&player,&render};
    BoneMap map;
    auto component=std::make_shared<AnimationComponent>();
    component->mBoneOrientations=&map;
    component->mRenderParams=&params;
    player.mAnimationComponent=component;
    auto layout=rig::identify(nodes,fixtures::hierarchy);
    size_t at=0;
    while (nodes[at].name!="cosmetic") ++at;
    auto& bone=nodes[at];
    bone.name="cape";
    bone.rest={0.f,-0.f,3.f,0.f,0.f,0.f,1.f,1.f,1.f};
    if (relation==2) bone.rest[2]=5.f; // another bone of the same name
    if (reduced) bone.rest[6]=bone.rest[7]=bone.rest[8]=1.f/4096.f;
    bone.live=bone.rest;
    bone.live[0]=2.f;bone.live[1]=-3.f;bone.live[2]=8.f;bone.live[3]=21.f;
    if (relation>=0) for (auto& n:nodes) { n.parent=-2;n.hierarchy=-1; }
    if (relation==0) bone.parent=layout.index[rig::Body]; // resolved later
    if (relation==3) bone.hierarchy=fixtures::hierarchy+1;
    if (relation==4) bone.parent=layout.index[rig::Head];
    auto const live=bone.live;
    auto& joints=map[fixtures::hierarchy];
    std::vector<Name> names(nodes.size());
    for (size_t i=0;i<nodes.size();++i) {
        auto& n=nodes[i];
        names[i]={n.name};
        joints.push_back({&names[i],n.parent,n.hierarchy,&n.rest,&n.live});
    }
    joints[at].mRotationRelativeMode=BoneAnimationRelativeMode::Entity;
    auto poses=std::make_shared<host::Poses>();
    poses->actor=42;poses->dimension=3;poses->tick=8;
    poses->current.set(slot(Bone::Body,Component::Rotation),{24.,0.,0.}); // a running lean
    poses->previous=poses->current;
    host::running=true;
    host::frames[1].store(poses);
    host::views.publish(1,{42,8,ModeSignal::Build,true,true,true,false});
    {
        Scope draw(&render,nullptr);
        for (int pass=0;pass<3;++pass) { // the later passes refresh one edit
            draw.apply(*component,joints);
            assert(draw.edits.size()==1);
            bool const attached=relation<2;
            assert((draw.edits[0].capeIndex==int(at))==attached);
            assert(bone.live[3]==21.f && bone.live[6]==live[6]);
            for (int i=0;i<3;++i) assert(bone.live[i]==(attached?bone.rest[i]:live[i]));
            assert(joints[at].mRotationRelativeMode==
                   (attached?BoneAnimationRelativeMode::Parent:BoneAnimationRelativeMode::Entity));
        }
    }
    assert(bone.live==live && joints[at].mRotationRelativeMode==BoneAnimationRelativeMode::Entity);
    host::frames[1].store(nullptr);
    host::views.reset();
}
} // namespace body
} // namespace punchy_moves

int main() {
    for (auto input:fixtures::skeletons()) punchy_moves::body::exercise(std::move(input));
    for (auto const& input:fixtures::skeletons())
        for (int relation:{-1,0,1,2,3,4}) for (bool reduced:{false,true}) {
            // The fixture puts unused bones straight on the body (-1).
            punchy_moves::body::cape(input,relation,reduced);
        }
    std::cout<<"PASS cape attachment with resolved and unresolved parents\n";
    std::cout<<"PASS 8 body rigs, render exclusions, ownership, nested refresh, face dispatch and restoration\n";
}
