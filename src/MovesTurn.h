#pragma once
#include "MovesClimb.h"
#include "MovesMotion.h"

namespace punchy_moves::turn {
// Fluid & Foolish uses the default STEPS mode. Keep the clips local to
// sampling so a published frame need not retain a pointer into the bundle.
struct Settings {
    Clip const *left{},*right{},*leftAdd{},*rightAdd{};
    double threshold{},delay{},fade{},reference{};

    static bool valid(Clip const* c) {
        if (!c || !std::isfinite(length(*c)) || length(*c)<=0.) return false;
        bool l=false,r=false;
        for (auto const& track:c->tracks) {
            l|=track.bone=="left_leg";
            r|=track.bone=="right_leg";
        }
        return l && r;
    }
    static Settings read(Bundle const& b) {
        movement::Rules rules(b);
        auto doc=detail::find(rules.defaults,"turn_in_place");
        if (!doc || !doc->value("enabled",false) || doc->value("mode",std::string{"steps"})!="steps") return {};
        auto get=[&](char const* field){return rules.lookup(doc,field);};
        auto a=get("left"),z=get("right");
        if (!valid(a) || !valid(z)) return {};
        auto l=get("left_add"),r=get("right_add");
        return {a,z,l?l:get("left_overlay"),r?r:get("right_overlay"),
            std::clamp(detail::setting(*doc,"minimum_turn_degrees",45.),2.,90.),
            std::clamp(detail::setting(*doc,"look_idle_seconds",2.),0.,10.),
            std::clamp(detail::setting(*doc,"fade_out_seconds",.12),.05,.4),
            std::clamp(detail::setting(*doc,"reference_degrees",45.),1.,180.)};
    }
};

struct Layer {
    double time{},weight{};
    bool left{};
    Mask allowed{};
    void apply(Pose& base,Settings const& cfg) const {
        if (!(weight>0.) || !allowed.any()) return;
        auto clip=left?cfg.left:cfg.right;
        auto addition=left?cfg.leftAdd:cfg.rightAdd;
        auto add=[&](Clip const& c,double factor) {
            auto p=sample(c,time,false,false,true);
            modelSpace(p,false);
            for (std::size_t i=0;i<slots;++i) if (allowed[i/3] && p.authored[i]) {
                Vector value=base.value[i];
                for (int j=0;j<3;++j) {
                    if (i%3==2) value[j]*=1.+(p.value[i][j]-1.)*factor;
                    else value[j]+=p.value[i][j]*factor;
                }
                base.set(i,value);
            }
        };
        add(*clip,weight);
        if (addition) {
            auto span=length(*clip)-length(*addition);
            add(*addition,weight*(span>0.?smooth((length(*clip)-time)/span):1.));
        }
    }
};

inline Mask available(Bundle const& b,ControllerState const& c,bool upper) {
    Mask m;
    for (auto bone:{Bone::LeftLeg,Bone::RightLeg,Bone::LeftArm,Bone::RightArm,Bone::Body,Bone::Head})
        if (upper || bone==Bone::LeftLeg || bone==Bone::RightLeg) m.set(size_t(bone));
    // Give authored action and emote tracks priority, including an occupied
    // arm. A motionless held item leaves the legs free to step.
    for (auto id:{c.item,c.reaction,c.emote,c.held}) {
        if (id.empty()) continue;
        auto it=b.clips.find(id);
        if (it==b.clips.end()) continue;
        for (auto const& track:it->second.tracks) {
            auto bone=boneId(track.bone);
            if (id==c.held && (bone==Bone::LeftLeg || bone==Bone::RightLeg)) continue;
            m.reset(size_t(bone));
        }
    }
    return m;
}

struct Steps {
    Layer previous,current;
    int tick{},quietTick{};
    float previousOffset{},currentOffset{},body{},quietYaw{},quietPitch{},start{},target{},releaseYaw{};
    double releaseTime{},strength{};
    bool ready{},managed{},playing{},releasing{};
    float offset(float partial) const {
        return ready && partial>=0 && partial<=1?climb::interpolate(previousOffset,currentOffset,partial):0.f;
    }
    void advance(Bundle const& b,Sample const& input,ControllerState const& state,
                 float nativeYaw,float look,bool orbit,Pose& before,Pose& after) {
        if (!input.grounded || input.crouch || input.swimming || input.underwater || input.dive.inWater ||
            input.fence || input.wading || !state.balance.empty() || !state.statusIdle.empty() ||
            input.dive.inLava || input.climbing || input.crawling || input.flying || input.gliding ||
            input.foreign || input.spectator || !input.riding.empty() || orbit ||
            (input.group=="MAP" && !state.item.empty()) ||
            !std::isfinite(nativeYaw) || !std::isfinite(look) || !std::isfinite(input.pitch)) {
            *this={};return;
        }
        auto cfg=Settings::read(b);
        if (!cfg.left) { *this={};return; }
        auto delta=std::int64_t(input.tick)-tick;
        if (!ready || delta<0 || delta>4) {
            *this={};ready=true;tick=quietTick=input.tick;
            body=nativeYaw;quietYaw=look;quietPitch=float(input.pitch);
            return;
        }
        if (delta>0) {
            tick=input.tick;
            if (std::abs(climb::wrap(look-quietYaw))>.15f || std::abs(input.pitch-quietPitch)>.15) {
                quietYaw=look;quietPitch=float(input.pitch);quietTick=tick;
            }
            previous=current;
            previousOffset=currentOffset;
            double dt=double(delta)*movement::dt;
            bool moving=input.sprint || std::abs(input.directionMagnitude)>.05 ||
                        std::hypot(input.right,input.forward)>.0125;
            bool action=input.attack || input.mining || input.usingItem || input.shield || input.hurt ||
                        !state.item.empty() || !state.reaction.empty() || !state.emote.empty() || !state.transition.empty() ||
                        !state.equipment.empty() || !state.ambient.empty() || !state.shiver.empty();
            if (moving) {
                current={};playing=false;
                if (managed) {
                    if (!releasing) { releasing=true;releaseYaw=body;releaseTime=0.; }
                    releaseTime+=dt;
                    body=climb::interpolate(releaseYaw,nativeYaw,float(smooth(releaseTime/cfg.fade)));
                    if (releaseTime>=cfg.fade) managed=releasing=false;
                }
                if (!managed) body=nativeYaw;
            } else {
                managed=true;releasing=false;
                if (playing) {
                    auto duration=length(*(current.left?cfg.left:cfg.right));
                    current.time=std::min(current.time+dt,duration);
                    // Neither of the supplied steps has a root rotation track.
                    body=climb::interpolate(start,target,float(smooth(current.time/duration)));
                    current.weight=strength*smooth(current.time/.08)*
                        smooth((duration-current.time)/std::min(cfg.fade,.2*duration));
                    current.allowed=available(b,state,!action);
                    if (current.time>=duration) { body=target;playing=false;current={}; }
                } else {
                    auto angle=climb::wrap(look-body);
                    auto magnitude=std::abs(angle);
                    double quiet=double(std::int64_t(tick)-quietTick)*movement::dt;
                    if (magnitude>1.f && (action || magnitude>=cfg.threshold || quiet>=cfg.delay)) {
                        start=body;target=body+angle;
                        strength=std::min(1.,magnitude/cfg.reference);
                        current={};current.left=angle<0.f;playing=true;
                    }
                }
            }
            currentOffset=climb::wrap(body-nativeYaw);
        }
        previous.apply(before,cfg);
        current.apply(after,cfg);
    }
};
} // namespace punchy_moves::turn
