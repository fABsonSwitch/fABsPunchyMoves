#pragma once

#include "MovesActions.h"
#include <deque>
#include <memory>
#include <span>

namespace punchy_moves {
inline double smooth(double x) {
    x = std::clamp(x, 0., 1.);
    return x*x*(3.-2.*x);
}

// Single-action arbitration is separate from the ordering of eligible layers.
enum class Priority { Base, Idle, Emote, Item, Reaction, Foreign };
enum class Pass {
    Biome, BiomeEvent, Music, Greeting, IdleEvent, Cold, HandIn, Throw, ItemSwitch, ItemChange,
    Held, ItemIdle, Map, Mining, Eat, Drink, Attack, Crossbow, Spear, Trident, Spyglass,
    Shield, Hurt, Armor, Crouch, Sequence, ItemUse, ShieldReaction
};
struct Layer { Pass pass; Action const* action; double time{}, weight{1.}; };
inline Pose compose(Pose pose, std::span<Layer const> ordered, Motion motion = Motion::Standing) {
    Pass previous = Pass::Biome;
    for (auto const& l : ordered) {
        detail::require(l.pass >= previous);
        previous = l.pass;
        if (!l.action || l.weight<=0) continue;
        pose = mix(pose, l.action->compose(pose,l.time,motion), l.weight);
    }
    return pose;
}

// Booleans come from a per-player host, not keyboard state.
struct EmoteContext {
    bool onGround{true}, spectator{}, airborne{}, climbing{}, crawling{}, diving{}, shallowWater{}, fence{};
    bool usingItem{}, attack{}, mining{}, swinging{}, jumpOrLand{}, runTransition{}, changingItem{};
    bool hurt{}, charging{}, shielding{}, equippingArmor{}, cold{}, biomeEvent{}, spatialGui{};
    double displacement{}, directionMagnitude{};
    bool eligible() const {
        return onGround && !spectator && !airborne && !climbing && !crawling && !diving &&
               !shallowWater && !fence && !usingItem && !attack && !mining && !swinging &&
               !jumpOrLand && !runTransition && !changingItem && !hurt && !charging && !shielding &&
               !equippingArmor && !cold && !biomeEvent && !spatialGui &&
               displacement<=.0125 && directionMagnitude<=.05;
    }
};

// Keep the difference between the last displayed pose and the first target.
// Subsequent frames retain their own motion during the fade.
struct Carry {
    Pose source, anchor;
    bool active{}, anchored{};
    double age{}, rate{6.};
    void capture(Pose const& current, double response = 6.) {
        active = true; anchored = false; age = 0.; source = current; rate = response;
    }
    Pose apply(Pose target, double dt) {
        if (!active) return target;
        if (!anchored) { anchor = target; anchored = true; }
        age += dt;
        double w = smoother(1.-age*rate);
        if (w<=0.) { active=false; return target; }
        for (size_t i=0;i<slots;++i) {
            if (!source.authored[i] && !anchor.authored[i]) continue;
            if (i%3==1) {
                auto delta = rotation::multiply(rotation::inverse(rotation::quat(anchor.value[i])),
                                               rotation::quat(source.value[i]));
                auto q = rotation::multiply(rotation::quat(target.value[i]), rotation::slerp({},delta,w));
                target.set(i, rotation::angles(q));
            } else {
                Vector v=target.value[i];
                for (size_t j=0;j<3;++j) v[j]+=(source.value[i][j]-anchor.value[i][j])*w;
                target.set(i,v);
            }
        }
        return target;
    }
};

// One-shot overlays add a signed Euler delta on each axis. Restrict that
// rule to the overlay itself. Crossfades still interpolate full poses.
inline void addOneShot(Pose& base,Pose const& part,double weight,bool subtract=false) {
    if (!(weight>1.e-4)) return;
    weight=std::min(weight,1.)*(subtract?-1.:1.);
    for (size_t i=0;i<slots;++i) if (part.authored[i]) {
        auto target=base.value[i];
        for (size_t j=0;j<3;++j) {
            double delta=part.value[i][j];
            if (i%3==2) delta-=1.;
            if (i%3==1) {
                delta=std::fmod(delta,360.);
                if (delta>=180.) delta-=360.;
                if (delta< -180.) delta+=360.;
            }
            target[j]+=delta*weight;
        }
        base.set(i,target);
    }
}

// Fast emotes can cross multiple authored keys between two player ticks.
// Sample their animation clock before applying the weighted Euler overlay.
// Retargets, interruptions and layered equipment keep the ordinary blend.
struct GreetingWindow {
    struct Clock {
        Clip const* clip{};
        double time{},blend{};
        void apply(Pose& to,bool subtract=false) const {
            double w=smoother(blend);
            if (clip->loop!=Loop::Repeat) w*=smoother((length(*clip)-time)*3.);
            if (!(w>1.e-4)) return;
            auto part=sample(*clip,time,false,false,true);
            modelSpace(part,clip->id=="idle");
            addOneShot(to,part,w,subtract);
        }
    };
    Clock start,finish;
    // A snapshot pins the immutable source of both clocks. A render
    // callback may still own a frame after the host has exited a world.
    std::shared_ptr<Bundle const> sourceOwner{};
    bool active() const {
        return finish.clip && ((start.clip==finish.clip && finish.time>=start.time) ||
                               (!start.clip && finish.time<=.050001 && finish.blend<=.400001));
    }
    Pose at(Pose const& first,Pose const& last,double alpha) const {
        if (!active() || !(alpha>0. && alpha<1.)) return mix(first,last,alpha);
        auto a=first,b=last;
        if (start.clip) start.apply(a,true);
        finish.apply(b,true);
        auto result=mix(a,b,alpha);
        Clock cur{finish.clip,std::lerp(start.time,finish.time,alpha),std::lerp(start.blend,finish.blend,alpha)};
        cur.apply(result);
        return result;
    }
};

class Player {
    struct Stage {
        Action action;
        double age{}, fade{};
    };
    // Left-associated blend nodes. Older clocks keep running; once a fade
    // completes its entire predecessor chain is no longer needed.
    std::deque<Stage> stages;
    Priority owner{Priority::Base};
    Pose displayed;
    Carry carry;
    double greetingBlend{};
    bool hasDisplay{};
    GreetingWindow::Clock lastFade{};
    void clear() { stages.clear(); owner=Priority::Base; greetingBlend=0; }
    static constexpr size_t maxStages=16;
public:
    Priority priority() const noexcept { return owner; }
    std::string_view family() const noexcept {
        return stages.empty()?std::string_view{}:std::string_view(stages.back().action.family);
    }
    double time() const noexcept { return stages.empty() ? 0. : stages.back().age; }
    Clip const* current() const noexcept { return stages.empty() ? nullptr : stages.back().action.clip; }
    // Late action delivery must not replay the windup or advance an
    // entire actor. Move only the newly started item layer.
    void seekItem(double elapsed) {
        if (owner==Priority::Item && !stages.empty() && time()==0. && elapsed>0. && std::isfinite(elapsed))
            stages.back().age=elapsed;
    }
    bool overIdle() const {
        for (auto const& stage:stages) if (stage.action.underlay) return true;
        return false;
    }
    bool authors(Bone bone) const {
        auto has=[bone](Clip const* clip) {
            if (clip) for (auto const& t:clip->tracks) if (t.bone==boneNames[size_t(bone)]) return true;
            return false;
        };
        if (has(current()) || (!stages.empty() && has(stages.back().action.underlay))) return true;
        if (!stages.empty()) for (auto const& o:stages.back().action.overlays)
            if (o.mask[size_t(bone)] && has(o.clip)) return true;
        return false;
    }
    bool expiresIn(double seconds) const {
        return !stages.empty() && stages.back().action.finished(time()+seconds);
    }
    GreetingWindow::Clock greetingClock(Pose const& result) const {
        // The logic clock has expired but Java still samples the last
        // fraction of the blend. Never keep it through a new action.
        if (lastFade.clip && owner==Priority::Base && stages.empty() && !carry.active &&
            displayed.value==result.value && displayed.authored==result.authored) return lastFade;
        if (owner!=Priority::Emote || stages.size()!=1 || carry.active ||
            stages.front().action.holdLast || stages.front().action.reverse ||
            displayed.value!=result.value || displayed.authored!=result.authored) return {};
        return {current(),std::min(length(*current()),time()),greetingBlend};
    }
    bool emotePlaying() const {
        return owner==Priority::Emote && current() && time()<length(*current());
    }
    void reset() { *this = Player{}; }
    void foreign(bool enabled) {
        if (enabled || owner == Priority::Foreign) {
            reset();
            if (enabled) owner = Priority::Foreign;
        }
    }
    bool play(Action const& incoming, Priority p, bool force = false) {
        if (!incoming.clip || owner == Priority::Foreign || p <= Priority::Base || p >= Priority::Foreign) return false;
        if (!force && !stages.empty()) {
            if (p < owner) return false;
            auto const& old=stages.back().action;
            bool same = old.family.empty() ? incoming.clip==old.clip : incoming.family==old.family;
            if (p==owner && same && !incoming.greeting && !old.ready(time())) return false;
        }
        double fade = std::max(0., incoming.fade);
        if (incoming.greeting) {
            if (hasDisplay) carry.capture(displayed);
            if (owner!=Priority::Emote) clear();
            // Only retarget the moving greeting when one already exists.
            fade = stages.empty() ? 0. : .125;
        } else if (owner==Priority::Emote || stages.size()>=maxStages) {
            if (hasDisplay) carry.capture(displayed);
            clear();
        }
        if (fade == 0.) stages.clear();
        stages.push_back({incoming,0.,fade});
        owner = p;
        return true;
    }
    bool trigger(Action const& greeting, EmoteContext const& context) {
        return greeting.greeting && context.eligible() && play(greeting,Priority::Emote);
    }
    bool stop(Priority p, double fade = 0) {
        if (stages.empty() || p!=owner) return false;
        if (hasDisplay && fade>0.) carry.capture(displayed,1./fade);
        else carry.active=false;
        clear();
        return true;
    }
    Pose update(Pose const& base, double seconds, Motion motion = Motion::Standing,
                EmoteContext const& context = {},Pose const* seat=nullptr,Pose const* motionBase=nullptr) {
        // Keep the normal held pose for entrance and recovery. For the
        // actual over_idle layer, retain only the underlying locomotion.
        auto layer=[&](Action const& a,double t) {
            return a.compose(a.underlay && motionBase?*motionBase:base,t,motion,seat);
        };
        lastFade={};
        if (owner==Priority::Foreign) return base;
        if (!std::isfinite(seconds) || seconds<0) seconds=0;
        if (owner==Priority::Emote && (!context.eligible() || motion!=Motion::Standing))
            stop(owner,1./6.);
        double carryTime=seconds;
        if (!stages.empty()) {
            auto const& active = stages.back().action;
            auto before=time();
            for (auto& s:stages) s.age += seconds;
            auto end=length(*active.clip);
            if (active.greeting) {
                // Greeting is a one-shot even for a clip whose file requests looping.
                // The active test precedes the 20 Hz update. A clip that
                // ends between ticks keeps its full weight to the last sample.
                double live=std::clamp(std::ceil((end-before)*20.-1.e-8)/20.,0.,seconds);
                greetingBlend=std::max(0.,std::min(1.,greetingBlend+8.*live)-6.*(seconds-live));
                if (time()>=end && greetingBlend<=0.) {
                    if (stages.size()==1 && !carry.active && !active.holdLast && !active.reverse)
                        lastFade={active.clip,end,0.};
                    clear();
                }
            } else if (active.finished(time())) {
                carryTime=time()-end;
                if (active.fade>0.) carry.capture(layer(active,end),1./active.fade);
                clear();
            }
        }
        for (size_t i=stages.size();i>1;--i) if (stages[i-1].age>=stages[i-1].fade) {
            stages.erase(stages.begin(),stages.begin()+(i-1));
            break;
        }
        Pose output=base;
        if (owner==Priority::Emote) {
            Pose delta;
            for (auto const& s:stages) {
                auto const& clip=*s.action.clip;
                auto part=sample(clip,s.age,s.action.holdLast,s.action.reverse,true);
                modelSpace(part,clip.id=="idle");
                delta=mix(delta,part,s.fade>0. ? smooth(s.age/s.fade) : 1.);
            }
            double weight=smoother(greetingBlend);
            if (current()->loop!=Loop::Repeat) weight*=smoother((length(*current())-time())*3.);
            addOneShot(output,delta,weight);
        } else for (auto const& s:stages) {
            Pose target=layer(s.action,s.age);
            output=mix(output,target,s.fade>0. ? smooth(s.age/s.fade) : 1.);
        }
        displayed=carry.apply(output,carryTime);
        hasDisplay=true;
        return displayed;
    }
};
} // namespace punchy_moves
