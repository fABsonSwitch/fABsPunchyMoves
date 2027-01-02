#include "MovesBody.h"
#include "MovesClimb.h"
#include "MovesTurn.h"
#include "MovesCamera.h"
#include "MovesFaceRender.h"
#include "MovesCapture.h"
#include "MovesConfig.h"
#include "MovesController.h"
#include "MovesEditor.h"
#include "MovesDiagnostics.h"
#include "MovesEmotes.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/input/KeyInputEvent.h"
#include "ll/api/service/TargetedBedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/mod/RegisterHelper.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/gui/GuiData.h"
#include "mc/client/options/IOptionRegistry.h"
#include "mc/client/input/KeyboardRemappingLayout.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/input/HIDController.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/world/level/Level.h"
#include <unordered_map>
#include <Windows.h>
#include <atomic>
#include <bit>
#include <fstream>
#include <mutex>

namespace punchy_moves {
namespace {
editor::GuideTimer guide;
struct Poses {
    struct Cue {
        std::uint32_t kind{};
        std::int64_t start{};
        bool valid(int tick) const noexcept {
            return kind>=1 && kind<=3 && start<=tick && start>=std::int64_t(tick)-32768;
        }
        bool operator==(Cue const&) const=default;
    };

    // The replay playhead can stay on one tick while the client and
    // replicated actors keep ticking. Match the body and both sockets.
    struct Timeline {
        int tick{-1};
        std::uint64_t generation{};
        float alpha{-1.f};
        bool paused{},seeking{};
        Timeline (*refresh)() noexcept{};
        Cue (*query)(std::uint64_t,std::uint64_t,int,char const*) noexcept{};
        body::Recorded::Read bodySample{};
        Cue action(std::uint64_t actor,std::string const& main) const noexcept {
            if (!active() || !query || seeking) return {};
            auto event=query(actor,generation,tick,main.c_str());
            return event.valid(tick)?event:Cue{};
        }
        bool active() const noexcept { return tick>=0; }
        bool follows(Timeline const& old) const noexcept {
            if (!active()) return !old.active();
            return old.active() && generation==old.generation && tick>=old.tick &&
                   std::int64_t(tick)-old.tick<=4 && seeking==old.seeking;
        }
        bool sample(float* fraction) const noexcept {
            if (!active()) return true;
            auto now=refresh?refresh():*this;
            if (!now.follows(*this) || now.seeking) return false;
            if (fraction) {
                if (now.tick!=tick) *fraction=1.f;
                else if (now.alpha>=0.f && now.alpha<1.f) *fraction=now.alpha;
                else if (now.paused) *fraction=1.f;
            }
            return true;
        }
    };

    // Epic Fight keeps the body until its own release clip has faded.
    // Resume from neutral over the next three ticks, including item sockets.
    struct Return {
        std::uint64_t actor{};
        int tick{},dimension{};
        void held(Sample const& s) { actor=s.actor;tick=s.tick;dimension=s.dimension; }
        int since(Sample const& s) const {
            auto elapsed=std::int64_t(s.tick)-tick;
            return actor && s.actor==actor && s.dimension==dimension && elapsed>=0 && elapsed<=3 ?
                   std::max(0,int(elapsed)-1) : 3;
        }
    };
    int resumeTick{3};
    double weight(float alpha) const { return smoother((resumeTick+double(alpha))/3.); }
    void resume(Pose& result,float alpha) const {
        if (resumeTick<3) result=mix({},result,weight(alpha));
    }

    std::uint64_t actor{};
    int tick{},dimension{},main{-1},off{-1};
    mutable std::atomic<float> drawn{-1.f};
    mutable body::RemoteRig rig;
    body::Recorded::Read bodySample{};
    std::uint64_t recording{};
    std::string replayItem;
    bool stockPose(body::Recorded& out) const noexcept {
        if (!bodySample) return false;
        out.mask=bodySample(actor,recording,tick,replayItem.c_str(),out.data.data(),std::uint32_t(out.data.size()));
        if (out.valid()) return true;
        out.mask=0;
        return false;
    }
    float previousDraw(Sample const& sample) const {
        if (actor!=sample.actor || dimension!=sample.dimension ||
            std::int64_t(tick)+1!=sample.tick) return -1.f;
        return drawn.load();
    }
    bool allowParkour{};
    Pose previous,current;
    GreetingWindow greeting;
    movement::LeanFrame lean;
    movement::RideFrame ride;
    movement::CartGrip cart;
    movement::SwimHeightFrame swimming;
    climb::State wall;
    turn::Steps step;
};
constexpr unsigned slots=4;
std::array<Controller,slots> controllers;
std::array<Poses::Return,slots> gestureExit;
std::array<std::atomic<std::shared_ptr<Poses const>>,slots> frames;
std::array<std::atomic_bool,256> held{};
std::atomic_bool running{},acceptKeys{},reported{},fullKeyboard{};
std::atomic_uint pending{};
std::shared_ptr<Bundle const> pack;
std::mutex simulation;

// Each viewer has a separate published set. No raw player pointer escapes
// a client tick. A recycled runtime ID cannot inherit another body's pose.
struct SeenPlayers {
    struct Entry {
        std::uintptr_t identity{};
        int dimension{};
        ReplicatedMotion motion;
        Poses::Cue cue,received;
        Controller control;
    };
    struct Published {
        std::uintptr_t identity{};
        std::shared_ptr<Poses const> poses;
        int nativeTick{};
        Poses::Timeline timeline;
    };
    using List=std::unordered_map<std::uint64_t,Published>;
    std::unordered_map<std::uint64_t,Entry> actors;
    std::atomic<std::shared_ptr<List const>> visible;
    Poses::Timeline last;
    void reset() {
        last={};
        visible.store(nullptr);
        actors.clear();
    }
    std::shared_ptr<Poses const> find(body::Frame const& f,float* alpha=nullptr) const noexcept {
        auto list=visible.load();
        if (!list || !f.remote) return {};
        auto p=list->find(f.actor);
        if (p==list->end() || f.remote!=p->second.identity) return {};
        auto pose=p->second.poses;
        // The local tick can precede a remote player's network step.
        auto& time=p->second.timeline;
        auto age=std::int64_t(f.tick)-(time.active()?p->second.nativeTick:pose->tick);
        return age>=0 && age<=1 && time.sample(alpha) ? pose : nullptr;
    }
    template<class Enumerate>
    void advance(std::shared_ptr<Bundle const> const& source,Enumerate enumerate,Poses::Timeline time={}) {
        if (!time.follows(last)) reset();
        if (time.seeking) return;
        last=time;
        auto old=visible.load();
        std::shared_ptr<List> next;
        enumerate([&](std::uint64_t actor,std::uintptr_t identity,int dimension,int tick,auto observe,
                      std::optional<std::array<int,2>> hands={}) {
            if (!actor || !identity || (next && next->contains(actor))) return;
            if (!next) next=std::make_shared<List>();
            auto found=actors.find(actor);
            if (found!=actors.end() && (found->second.identity!=identity || found->second.dimension!=dimension))
                actors.erase(found);
            auto& entry=actors.try_emplace(actor).first->second;
            entry.identity=identity;
            entry.dimension=dimension;
            std::shared_ptr<Poses const> before;
            if (old) {
                auto prev=old->find(actor);
                if (prev!=old->end() && prev->second.identity==identity &&
                    prev->second.poses->dimension==dimension) before=prev->second.poses;
            }
            Sample key;
            auto animationTick=time.active()?time.tick:tick;
            key.actor=actor;key.dimension=dimension;key.tick=animationTick;
            if (before && before->tick==animationTick && !entry.control.advances(*source,key)) {
                // Playback can restore stock equipment after the first pose
                // at a frozen tick. A wrong item invalidates both body and
                // socket receipts, even if no action channel was recorded.
                bool swapped=hands && (before->main!=(*hands)[0] || before->off!=(*hands)[1]);
                auto late=swapped?Poses::Cue{}:time.action(actor,entry.motion.held);
                if (!swapped && (!late.kind || late==entry.received)) {
                    (*next)[actor]={identity,before,tick,time};
                    return;
                }
                entry.control.reset();
                entry.motion={};
                entry.cue=entry.received={};
            }
            auto s=observe(entry.motion);
            if (s.actor!=actor || s.tick!=animationTick || s.dimension!=dimension || s.spectator || s.foreign) return;
            entry.received=time.action(actor,s.item);
            auto event=s.left || s.shield?Poses::Cue{}:entry.received;
            if (event.kind==3 && s.group!="BOW") event={};
            if (event.kind) {
                bool fresh=event!=entry.cue;
                s.attack=fresh && event.kind==1;
                s.mining=event.kind==2;
                s.usingItem=event.kind==3;
                if (fresh) s.replayAge=unsigned(std::int64_t(animationTick)-event.start);
            }
            entry.cue=event;
            auto& c=entry.control;
            if (s.replayAge && !c.state().steps) {
                // A paused seek needs the previous and current key for
                // fractional time. Prime one preceding sample, not the
                // entire skipped stretch of the recording.
                auto prior=s;
                --prior.tick;
                --prior.replayAge;
                c.pose(source,prior,1.f);
                s.replayAge=0;
                s.attack=false;
            }
            auto p=std::make_shared<Poses>();
            p->actor=actor;p->dimension=dimension;p->tick=animationTick;
            p->main=s.equipment.main;p->off=s.equipment.off;
            if (time.active() && time.bodySample && !s.left) {
                p->bodySample=time.bodySample;
                p->recording=time.generation;
                p->replayItem=s.item;
            }
            p->previous=c.pose(source,s,0.f,before?before->previousDraw(s):-1.f);
            p->current=c.pose(source,s,1.f);
            p->greeting=c.greetingWindow();
            p->lean=c.leanFrame();p->ride=c.rideFrame();p->cart=c.cartFrame();
            p->swimming=c.swimFrame();
            (*next)[actor]={identity,std::move(p),tick,time};
        });
        if (!next) {
            if (old || !actors.empty()) reset();
            return;
        }
        std::erase_if(actors,[&](auto const& pair) { return !next->contains(pair.first); });
        visible.store(std::move(next));
    }
};
std::array<SeenPlayers,slots> peers;


ViewTable<slots> views;

ModeSignal epicState(std::uint64_t actor=0,bool* gesture=nullptr) {
    if (gesture) *gesture=false;
    HMODULE mod{};
    if (!GetModuleHandleExW(0,L"fABsEpicFight.dll",&mod)) return ModeSignal::Absent;
    auto query=std::bit_cast<int(*)()>(GetProcAddress(mod,"EpicFight_InCombatV1"));
    auto signal=!query?ModeSignal::Unknown:query()==0?ModeSignal::Build:ModeSignal::Combat;
    if (gesture && signal==ModeSignal::Build) {
        auto emote=std::bit_cast<int(*)(std::uint64_t)>(GetProcAddress(mod,"EpicFight_EmoteV1"));
        *gesture=emote && emote(actor);
    }
    FreeLibrary(mod);
    return signal;
}
// Query bounded recorded actions. Neither client is a required dependency.
// No game input, attack, inventory operation or network event is generated.
Poses::Cue playbackAction(std::uint64_t actor,std::uint64_t generation,int tick,char const* main) noexcept {
    using Query=std::uint32_t(*)(std::uint64_t,std::uint64_t,std::int64_t,char const*,std::int64_t*);
    auto read=[&](wchar_t const* library,char const* symbol)->Poses::Cue {
        HMODULE module{};
        if (!GetModuleHandleExW(0,library,&module)) return {};
        struct Release { HMODULE module; ~Release(){ FreeLibrary(module); } } release{module};
        auto query=std::bit_cast<Query>(GetProcAddress(module,symbol));
        if (!query) return {};
        std::int64_t start{};
        auto kind=query(actor,generation,tick,main,&start);
        return {kind,start};
    };
    auto epic=read(L"fABsEpicFight.dll","EpicFight_ReplayActionV1");
    if (epic.valid(tick)) return epic;
    return read(L"fABsPunchy.dll","Punchy_ReplayActionV1");
}

std::uint32_t playbackBody(std::uint64_t actor,std::uint64_t generation,std::int64_t tick,
                           char const* main,float* out,std::uint32_t count) noexcept {
    HMODULE module{};
    if (!GetModuleHandleExW(0,L"fABsEpicFight.dll",&module)) return 0;
    struct Release { HMODULE module; ~Release(){ FreeLibrary(module); } } release{module};
    auto query=std::bit_cast<body::Recorded::Read>(GetProcAddress(module,"EpicFight_ReplayBodyV1"));
    return query?query(actor,generation,tick,main,out,count):0;
}

// Read only the frozen state prefix of Playback's public v1 API. No
// channel registration, editor changes or persistent module references.
Poses::Timeline playbackTimeline() noexcept {
    struct Snapshot {
        std::uint32_t size{},version{},flags{},camera{};
        std::int32_t playhead{},duration{};
        float speed{},alpha{};
        double seconds{};
        std::int64_t tick{},followed{},recorded{};
        std::uint64_t generation{};
    };
    struct Prefix {
        std::uint32_t size,version;
        bool (*state)(Snapshot*);
    };
    static_assert(sizeof(Snapshot)==72 && offsetof(Snapshot,tick)==40 && sizeof(Prefix)==16);
    HMODULE module{};
    if (!GetModuleHandleExW(0,L"playback.dll",&module)) return {};
    struct Release { HMODULE module; ~Release(){ FreeLibrary(module); } } release{module};
    using Get=Prefix const*(*)(std::uint32_t);
    auto get=std::bit_cast<Get>(GetProcAddress(module,"playback_acquire_api"));
    auto api=get?get(1):nullptr;
    Snapshot s{};
    s.size=sizeof(s);
    if (!api || api->size<sizeof(Prefix) || api->version!=1 || !api->state ||
        !api->state(&s) || s.size<sizeof(s) || s.version!=1 || !(s.flags&(1u<<2)) ||
        s.tick<0 || s.tick>std::numeric_limits<int>::max()) return {};
    return {int(s.tick),s.generation,(s.flags&(1u<<8))?s.alpha:-1.f,
            bool(s.flags&(1u<<3)),bool(s.flags&(1u<<9)),&playbackTimeline,&playbackAction,&playbackBody};
}

body::Receipt lookup(body::Frame& f,Pose& result) noexcept {
    if (f.slot>=slots || !running) return {};
    auto p=f.remote?peers[f.slot].find(f,&f.alpha):frames[f.slot].load();
#ifdef PUNCHY_MOVES_TRACE
    if (p && !f.remote && p->tick!=f.tick && MOVES_STEP(14)<=6)
        trace::write("Tick difference",p->tick,f.tick,p->actor,f.actor);
#endif
    if (!p || p->actor!=f.actor || (!f.remote && p->tick!=f.tick) || p->dimension!=f.dimension) return {};
    if (!std::isfinite(f.alpha)) return {};
    f.allowParkour=!f.remote && p->allowParkour;
    if (f.remote && f.playback && f.accepted && p->stockPose(*f.playback)) {
        *f.accepted=&p->rig;
        return {p,&p->drawn};
    }
    result=p->greeting.at(p->previous,p->current,f.alpha);
    p->lean.apply(result,f.alpha);
    p->ride.apply(result,f.alpha);
    p->cart.apply(result,f.alpha);
    p->swimming.apply(result,f.alpha);
    p->resume(result,f.alpha);
    // An old draw must never claim ownership of a newer actor or tick.
    if (!result.authored.any()) return {};
    if (f.turn) *f.turn=float((p->wall.offset(f.alpha)+p->step.offset(f.alpha))*p->weight(f.alpha));
    if (f.remote && f.accepted) *f.accepted=&p->rig;
    return {p,&p->drawn};
}
// A mode change can arrive after the last body pass in this tick.
bool animationAvailable(std::uint64_t actor=0) {
    bool gesture{};
    auto mode=epicState(actor,&gesture);
    return !gesture && (mode==ModeSignal::Build || mode==ModeSignal::Absent);
}
// Punchy leaves the native item joints intact and applies the imported
// item channels at its Java hand pivot, after the animated arm.
std::uint32_t itemDelta(std::shared_ptr<Poses const> const& p,std::uint32_t hand,float alpha,float* out) noexcept {
    auto bone=hand?Bone::LeftItem:Bone::RightItem;
    auto i=slot(bone,Component::Position);
    auto pose=p->greeting.at(p->previous,p->current,alpha);
    p->resume(pose,alpha);
    if (!pose.authored[i] && !pose.authored[i+1] && !pose.authored[i+2]) return 0;
    auto const& pos=pose.value[i];
    auto const& rot=pose.value[i+1];
    auto const& scale=pose.value[i+2];
    for (unsigned j=0;j<3;++j)
        if (!(std::abs(pos[j])<=128. && std::abs(rot[j])<=36000. && std::abs(scale[j])<=16.)) return 0;
    // HeldItemAnimation.apply in Moves 1.1d. The socket already converts
    // model pixels to blocks. Compose T(-x,-z,y) Rz(-y) Ry(-z) Rx(-x) S.
    auto q=rotation::quat({-rot[0],-rot[2],-rot[1]});
    for (unsigned col=0;col<3;++col) {
        Vector v{};v[col]=std::max(.001,scale[col]);
        auto axis=rotation::transform(q,v);
        for (unsigned row=0;row<3;++row) out[col*4+row]=float(axis[row]);
        out[col*4+3]=0.f;
    }
    out[12]=float(-pos[0]);out[13]=float(-pos[2]);out[14]=float(pos[1]);out[15]=1.f;
    return 1;
}
std::uint32_t heldMatrix(std::uint32_t sub,std::uint64_t actor,int tick,int dimension,
                         int item,std::uint32_t hand,float alpha,float* out) noexcept {
    if (!out || !running || sub>=frames.size() || !actor || item<0 || hand>1 ||
        !(alpha>=0.f && alpha<=1.f)) return 0;
    auto p=frames[sub].load();
    if (!p || p->actor!=actor || p->tick!=tick || p->dimension!=dimension ||
        (hand?p->off:p->main)!=item || p->drawn.load()<0.f || !(views.query(sub,actor,tick)&1u) ||
        !animationAvailable(actor)) return 0;
    return itemDelta(p,hand,alpha,out);
}
std::uint32_t remoteMatrix(std::uint32_t sub,std::uint64_t actor,std::uintptr_t identity,
                           int tick,int dimension,std::int64_t serial,int item,std::uint32_t hand,
                           float alpha,int* hierarchy,float* out) noexcept {
    if (!out || !hierarchy || !running || sub>=peers.size() || !actor || !identity ||
        item<0 || hand>1 || !(alpha>=0.f && alpha<=1.f)) return 0;
    auto p=peers[sub].find({sub,actor,tick,dimension,alpha,identity},&alpha);
    if (!p || p->dimension!=dimension || (hand?p->off:p->main)!=item || p->drawn.load()<0.f) return 0;
    auto rig=p->rig.drawn.load();
    if (!rig.count || rig.serial!=serial || rig.hierarchy<0) return 0;
    *hierarchy=rig.hierarchy;
    if (p->bodySample) if (auto result=p->rig.item(rig,hand,out)) return result;
    return rig.count | (itemDelta(p,hand,alpha,out)?256u:0u);
}

void clear() {
    std::lock_guard guard(simulation);
    acceptKeys=false;
    fullKeyboard=false;
    pending=0;
    for (auto& k:held) k=false;
    for (auto& f:frames) f.store(nullptr);
    for (auto& c:controllers) c.reset();
    for (auto& list:peers) list.reset();
    views.reset();
    gestureExit={};
    body::reset();
    resetCapture();
    camera::reset();
    face::reset();
    emotes::reset();
    editor::reset();
    guide.ready=0;
}
void keyInput(ll::event::KeyInputEvent& e) {
    if (!running) return;
    int code=e.keyCode();
    if (code<=0 || code>=int(held.size())) return;
    bool down=e.isDown(), repeated=settings::updateKey(held,code,down);
    auto cfg=settings::read();
    if (down && (e.isCancelled() || e.controller().mTextboxIsFocused)) return;
    if (editor::key(code,down,cfg->keys[settings::Edit]) ||
        emotes::key(code,down,cfg->keys[settings::Wheel])) {
        // Movement may have started before this modal opened. Keep key
        // releases available to the client so the input can return to idle.
        if (down) e.cancel();
        return;
    }
    if (!down ||
        !acceptKeys || !cfg->enabled || editor::visible() || emotes::visible()) return;
    auto action=cfg->action(code,fullKeyboard.load());
    if (action==settings::Count && code!=VK_F5) return;
    // A paused screen can outlive the last player tick. Leave its keys
    // alone, including F5, before recording a request for the next tick.
    auto client=ll::service::getClientInstance();
    if (!client || !client->getMouseGrabbed() || !client->isInGameInputEnabled()) return;
    // F7 opens Epic Fight's TPS Setup. Its Home shortcut belongs to that
    // modal even when this listener runs before the TPS listener.
    if (camera::foreignEditor()) return;
    if (code==VK_F5) {
        if (settings::manualPerspective(pending,repeated)) camera::vanillaPerspective(0);
        return;
    }
    if (settings::modified(held)) return;
    for (int m:{VK_CONTROL,VK_MENU,VK_SHIFT,VK_LWIN,VK_RWIN})
        if ((GetKeyState(m) | GetAsyncKeyState(m)) & 0x8000) return;
    if ((action==settings::Shoulder || action==settings::Edit || action==settings::Free) &&
        !camera::cameraKeysAvailable()) return;
    // A mode switch can also arrive between input and the player tick.
    if (action>=settings::Wheel && !animationAvailable()) return;
    if (!repeated) pending.fetch_or(1u<<action);
    e.cancel();
}
void cameraNotice(IClientInstance& client,char const* message) {
    if (client.isLeavingGame() || !client.isInGameInputEnabled() ||
        !client.getMouseGrabbed() || client.getOptions().getHideHud()) return;
    auto gui=client.getGuiData();
    if (gui->mScreenSizeDataValid) gui->setActionBarMessage(message,std::nullopt);
}
void handle(unsigned bits,settings::Config const& cfg,IClientInstance& client) {
    if (bits & (1u<<settings::Edit)) { editor::request();return; }
    if (bits & (1u<<settings::Wheel)) { emotes::request();return; }
    if (bits & (1u<<settings::Shoulder)) {
        if (auto on=camera::toggle(0)) {
            auto next=cfg.camera;
            next.enabled=*on;
            settings::update(next);
            cameraNotice(client,*on?"Punchy Camera: enabled":"Punchy Camera: disabled");
        }
    }
    if (bits & (1u<<settings::Free)) {
        bool active{};
        auto message=camera::toggleFreeCamera(0,&active) ?
            (active?"Orbit camera: enabled":"Orbit camera: disabled") : "Enable the custom camera first";
        cameraNotice(client,message);
    }
    for (std::size_t k=settings::Hello;k<settings::Count;++k)
        if (bits & (1u<<k)) emotes::trigger(*pack,k-settings::Hello);
}
bool keyboardLook(::IOptionRegistry const& options) {
    auto layout=options.getCurrentKeyboardRemapping();
    return layout && layout->mKeyboardType==::KeyboardType::FullKeyboard;
}
void advance(LocalPlayer& player) {
    std::unique_lock guard(simulation);
    if (!running || !pack) return;
    editor::ExitAction action;
    auto slot=unsigned(player.getClientSubId());
    if (slot>=slots) return;
    auto cfg=settings::read();
    bool gesture{};
    auto mode=epicState(player.hasRuntimeID()?std::uint64_t(player.getRuntimeID().rawID):0,&gesture);
    IClientInstance& client=player.mClient;
    bool available=cfg->enabled && player.hasRuntimeID() && player.isAlive() && !player.isSpectator()
        && (mode==ModeSignal::Build || mode==ModeSignal::Absent);
    bool usable=available && !gesture;
    bool focus=available && client.getMouseGrabbed() && client.isInGameInputEnabled() &&
               (slot!=0 || !camera::foreignEditor());
    std::optional<camera::Settings> preview;
    if (slot==0) {
        fullKeyboard=focus && cfg->hasLookKey() && keyboardLook(client.getOptions());
        if (acceptKeys.exchange(focus)!=focus) settings::clearModifiers(held);
        auto bits=pending.exchange(0);
        if (bits && focus && !editor::visible() && !emotes::visible()) {
            handle(bits,*cfg,client);
            cfg=settings::read();
        }
        editor::Shortcuts shortcuts;
        bool eligible=!guide.shown && !cfg->tutorialSeenV1 && focus && player.mLevel && !bits &&
            !editor::visible() && !emotes::visible() && camera::cameraKeysAvailable() &&
            !pack->compat.at("emotes").at("entries").empty();
        bool intro=guide.due(eligible,eligible?std::uint64_t(player.getRuntimeID().rawID):0,int(player.mTickCount));
        bool entering=intro || (bits & (1u<<settings::Edit));
        if (entering)
            for (std::size_t i=0;i<settings::Count;++i) shortcuts.push_back({settings::labels[i],cfg->keys[i]});
        editor::tick(player,cfg->camera,available,shortcuts,intro,entering && settings::controlsAvailable());
        if (intro && editor::visible()) guide.shown=true;
        if (auto saved=editor::take(&action)) {
            settings::update(*saved,action.tutorialSeen);
            cfg=settings::read();
        }
        preview=editor::preview();
        emotes::Bindings bindings{};
        std::copy_n(cfg->keys.begin()+settings::Hello,bindings.size(),bindings.begin());
        emotes::tick(player,*pack,usable,bindings);
    }
    // Read replicated actors only on the client simulation thread. Local
    // combat, editor menus and hand inputs belong to the viewer alone.
    if (cfg->enabled && player.mLevel && !client.isLeavingGame() && player.getLevel().isClientSide()) {
        auto& scene=player.getLevel();
        int dimension=int(player.getDimensionId());
        try {
            auto timeline=playbackTimeline();
            bool sameTick=timeline.active() && timeline.tick==peers[slot].last.tick &&
                          timeline.generation==peers[slot].last.generation;
            peers[slot].advance(pack,[&](auto collect) {
                scene.forEachPlayer([&](::Player& actor) {
                    if (&actor!=&player && !actor.isLocalPlayer() && actor.hasRuntimeID() &&
                        !actor.mRemoved && actor.mLevel && &actor.getLevel()==&scene &&
                        int(actor.getDimensionId())==dimension && actor.isAlive() && !actor.isSleeping() &&
                        !actor.isSpectator() && !actor.isInvisible() && actor.mAnimationComponent) {
                        collect(std::uint64_t(actor.getRuntimeID().rawID),
                                reinterpret_cast<std::uintptr_t>(static_cast<::Actor*>(&actor)),
                                dimension,int(actor.mTickCount),
                                [&](ReplicatedMotion& previous) {
                                    return captureReplicated(actor,*pack,previous,timeline.tick,
                                                             mode==ModeSignal::Build || mode==ModeSignal::Combat);
                                },sameTick?std::optional(replicatedHands(actor)):std::nullopt);
                    }
                    return true;
                });
            },timeline);
        } catch (...) { peers[slot].reset(); }
    } else peers[slot].reset();

    auto s=capture(player,*pack,mode==ModeSignal::Build || mode==ModeSignal::Combat);
    // Leave the shoulder camera independent of third-party body ownership.
    usable=usable && !s.foreign;
    auto updateCamera=[&](movement::SwimHeightFrame const& swimming) {
        s.foreign=!available;
        camera::publish(slot,player,s,preview.value_or(cfg->camera),mode,focus || preview.has_value(),swimming);
        s.foreign=!usable;
    };
    s.foreign=!usable;
    if (!available) gestureExit[slot]={};
    else if (gesture) gestureExit[slot].held(s);
    if (slot==0 && usable && controllers[slot].advances(*pack,s)) s.emote=emotes::take();
    auto& c=controllers[slot];
    bool present=false;
    if (usable) {
        auto next=std::make_shared<Poses>();
        next->actor=s.actor; next->tick=s.tick; next->dimension=s.dimension;
        next->main=s.equipment.main;next->off=s.equipment.off;
        next->resumeTick=gestureExit[slot].since(s);
        auto old=frames[slot].load();
        next->previous=c.pose(pack,s,0.f,old?old->previousDraw(s):-1.f);
        next->current=c.pose(pack,s,1.f);
        auto const& state=c.state();
        next->allowParkour=!s.attack && !s.mining && !s.usingItem && !s.shield && !s.hurt &&
            !s.climbing && !s.gliding && !s.flying && s.riding.empty() &&
            state.item.empty() && state.reaction.empty() && state.equipment.empty() &&
            state.emote.empty() && !c.emotePlaying() && next->resumeTick==3;
        next->greeting=c.greetingWindow();
        next->lean=c.leanFrame();
        next->ride=c.rideFrame();
        next->cart=c.cartFrame();
        next->swimming=c.swimFrame();
        updateCamera(next->swimming);
        if (s.riding.empty()) {
            bool resume=old && old->actor==s.actor && old->dimension==s.dimension && old->tick<=s.tick;
            int elapsed=resume?int(std::min<std::int64_t>(5,std::int64_t(s.tick)-old->tick)):1;
            bool lock=preview.value_or(cfg->camera).ladderBodyLock && s.climbing;
            next->wall=climb::sample(player,resume?old->wall:climb::State{},elapsed,lock);
            if (!next->wall.active() && !next->wall.previous) {
                if (resume) next->step=old->step;
                next->step.advance(*pack,s,c.state(),player.getInterpolatedBodyRot(1.f),player.getRotation().y,
                    camera::orbiting(slot,s.actor,s.tick),next->previous,next->current);
            }
        }
        present=next->previous.authored.any() || next->current.authored.any();
        frames[slot].store(std::move(next));
    } else {
        updateCamera({});
        if (frames[slot].exchange(nullptr)) c.reset();
    }
    face::publish(slot,player,s,usable && c.emotePlaying());
    views.publish(slot,{s.actor,s.tick,mode,cfg->enabled,usable,present,false});
#ifdef PUNCHY_MOVES_TRACE
    if (slot==0 && (s.tick%50==0 || !s.emote.empty() || (s.tick%6==0 && !c.state().emote.empty()))) {
        trace::counts();
        trace::write("Update",s.tick,s.actor,s.item,s.group,usable,present,s.grounded,s.flying,s.hurt,s.usingItem,
                     "requested",s.emote,"active",c.state().emote,"base",c.state().locomotion,
                     "transition",c.state().transition,"action",c.state().item);
    }
#endif
    if (slot==0 && (s.tick%200==0 || !s.emote.empty())) {
        auto stat=body::stats();
        ll::mod::NativeMod::current()->getLogger().debug(
            "Body frames stock={} jointed={} unsupported={} foreign={} sockets={} preserved={} emote={}",
            stat.stock,stat.epic,stat.rejected,stat.foreign,stat.socketWrites,stat.socketPasses,s.emote);
    }
    // The dialog has left the stack. Call a foreign UI only after releasing the simulation lock.
    if (action.openControls && usable && !client.isLeavingGame() && !camera::foreignEditor()) {
        guard.unlock();
        if (!settings::openControls()) cameraNotice(client,"Open Punchy Moves in ModMenuBE to change shortcuts.");
    }
}
LL_TYPE_INSTANCE_HOOK(PlayerTick,ll::memory::HookPriority::Normal,LocalPlayer,&LocalPlayer::$normalTick,void) {
    origin();
    if (!running) return;
    try { advance(*this); }
    catch (...) {
        clear();
        if (!reported.exchange(true))
            ll::mod::NativeMod::current()->getLogger().error("Player update failed. Returned control to the native renderer.");
    }
}
} // namespace

extern "C" __declspec(dllexport) std::uint32_t PunchyMoves_RemoteItemV1(
    std::uint32_t slot,std::uint64_t actor,std::uintptr_t identity,int tick,int dimension,
    std::int64_t serial,int item,std::uint32_t hand,float alpha,int* hierarchy,float* out) noexcept {
    return remoteMatrix(slot,actor,identity,tick,dimension,serial,item,hand,alpha,hierarchy,out);
}

extern "C" __declspec(dllexport) std::uint32_t PunchyMoves_ItemV1(
    std::uint32_t sub,std::uint64_t actor,int tick,int dimension,int item,
    std::uint32_t hand,float alpha,float* out) noexcept {
    return heldMatrix(sub,actor,tick,dimension,item,hand,alpha,out);
}
// Optional third-person layers must follow the local body visibility even
// when the native perspective still reports rear view during a transition.
extern "C" __declspec(dllexport) std::uint32_t PunchyMoves_HideAvatarV1(
    std::uint32_t slot,std::uint64_t actor,std::int32_t tick) noexcept {
    bool hide=running && actor && camera::hideAvatar(slot,actor,tick);
    return hide?1u:0u;
}
extern "C" __declspec(dllexport) std::uint32_t PunchyMoves_ReleaseBodyV1(
    std::uint32_t slot, std::uint64_t actor, std::int32_t tick) noexcept {
    if (slot>=frames.size() || !actor) return 0;
    if (!running) return 1;
    return views.releasesBody(slot,actor,tick) && !frames[slot].load() ? 1u : 0u;
}
extern "C" __declspec(dllexport) std::uint32_t PunchyMoves_ViewV1(std::uint32_t slot,std::uint64_t actor,int tick) noexcept {
    if (!running || slot>=frames.size()) return 0;
    auto result=views.query(slot,actor,tick);
    if (result) {
        bool gesture{};
        auto mode=epicState(actor,&gesture);
        if (mode==ModeSignal::Unknown || mode==ModeSignal::Combat) return 0;
        if (gesture) result&=~1u;
    }
    auto poses=frames[slot].load();
    if (!poses || poses->actor!=actor || poses->tick!=tick || poses->drawn.load()<0.f) result&=~1u;
    return camera::applied(slot,actor,tick) ? result|2u : result;
}

class Mod {
    bool tick{},configured{},capturing{},cameraOn{},wheel{},editing{},render{};
    ll::event::ListenerPtr keys,exitLevel;
public:
    static Mod& instance() { static Mod mod;return mod; }
    bool load() { return true; }
    bool enable() {
        auto& mod=*ll::mod::NativeMod::current();
        try {
            auto dir=mod.getConfigDir();
            auto file=dir/"animations.bundle";
            auto size=std::filesystem::file_size(file);
            if (size==0 || size>64*1024*1024) throw std::runtime_error("Invalid animation bundle length");
            std::ifstream in(file,std::ios::binary);
            std::string bytes(std::size_t(size),'\0');
            if (!in.read(bytes.data(),std::streamsize(size))) throw std::runtime_error("Incomplete animation bundle");
            pack=std::make_shared<Bundle const>(parse(bytes));
            camera::profiles(*pack);
            configured=true;
            if (!settings::start(dir)) throw std::runtime_error("Invalid Moves configuration");
            if (!(capturing=hookCapture()) || !(cameraOn=camera::install()) ||
                !(editing=editor::install()) || !(wheel=emotes::install()) ||
                !(render=body::install(lookup)) || !(tick=PlayerTick::hook()>=0))
                throw std::runtime_error("Unable to attach client hooks");
            auto& bus=ll::event::EventBus::getInstance();
            keys=bus.emplaceListener<ll::event::KeyInputEvent>(keyInput,ll::event::EventPriority::Low);
            exitLevel=bus.emplaceListener<ll::event::ClientExitLevelEvent>([](auto&){clear();});
            reported=false;
            running=true;
            mod.getLogger().info("Punchy! Moves " PUNCHY_MOVES_BUILD " loaded {} animations",pack->clips.size());
            return true;
        } catch (std::exception const& e) {
            mod.getLogger().error("Cannot start Punchy! Moves. {}",e.what());
        } catch (...) { mod.getLogger().error("Cannot start Punchy! Moves"); }
        disable();
        return false;
    }
    bool disable() {
        running=false;
        auto& bus=ll::event::EventBus::getInstance();
        if (keys && bus.removeListener(keys)) keys.reset();
        if (exitLevel && bus.removeListener(exitLevel)) exitLevel.reset();
        if (tick && PlayerTick::unhook()) tick=false;
        clear();
        if (render && body::uninstall()) render=false;
        if (wheel && emotes::uninstall()) wheel=false;
        if (editing && editor::uninstall()) editing=false;
        if (cameraOn && camera::uninstall()) cameraOn=false;
        if (capturing && unhookCapture()) capturing=false;
        if (configured && settings::stop()) configured=false;
        pack.reset();
        return !keys && !exitLevel && !tick && !render && !wheel && !editing && !cameraOn && !capturing && !configured;
    }
};
} // namespace punchy_moves
LL_REGISTER_MOD(punchy_moves::Mod,punchy_moves::Mod::instance());
