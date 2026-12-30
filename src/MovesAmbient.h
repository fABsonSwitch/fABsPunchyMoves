#pragma once
#include "MovesMotion.h"
#include <random>

namespace punchy_moves::movement {
// Java's LoopLayer and OneShotLayer use independent, linear clocks with
// smootherstep weights. All six ambient clips keep their native duration.
struct AmbientLayer {
    Clip const* clip{};
    double time{},blend{};
    bool playing() const { return clip && time<length(*clip); }
    void advance(bool active,double in=8.,double out=6.) {
        if (!clip) return;
        time+=dt;
        blend=std::clamp(blend+(active?in:-out)*dt,0.,1.);
        if (blend<1.e-7 && !active) *this={};
    }
    void loop(Clip const* target,double in,double out) {
        if (target && target!=clip) *this={target};
        advance(target!=nullptr,in,out);
    }
    void apply(Pose& base,bool replace=false,double outro=0.) const {
        if (!clip) return;
        auto p=frame(clip,time);
        double w=smoother(blend);
        if (outro>0.) w*=smoother((length(*clip)-time)/outro);
        if (replace) {
            Mask all;all.set();
            auto target=base;
            overlay(target,p,Mode::Override,all);
            base=mix(base,target,w);
        } else if (outro>0.) addOneShot(base,p,w);
        else add(base,p,w);
    }
};

struct AmbientDriver {
    AmbientLayer status,biome,shiver,music,idle;
    bool frozen{},winter{},frostEvent{},stopping{};
    double coldDelay{},idleDelay{},still{},moving{};
    unsigned jumps{},attacks{},mines{};
    Clip const* previousIdle{};
    std::minstd_rand random{1};

    // Reproducible for matching actor and tick sequences, without any
    // changes to the game or simulation RNG.
    bool due(Rules const& r,char const* group,double& seconds) {
        auto interval=[&] {
            double lo=std::max(1.,r.number(group,"min_interval_seconds",20.));
            double hi=std::max(lo,r.number(group,"max_interval_seconds",45.));
            return std::uniform_real_distribution<double>(lo,hi)(random);
        };
        if (seconds<=0.) seconds=interval();
        seconds-=dt;
        if (seconds>1.e-7) return false;
        seconds=interval();
        return std::uniform_real_distribution<double>()(random)<detail::fraction(r.number(group,"chance",1.));
    }
    Clip const* variant(Rules const& r) {
        auto d=detail::find(r.defaults,"idle_events");
        auto list=d?detail::find(*d,"variants"):nullptr;
        if (!list || !list->is_array()) return {};
        Clip const* choice{},*fallback{};
        unsigned count{};
        for (auto const& entry:*list) if (entry.is_string()) {
            auto c=resolve(r.b,entry.get_ref<std::string const&>());
            if (!c) continue;
            fallback=c;
            if (c!=previousIdle && std::uniform_int_distribution<unsigned>(1,++count)(random)==1)
                choice=c;
        }
        previousIdle=choice?choice:fallback;
        return previousIdle;
    }
    void climate(Rules const& r,Sample const& s,EmoteContext& ctx,ControllerState& state,
                 bool clear,bool motion) {
        bool cold=std::isfinite(s.temperature) && s.temperature<=float(r.number("biome","temperature_max",.15));
        if (cold!=winter) {
            winter=cold;biome={};coldDelay=0.;
        }
        biome.loop(cold && clear?r.clip("biome","pose"):nullptr,4.,3.);
        state.biome=name(biome.clip);
        auto trigger=float(std::clamp(r.number("cold","trigger_progress",.05),.001,1.));
        auto reset=std::min(trigger,float(detail::fraction(r.number("cold","reset_progress",.01))));
        float level=std::isfinite(s.freezing)?std::clamp(s.freezing,0.f,1.f):0.f;
        if (!frozen && level>=trigger) {
            if (auto c=r.clip("cold")) {
                if (c!=biome.clip) {shiver={c};frostEvent=true;}
                frozen=true;
            }
        } else if (frozen && level<=reset) frozen=false;
        shiver.advance(shiver.playing());
        if (cold && clear && !shiver.clip) {
            auto cfg=detail::find(r.defaults,"biome");
            auto allow=cfg?detail::find(*cfg,"event_while_moving"):nullptr;
            if ((!motion || (allow && *allow==true)) && due(r,"biome",coldDelay)) {
                shiver={r.clip("biome","event")};frostEvent=false;
            }
        }
        state.shiver=name(shiver.clip);
        ctx.cold=frostEvent && shiver.playing();
        ctx.biomeEvent=!frostEvent && shiver.playing();
    }
    void listen(Rules const& r,Sample const& s,Sample const& prev,bool motion,bool eligible) {
        if (music.clip) {
            moving=motion?moving+dt:0.;
            if (prev.grounded && !s.grounded && s.vertical>.04) ++jumps;
            if (s.mining && (s.attack || !prev.mining)) ++mines;
            if (s.attack && !s.mining) ++attacks;
            if (!s.jukebox || jumps>=2 || attacks>=2 || mines>=2 ||
                moving+1.e-7>=r.number("music_listening","movement_stop_delay_seconds",1.)) stopping=true;
        } else {
            moving=0.;jumps=attacks=mines=0;stopping=false;
        }
        bool start=eligible && still+1.e-7>=r.number("music_listening","start_delay_seconds",1.);
        bool on=s.jukebox && !stopping && (music.clip || start);
        music.loop(on?r.clip("music_listening","loop"):nullptr,2.5,2.);
    }

    void tick(Rules const& r,Sample const& s,Sample const& prev,EmoteContext& ctx,
              ControllerState& state,Pose& base,bool first,bool greeting) {
        if (first) random.seed(unsigned(s.actor ^ (s.actor>>32) ^ unsigned(s.tick)));
        bool motion=ctx.displacement>.0125 || ctx.directionMagnitude>.05;
        bool normal=!s.flying && !s.gliding && !s.climbing && !s.crawling && !s.swimming &&
                    !s.underwater && !s.dive.inLava && s.riding.empty() && state.fall<=0.;
        bool clear=normal && !ctx.fence && !ctx.shallowWater;
        status.loop(s.nausea && normal && s.grounded && !motion?r.clip("nausea"):nullptr,4.,5.);
        state.statusIdle=name(status.clip);
        climate(r,s,ctx,state,clear,motion);
        bool eligible=clear && ctx.eligible();
        still=eligible?still+dt:0.;
        if (!clear || greeting) {
            music={};idle={};idleDelay=0.;
        } else {
            listen(r,s,prev,motion && s.grounded,eligible);
            if (!eligible || music.clip) {
                idle={};idleDelay=0.;
            } else if (idle.clip) idle.advance(idle.playing());
            else if (due(r,"idle_events",idleDelay)) idle={variant(r)};
        }
        state.ambient=name(music.clip?music.clip:idle.clip);
        status.apply(base,true);
        biome.apply(base);
        music.apply(base);
        idle.apply(base,false,1./3.);
        // The supplied shiver clip authors only body, head and arm tracks.
        shiver.apply(base);
    }
};
} // namespace punchy_moves::movement
