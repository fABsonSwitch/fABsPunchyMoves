#pragma once
#include "MovesMotion.h"
#include "MovesEquipment.h"
#include "MovesSurface.h"
#include "MovesAmbient.h"

namespace punchy_moves {
namespace movement {

struct ItemDriver {
    Player held, actions, reactions, greetings;
    EquipmentDriver equipment;
    SurfaceDriver surface;
    AmbientDriver ambient;
    std::string sustained;
    struct Combo {
        size_t next{};
        int previous{};
        std::string item;
    } normal,sequence;
    unsigned useTicks{};
    bool mapView{}, fishing{}, consuming{}, scope{}, swing{};
    double heldWeight{1.};
    double charge{20.},minimum{3.},maceHeight{3.},maceSmash{1.5};

    static Document const* group(Bundle const& b,Sample const& s) {
        return detail::find(b.compat.at("item_groups"),s.group);
    }
    static bool defines(Bundle const& b,Sample const& s,char const* id) {
        return detail::animation(detail::specific(b.compat,s.item),id) || detail::animation(group(b,s),id);
    }
    static Request request(Sample const& s,std::string verb,std::string phase={}) {
        return {s.group.empty() && !s.item.empty() && s.item!="minecraft:air" ? "DEFAULT" : s.group,
                std::move(verb),s.left?Hand::Left:Hand::Right,s.occupied,0,std::move(phase),s.item};
    }
    static bool drink(std::string const& id) {
        return id.ends_with("potion") || id.ends_with("milk_bucket") || id.ends_with("honey_bottle");
    }
    static std::optional<Action> greeting(Bundle const& b,std::string const& id) {
        if (auto a=emote(b,id)) return a;
        // Accept exact animation names only when listed by the wheel.
        for (auto const& e:b.compat.at("emotes").at("entries"))
            if (e.at("animation")==id) return emote(b,e.at("id").get_ref<std::string const&>());
        return {};
    }
    void setHeld(Bundle const& b,Sample const& s,bool first,bool change) {
        auto g=group(b,s);
        if (change || first) {
            auto seq=g?detail::find(*g,"sequence"):nullptr;
            charge=seq?detail::setting(*seq,"charge_ticks",20.):20.;
            minimum=seq?detail::setting(*seq,"minimum_charge_ticks",3.):3.;
            maceHeight=seq?detail::setting(*seq,"charge_height",3.):3.;
            maceSmash=seq?detail::setting(*seq,"smash_distance",1.5):1.5;
            actions.reset(); sustained.clear();
            sequence={}; useTicks=0;
            mapView=swing=false;
            fishing=s.fishing;
        }
        held.stop(Priority::Idle,.12);
        auto playHeld=[&](Request const& req) {
            auto a=action(b,req);
            if (!a) return;
            if (!first && !a->fade) a->fade=.12;
            if (a->clip->loop==Loop::Once) a->holdLast=true;
            held.play(*a,Priority::Idle);
        };
        if (s.group=="CROSSBOW") playHeld(request(s,"crossbow",s.charged?"charged":"idle"));
        else if (defines(b,s,"pose")) playHeld(request(s,"pose"));
        else if (defines(b,s,"idle")) playHeld(request(s,"idle"));
        if (change && !equipment.swap && (!s.item.empty() || g) && s.item!="minecraft:air") {
            auto verb=defines(b,s,"equip")?"equip":defines(b,s,"item_change")?"item_change":"hand_in";
            if (auto intro=action(b,request(s,verb))) {
                if (intro->fade<=0.) intro->fade=.12;
                actions.play(*intro,Priority::Item);
            }
        }
    }
    bool begin(Bundle const& b,Request const& req,bool sustain=false,bool force=false) {
        std::string family=req.group+"/"+req.action+"/"+req.phase;
        if (sustain && family==sustained && actions.current()) return true;
        auto a=action(b,req);
        if (!a) return false;
        if (a->fade<=0.) a->fade=.1;
        if (!actions.play(*a,Priority::Item,force)) return false;
        // Only the punch, sword and tool layers use the flight hand mask.
        // Item sequences such as the mace retain their own bone weights.
        auto g=detail::find(b.compat.at("item_groups"),req.group);
        swing=req.action=="attack" && !(g && g->contains("sequence"));
        sustained=sustain ? std::move(family) : std::string{};
        return true;
    }
    void primary(Bundle const& b,Sample const& s) {
        auto g=group(b,s);
        bool sequenced=g && g->contains("sequence");
        if (sequenced) {
            auto const& seq=g->at("sequence");
            auto behavior=seq.value("behavior",std::string{});
            // Primary swings on these sequences reuse their item-use clips.
            if (behavior=="flint" || behavior=="shears" ||
                (behavior=="throwable" && !defines(b,s,"attack"))) {
                begin(b,request(s,"use"));
                return;
            }
            if (behavior=="mace") {
                auto at=s.attackStart.value_or(Sample::Strike{s.grounded,s.fallDistance});
                if (!at.grounded && at.fall>maceSmash) {
                    begin(b,request(s,"slam"),false,true);
                    return;
                }
            }
        }
        // Ordinary combos expire after 20 idle ticks. Item sequences use
        // a separate 30-tick window. A rejected swing advances neither.
        auto& chain=sequenced?sequence:normal;
        auto hit=request(s,"attack");
        auto const& id=s.item.empty()?s.group:s.item;
        auto gap=std::int64_t(s.tick)-chain.previous;
        if (chain.item==id && gap>=0 && gap<=(sequenced?30:20)) hit.variant=chain.next;
        if (begin(b,hit)) chain={hit.variant+1,s.tick,id};
    }
    void route(Bundle const& b,Sample const& s,Sample const& prev,ControllerState const& st,
               bool first,bool change) {
        // Two bows or crossbows share an item ID. Changing between their
        // slots ends a draw or hides a loaded projectile without a shot.
        bool swapped=!s.left && !prev.left && s.slot!=prev.slot &&
            (s.group=="BOW" || s.group=="CROSSBOW" || s.group=="SPEAR" || s.group=="TRIDENT");
        bool same=!first && !change && !swapped;
        if (swapped && !s.replayAge) useTicks=0;
        bool use=s.usingItem || s.shield;
        bool wasUse=same && (prev.usingItem || prev.shield);
        unsigned previous=useTicks;
        useTicks=use?std::min(100000u,useTicks+1u):0u;
        auto const& g=s.group;
        auto const& phase=s.phase;
        bool changedPhase=!phase.empty() && (!same || phase!=prev.phase);
        bool engaged=false;
        consuming=scope=false;
        bool freeHead=!s.gliding && !s.climbing && !s.crawling && st.fall<=0.;
        auto sustain=[&](char const* verb,std::string const& part={}) {
            engaged=begin(b,request(s,verb,part),true);
        };
        auto trigger=[&](char const* verb,std::string const& part={}) {
            return begin(b,request(s,verb,part));
        };
        if (g=="MAP") {
            auto groupDoc=group(b,s);
            auto anim=groupDoc?detail::find(*groupDoc,"animations"):nullptr;
            auto map=anim?detail::find(*anim,"map_view"):nullptr;
            double enter=map?detail::setting(*map,"look_down_enter",55.):55.;
            double exit=map?detail::setting(*map,"look_down_exit",18.):18.;
            mapView=use || s.pitch>=(mapView?exit:enter);
        }
        // Phase overrides are optional. An explicit release must be an edge
        // so a held network state never replays it on every render.
        if (!s.instant.group.empty() && s.instant.group!="FIREWORK") {
            // The matching stack can already be empty or a different bucket.
            // Use the accepted source hand without changing the selected item.
            begin(b,{s.instant.group,"use",s.instant.left?Hand::Left:Hand::Right,s.instant.occupied});
        } else if (changedPhase && (phase=="release" || phase=="shoot" || phase=="slam" ||
             phase=="cast" || phase=="reel" || phase=="shield_break" || phase=="shield_hit" || phase=="attack")) {
            if (g=="CROSSBOW") trigger("crossbow",phase);
            else if (g=="SPEAR" && phase=="attack") trigger("spear","attack");
            else if (phase=="attack") primary(b,s);
            else trigger(phase.c_str());
        } else if (g=="CROSSBOW" && ((s.attack && s.charged) || (same && prev.charged && !s.charged))) {
            trigger("crossbow","shoot");
        } else if (g=="SPEAR" && ((wasUse && !use) || (s.attack && use))) {
            trigger("spear","attack");
        } else if (g=="BOW" || g=="TRIDENT") {
            if (wasUse && !use && previous>=minimum) trigger("release");
            else if (use) sustain(g=="BOW" && (useTicks>=charge || phase=="hold")?"hold":"charge");
            else if (s.attack && !s.mining) primary(b,s);
        } else if (s.shield || (g=="SHIELD" && use)) {
            auto shield=request(s,"use_item");
            shield.group="SHIELD";
            engaged=begin(b,shield,true);
        } else if (g=="CROSSBOW" && use) {
            sustain("crossbow",s.charged || phase=="charge_idle"?"charge_idle":"charge");
        } else if (g=="SPEAR" && use) {
            sustain("spear","charge");
        } else if (g=="MACE" && s.attack && !s.mining) {
            primary(b,s);
        } else if (g=="MACE" && !s.grounded && s.dive.vertical<0. &&
                   (s.projectedFall>maceHeight || actions.family()=="MACE/charge/") &&
                   actions.family()!="MACE/slam/" && actions.family()!="MACE/attack/") {
            // Projected landing distance starts the windup. Only distance
            // already fallen at the attack can trigger the smash.
            sustain("charge");
        } else if (g=="SPYGLASS" && use) {
            if (freeHead) {
                sustain("spyglass_use");
                scope=engaged && actions.authors(Bone::Head);
            }
        } else if (g=="MAP" && mapView) {
            sustain("map_view");
        } else if (g=="CONSUMABLE" && use) {
            if (freeHead) {
                sustain(phase=="drinking" || (phase!="eating" && drink(s.item))?"drinking":"eating");
                consuming=engaged;
            }
        } else if (g=="FISHING_ROD" && use && !wasUse) {
            if (trigger(fishing?"reel":"cast")) fishing=!fishing;
        } else if (g=="FISHING_ROD" && (s.fishing || fishing || phase=="fishing") &&
                   (!actions.current() || !sustained.empty())) {
            sustain("fishing");
        } else if (use && !wasUse && defines(b,s,"use")) {
            trigger("use");
        } else if (s.mining) {
            sustain("mining");
        } else if (s.attack) {
            primary(b,s);
        } else if (use && !wasUse && !g.empty() && !defines(b,s,"use")) {
            trigger("interact");
        }
        if (!engaged && !sustained.empty()) {
            actions.stop(Priority::Item,.15);
            sustained.clear();
        }
        if (s.brokenShield) {
            Request hit{"SHIELD","shield_break",s.brokenLeft?Hand::Left:Hand::Right};
            if (auto a=action(b,hit)) reactions.play(*a,Priority::Reaction,true);
        } else if (s.hurt && !(reactions.current() && reactions.current()->id.starts_with("shield_break"))) {
            auto hit=request(s,s.hurtBackward?"hurt_backward":"hurt_forward");
            if (s.shield || (s.usingItem && s.group=="SHIELD")) {
                hit.group="SHIELD"; hit.action="shield_hit";
            }
            if (auto a=action(b,hit)) {
                if (a->fade<=0.) a->fade=.06;
                reactions.play(*a,Priority::Reaction);
            }
        }
    }
    Pose tick(Bundle const& b,Sample const& s,Sample const& prev,ControllerState& state,Pose base,bool first,
              bool passenger=false) {
        equipment.begin(b,s,prev,first,state);
        bool change=!first && (s.item!=prev.item || s.group!=prev.group || s.left!=prev.left);
        if (first || change || s.occupied!=prev.occupied || (s.group=="CROSSBOW" && s.charged!=prev.charged))
            setHeld(b,s,first,change);
        if (s.replayAge && s.usingItem) useTicks=s.replayAge;
        route(b,s,prev,state,first,change);
        if (s.replayAge) {
            double age=s.replayAge;
            if (s.group=="BOW" && s.usingItem && age+1.>=charge)
                age=std::max(0.,age+1.-charge);
            actions.seekItem(age*dt);
        }
        EmoteContext ctx{};
        ctx.onGround=s.grounded;
        ctx.spectator=s.spectator;
        ctx.airborne=!s.grounded || s.flying || s.gliding || !s.riding.empty();
        ctx.climbing=s.climbing;
        ctx.crawling=s.crawling;
        ctx.diving=s.swimming;
        surface.advance(s,state);
        ctx.shallowWater=s.underwater || surface.water;
        ctx.fence=s.fence;
        ctx.displacement=std::hypot(s.forward,s.right);
        ctx.directionMagnitude=std::abs(s.directionMagnitude);
        ctx.usingItem=s.usingItem;
        ctx.shielding=s.shield;
        ctx.attack=s.attack;
        ctx.mining=s.mining;
        ctx.swinging=actions.current()!=nullptr;
        ctx.hurt=s.hurt || reactions.current();
        ctx.equippingArmor=equipment.armor.current() || equipment.helmet.current();
        ctx.changingItem=change || equipment.swap || equipment.left.current() || equipment.right.current();
        ctx.runTransition=!state.transition.empty();
        ambient.tick(Rules(b),s,prev,ctx,state,base,first,!s.emote.empty() || greetings.current());
        if (!s.emote.empty()) if (auto a=greeting(b,s.emote)) greetings.trigger(*a,ctx);
        base=greetings.update(base,dt,ctx.eligible()?Motion::Standing:state.motion,ctx);
        base=equipment.hands(base,state.motion);
        // The standing pose must yield before it can overwrite a wave,
        // dance or balancing arm. Keep the item equipped and its clock live.
        bool allowHeld=!s.gliding && !s.flying && !s.climbing && !s.swimming &&
                       state.fall<=0. && !s.fence && !surface.water;
        bool ambientPose=greetings.current() || !state.ambient.empty();
        if (!allowHeld) heldWeight=0.;
        else heldWeight=std::clamp(heldWeight+dt*(ambientPose && s.group!="CROSSBOW"?-6.:8.),0.,1.);
        std::optional<Pose> seat;
        if (passenger) seat=base;
        auto seated=passenger?&*seat:nullptr;
        auto pose=held.update(base,dt,state.motion,{},seated);
        pose=mix(base,pose,smoother(heldWeight));
        surface.apply(b,pose);
        if (actions.overIdle()) surface.apply(b,base);
        base=applyActions(state,pose,s.flying || s.gliding,seated,&base);
        base=equipment.worn(base,state.motion);
        state.equipment=equipment.active();
        state.held=heldWeight>0.?name(held.current()):std::string_view{};
        state.emote=name(greetings.current());
        return base;
    }
    static void applyHands(Pose& base,Pose const& overlay) {
        for (auto bone:{Bone::RightArm,Bone::LeftArm,Bone::RightItem,Bone::LeftItem}) {
            for (auto part:{Component::Position,Component::Rotation,Component::Scale}) {
                auto i=slot(bone,part);
                if (overlay.authored[i]) base.set(i,overlay.value[i]);
            }
        }
    }
    Pose applyActions(ControllerState& state,Pose base,bool flight=false,Pose const* seat=nullptr,Pose const* motionBase=nullptr) {
        auto clip=actions.current();
        double step=dt;
        // Java controls the lifespan of a layer independently of the file's
        // loop flag. Pin sustained uses, including a long shield block. Cut
        // loop-tagged hand-in and shot actions at their first boundary.
        // The bow's held final frame still has a live bow_loop overlay.
        // Only pin the clock when the current action would actually end.
        if (!sustained.empty() && actions.expiresIn(dt))
            step=std::clamp(length(*clip)-actions.time()-1.e-7,0.,dt);
        if (clip && sustained.empty() && clip->loop!=Loop::Once && actions.time()+dt>=length(*clip))
            actions.stop(Priority::Item,.12);
        auto action=actions.update(base,step,state.motion,{},seat,motionBase);
        if (flight && swing) {
            // Keep flight's bank, head compensation and legs throughout
            // the swing, including the final transition back to idle.
            applyHands(base,action);
        } else base=action;
        base=reactions.update(base,dt,state.motion);
        state.item=name(actions.current());
        state.reaction=name(reactions.current());
        return base;
    }
    Pose traversal(Bundle const& b,Sample const& s,Sample const& prev,ControllerState& state,Pose base) {
        // A crawl or water entry owns the body. Fluid's only explicit
        // use_item binding is the shield. Its block and impact can still
        // affect the hands while standing actions are suspended.
        Sample block;
        block.shield=s.shield || (s.group=="SHIELD" && s.usingItem);
        block.left=s.left;
        block.occupied=s.occupied;
        block.hurt=s.hurt && block.shield;
        block.brokenShield=s.brokenShield;
        block.brokenLeft=s.brokenLeft;
        if (block.shield && block.left!=prev.left) sustained.clear();
        route(b,block,block,state,false,false);
        applyHands(base,applyActions(state,base));
        return base;
    }
};
} // namespace movement

// One instance per player. The bundle must stay alive and immutable until
// reset. Multiple skeleton or attachment passes share a single tick sample.
class Controller {
    Bundle const* source{};
    movement::MotionDriver driver;
    movement::ItemDriver items;
    ControllerState status;
    Sample last;
    Pose previous,current;
    GreetingWindow greeting;
    movement::Lean lean;
    bool traversing{};

    void tick(Bundle const& b,Sample const& s,float lastDraw=-1.f) {
        bool first=!source;
        using Mode=movement::MotionDriver::Mode;
        auto old=driver.mode;
        bool wasFalling=status.fall>0.;
        // Use the exact arm and leg angles that reached the last successful
        // draw. Do not let the render thread mutate the controller or retain
        // a pointer into this tick. The root-only lean has no limb channels.
        std::optional<Pose> rendered;
        if (lastDraw>=0.f && lastDraw<=1.f && old==Mode::Air && s.grounded && s.sprint && !first)
            rendered=greeting.at(previous,current,lastDraw);
        auto previousCart=driver.cart;
        auto base=driver.tick(movement::Rules(b),s,status,first,rendered?&*rendered:nullptr);
        bool air=driver.mode==Mode::Air && driver.entry.variant==dive::Variant::None;
        bool takeoff=!first && old==Mode::Ground && air && s.vertical>.04;
        bool onset=!first && (old==Mode::Fly || (status.fall>0. && !wasFalling));
        lean.tick(s,driver.mode==Mode::Ground,takeoff,air,status.fall>0.,onset);
        previous=current;
        if (driver.mode!=old) previousCart.apply(previous,1.f);
        bool exclusive=driver.mode==movement::MotionDriver::Mode::Crawl || driver.entry.variant!=dive::Variant::None;
        bool changed=exclusive!=traversing || (driver.mode==Mode::Climb && old!=Mode::Climb);
        if (changed) {
            items={};
            status.item=status.held=status.reaction=status.equipment=status.emote={};
            status.balance=status.statusIdle=status.biome=status.shiver=status.ambient={};
            traversing=exclusive;
        }
        current=exclusive?items.traversal(b,s,last,status,base):items.tick(b,s,last,status,base,first || changed,
                        driver.mode==Mode::Sit || driver.mode==Mode::Ride);
        driver.cart.protect(base,current);
        current.crawlContact=driver.mode==Mode::Crawl ? 1. : 0.;
        greeting.start=greeting.finish;
        greeting.finish=items.greetings.greetingClock(current);
        if (first) greeting.start=greeting.finish;
        current.aim=previous.aim;
        current.aim.tick(items.consuming,items.scope,driver.glide.rotate.blend);
        if (first) {
            previous=current;
            previous.aim={};
        }
        last=s; source=&b;
        ++status.steps;
    }
public:
    void reset() { *this=Controller{}; }
    // Expose only self-contained render frames. A borrowed bundle is
    // usable by synchronous callers, never by a deferred draw.
    GreetingWindow greetingWindow() const noexcept {
        if (!greeting.sourceOwner || greeting.sourceOwner.get()!=source || !greeting.active()) return {};
        return greeting;
    }
    movement::LeanFrame leanFrame() const noexcept { return lean.frame; }
    movement::RideFrame rideFrame() const noexcept { return driver.passenger.frame; }
    movement::SwimHeightFrame swimFrame() const noexcept { return driver.water.frame; }
    movement::CartGrip cartFrame() const noexcept { return driver.cart; }
    bool emotePlaying() const noexcept { return items.greetings.emotePlaying(); }
    ControllerState const& state() const noexcept { return status; }
    // An input event belongs to a simulation step. A repeated render or
    // duplicate player callback within the current tick cannot consume it.
    bool advances(Bundle const& b,Sample const& s) const noexcept {
        return source!=&b || s.actor!=last.actor || s.dimension!=last.dimension || s.tick!=last.tick;
    }
    Pose pose(std::shared_ptr<Bundle const> const& owner,Sample const& s,float partial,float lastDraw=-1.f) {
        if (!owner) { reset();return {}; }
        // Retain the old bundle until the reset on source change. Its
        // address cannot be recycled while this controller still uses it.
        auto out=pose(*owner,s,partial,lastDraw);
        if (source && !greeting.sourceOwner) greeting.sourceOwner=owner;
        return out;
    }
    Pose pose(Bundle const& b,Sample const& s,float partial,float lastDraw=-1.f) {
        if (s.foreign || s.spectator || !std::isfinite(s.forward) || !std::isfinite(s.right) ||
            !std::isfinite(s.vertical) || !std::isfinite(s.fallDistance) || !std::isfinite(s.projectedFall) ||
            !std::isfinite(s.pitch) || !std::isfinite(s.useSpeed) || !std::isfinite(s.directionMagnitude)) {
            if (source) reset();
            return {};
        }
        auto delta=std::int64_t(s.tick)-last.tick;
        if (source && (source!=&b || s.actor!=last.actor || s.dimension!=last.dimension || delta<0 || delta>4))
            reset();
        if (source && delta>1) {
            auto gap=last;
            gap.emote.clear();
            gap.attack=gap.hurt=gap.brokenShield=false;
            gap.instant={};
            gap.attackStart.reset();
            gap.replayAge=0;
            for (std::int64_t i=1;i<delta;++i) { ++gap.tick; tick(b,gap); }
        }
        if (!source || delta>0) tick(b,s,source && delta==1?lastDraw:-1.f);
        return greeting.at(previous,current,std::isfinite(partial)?detail::fraction(partial):1.);
    }
};
} // namespace punchy_moves
