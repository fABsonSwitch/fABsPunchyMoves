#pragma once
#include "MovesSample.h"

namespace punchy_moves {

struct ControllerState {
    std::string_view locomotion, transition, item, reaction, emote, held;
    std::string_view equipment,balance;
    std::string_view statusIdle,biome,shiver,ambient;
    Motion motion{Motion::Standing};
    double phase{}, amplitude{}, walk{}, sprint{}, crouch{}, descent{}, fall{}, landing{}, swimTime{};
    std::uint64_t steps{};
};

namespace movement {
inline constexpr double dt=.05;
inline double unit(double x) { return x-std::floor(x); }
inline double approach(double value,double target,double rate) {
    return std::lerp(value,target,1.-std::exp(-rate*dt));
}
inline std::string_view name(Clip const* c) { return c ? std::string_view(c->id) : std::string_view{}; }
inline Pose frame(Clip const* c,double t,bool reverse=false) {
    if (!c) return {};
    auto p=sample(*c,t,false,reverse);
    modelSpace(p,c->id=="idle");
    return p;
}
inline void add(Pose& to,Pose const& p,double weight=1.) {
    if (weight<=0.) return;
    Mask all; all.set();
    overlay(to,weight>=1. ? p : mix({},p,weight),Mode::Additive,all);
}

// All clip pointers remain owned by the immutable imported bundle.
struct Rules {
    Bundle const& b;
    Document const& defaults;
    explicit Rules(Bundle const& source) : b(source),defaults(b.compat.at("defaults").at("animations")) {}
    double number(char const* group,char const* key,double fallback) const {
        auto node=detail::find(defaults,group);
        return node ? detail::setting(*node,key,fallback) : fallback;
    }
    Clip const* lookup(Document const* doc,char const* key) const {
        auto p=doc ? detail::find(*doc,key) : nullptr;
        return p && p->is_string() ? resolve(b,p->get_ref<std::string const&>()) : nullptr;
    }
    Clip const* clip(char const* group,char const* key="clip") const {
        return lookup(detail::find(defaults,group),key);
    }
    Clip const* jump(char const* type,char const* side) const {
        auto d=detail::find(defaults,"jump");
        return lookup(d ? detail::find(*d,type) : nullptr,side);
    }
    Document const* direction(bool crawl,char const* key) const {
        auto d=detail::find(defaults,crawl?"crawling":"walking");
        auto directions=d ? detail::find(*d,"directions") : nullptr;
        return directions ? detail::find(*directions,key) : nullptr;
    }
};

struct Ground {
    double crawlPhase{}, idleTime{}, crouchTime{}, useScale{1.};
    std::array<double,4> weights{1.,0.,0.,0.};
    Clip const* run{};
    double runTime{};
    bool running{},nextRunRight{true};

    Pose tick(Rules const& r,Sample const& s,ControllerState& state,bool grounded,bool crawl,bool first,bool startAllowed) {
        double speed=std::hypot(s.forward,s.right);
        bool crouching=grounded && s.crouch;
        bool sprinting=grounded && !crouching && s.sprint && s.forward>.05*speed;
        double minimum=std::max(0.,r.number("walking","minimum_displacement",.0005));
        double maximum=std::max(minimum,r.number("walking","maximum_displacement",.35));
        double distance=speed<minimum || speed>8. ? 0. : std::min(maximum,speed);
        bool moving=distance>0.;
        double use=s.usingItem ? std::clamp(s.useSpeed,.1,1.) : 1.;
        useScale=approach(useScale,use,9.);
        double stride=std::max(.05,r.number("walking",crouching?"crouch_stride_blocks_per_cycle":
                           sprinting?"sprint_stride_blocks_per_cycle":"stride_blocks_per_cycle",crouching?1.15:1.67));
        double cap=std::max(0.,r.number("walking",crouching?"crouch_max_cycles_per_second":
                         sprinting?"sprint_max_cycles_per_second":"max_cycles_per_second",
                         crouching?.75:sprinting?1.5833334:1.25));
        if (moving && grounded) state.phase=unit(state.phase+std::min(distance/stride,dt*cap));
        if (crawl && moving) crawlPhase=unit(crawlPhase+dt*std::clamp(speed*10.,.35,1.45));
        double reference=r.number("walking","amplitude_reference_speed",0.)*use;
        double maxAmp=std::max(0.,r.number("walking","max_amplitude",1.2));
        state.amplitude=approach(state.amplitude,reference>0.?std::clamp(distance/reference,0.,maxAmp):1.,9.);
        state.walk=approach(state.walk,grounded&&moving?detail::fraction(speed/(.11*use)):0.,9.);
        state.sprint=approach(state.sprint,sprinting?1.:0.,8.);
        if (moving) {
            double denom=std::abs(s.forward)+std::abs(s.right);
            std::array<double,4> goals{std::max(0.,s.forward)/denom,std::max(0.,-s.forward)/denom,
                                       std::max(0.,-s.right)/denom,std::max(0.,s.right)/denom};
            for (size_t i=0;i<4;++i) weights[i]=first?goals[i]:approach(weights[i],goals[i],8.);
        }
        idleTime+=dt;
        auto idle=r.clip("idle");
        Pose base=frame(idle,idleTime);
        state.locomotion=name(idle);
        state.motion=!grounded ? Motion::Jumping : sprinting ? Motion::Sprinting :
                     moving ? Motion::Walking : Motion::Standing;
        double accumulated=0., best=-1.;
        Pose gait;
        double phase=crawl?crawlPhase:state.phase;
        constexpr char const* keys[]={"forward","backward","left","right"};
        if (crawl || state.walk>.0001) for (size_t i=0;i<4;++i) {
            double w=crawl ? weights[i] : std::lerp(weights[i],i==0?1.:0.,state.sprint);
            if (w<.0001) continue;
            auto d=r.direction(crawl,keys[i]);
            auto clip=r.lookup(d,"clip");
            if (!clip) continue;
            bool reverse=d->value("reverse",false);
            Pose part=frame(clip,phase*length(*clip),reverse);
            if (auto extra=r.lookup(d,"add")) add(part,frame(extra,phase*length(*extra),reverse));
            accumulated+=w;
            gait=mix(gait,part,w/accumulated);
            if (w>best && (crawl || moving)) { best=w; state.locomotion=name(clip); }
        }
        if (crawl && accumulated>0.) base=gait;
        else if (accumulated>0.) {
            // gaitAmplitude may exceed one. Linear movement offsets can reach
            // 120 percent while scale retains its neutral value of one.
            for (size_t i=0;i<slots;++i) if (gait.authored[i])
                for (size_t j=0;j<3;++j) {
                    auto neutralValue=i%3==2?1.:0.;
                    gait.value[i][j]=std::lerp(neutralValue,gait.value[i][j],state.amplitude);
                }
            if (state.sprint>.0001) add(gait,frame(r.clip("walking","sprint_overlay"),0.),state.sprint);
            base=mix(base,gait,state.walk);
        }
        if (!grounded || crouching) run=nullptr;
        else if (sprinting!=running && !first) {
            run=nullptr;
            if (!sprinting) run=r.clip("run_stop",moving?"to_walk":"to_idle");
            else if (startAllowed) {
                // The next foot changes only when a run entry actually starts.
                run=resolve(r.b,"run_start",nextRunRight?Hand::Right:Hand::Left);
                if (!run) run=resolve(r.b,"run_start",nextRunRight?Hand::Left:Hand::Right);
                if (run) nextRunRight=!nextRunRight;
            }
            runTime=0.;
        }
        running=sprinting;
        if (run) {
            runTime+=dt;
            double end=length(*run);
            if (runTime>=end) run=nullptr;
            else {
                state.transition=name(run);
                add(base,frame(run,runTime),smooth(std::min(runTime,end-runTime)/.12));
            }
        }
        state.crouch=std::clamp(state.crouch+(crouching?.4:-.2),0.,1.);
        if (state.crouch>0.) {
            if (crouching) crouchTime+=dt*r.number("crouch","timer_scale",1.);
            auto c=r.clip("crouch","enter");
            if (c && !moving && crouching) state.locomotion=name(c);
            add(base,frame(c,crouchTime),state.crouch);
        } else crouchTime=0.;
        return base;
    }
};

struct Glide {
    struct LayerClock {
        Clip const* clip{};
        double time{},blend{};
        void tick(Clip const* active) {
            if (active && active!=clip) {clip=active;time=0.;}
            blend=std::clamp(blend+dt*(active?8.:-6.),0.,1.);
            if (blend<=0.) { clip=nullptr;time=0.; }
            if (clip) time=std::min(length(*clip),time+dt);
        }
        double weight() const {return smoother(blend);}
        Pose pose() const {return frame(clip,time);}
    };
    LayerClock rotate,hold,use;
    double speed{},bank{},lastYaw{};
    bool yawKnown{};

    void tick(Rules const& r,Sample const& s,bool flying,double horizontal) {
        if (!flying && !yawKnown && speed==0. && bank==0. && !rotate.clip && !hold.clip && !use.clip) return;
        double target{};
        if (flying) {
            auto threshold=std::max(.05,r.number("elytra","high_speed_threshold",.9));
            target=std::clamp((horizontal-.8*threshold)/(.4*threshold),0.,1.);
            double delta=yawKnown?s.yaw-lastYaw:0.;
            delta-=360.*std::floor((delta+180.)/360.);
            auto limit=std::max(0.,r.number("elytra","bank_degrees",30.));
            auto sensitivity=std::max(0.,r.number("elytra","bank_sensitivity",5.));
            bank=approach(bank,std::clamp(-delta*sensitivity,-limit,limit),
                          std::max(.1,r.number("elytra","bank_response",5.)));
            lastYaw=s.yaw;
        } else {
            bank=approach(bank,0.,5.);
            if (std::abs(bank)<1e-6) bank=0.;
        }
        yawKnown=flying;
        speed=approach(speed,target,4.5);
        if (!flying && speed<1e-6) speed=0.;
        rotate.tick(flying?r.clip("elytra","rotate"):nullptr);
        hold.tick(flying && s.mainRocket?r.clip("elytra","firework_hold"):nullptr);
        if (flying && s.instant.group=="FIREWORK") {
            use={};
            use.clip=r.clip("elytra","firework_use");
        }
        use.tick(flying && use.clip && use.time<length(*use.clip)?use.clip:nullptr);
    }

    void apply(Pose& p) const {
        if (rotate.clip) add(p,rotate.pose(),rotate.weight());
        auto a=hold.weight(),b=use.weight();
        if (std::max(a,b)>.0001) {
            auto rocket=a>.0001?hold.pose():use.pose();
            if (a>.0001 && b>.0001) rocket=mix(rocket,use.pose(),b);
            auto result=mix(p,rocket,std::max(a,b));
            // A boost owns both arms and the main socket. The rest stays on the flight loop.
            for (auto bone:{Bone::RightArm,Bone::LeftArm,Bone::RightItem})
                for (auto c:{Component::Position,Component::Rotation,Component::Scale}) {
                    auto i=slot(bone,c);
                    if (p.authored[i] || result.authored[i]) p.set(i,result.value[i]);
                }
        }
        if (bank!=0.) {
            auto root=p.get(Bone::Root,Component::Rotation);
            root[2]+=bank;
            p.set(slot(Bone::Root,Component::Rotation),root);
        }
    }
};

struct MotionDriver {
    enum class Mode { Ground, Air, Climb, Crawl, Swim, Fly, Glide, Sit, Ride };
    Mode mode{Mode::Ground};
    Ground ground;
    dive::Entry entry;
    Clip const* jump{};
    Clip const* land{};
    Glide glide;
    double time{}, jumpTime{}, landTime{}, climbTime{}, deepest{}, fastest{};
    bool foot{};
    Carry carry;
    Pose displayed;
    static Mode choose(Sample const& s) {
        if (s.riding.ends_with("nautilus")) return Mode::Ride;
        if (s.riding.ends_with("boat") || s.riding.ends_with("raft") || s.riding.ends_with("minecart"))
            return Mode::Sit;
        if (s.gliding) return Mode::Glide;
        if (s.flying) return Mode::Fly;
        if (s.climbing) return Mode::Climb;
        if (s.swimming) return Mode::Swim;
        if (s.crawling) return Mode::Crawl;
        return s.grounded?Mode::Ground:Mode::Air;
    }
    Pose tick(Rules const& r,Sample const& s,ControllerState& state,bool first) {
        auto old=mode;
        auto prior=entry.variant;
        bool wasLoop=entry.looping;
        auto loop=prior==dive::Variant::None?nullptr:r.clip("water_dive",entry.loop());
        entry.advance(s,r,dt,loop?length(*loop):0.);
        mode=choose(s);
        if (entry.swimming || entry.looping) mode=Mode::Swim;
        if (mode!=old) {
            time=0.;
            if (!first) carry.capture(displayed);
            if (mode!=Mode::Ground) land=nullptr;
            if (mode==Mode::Climb) climbTime=0.;
            if (mode==Mode::Swim) state.swimTime=0.;
        }
        time+=dt;
        state.transition={};
        auto p=ground.tick(r,s,state,mode==Mode::Ground,mode==Mode::Crawl,first,
                           old==Mode::Ground && !jump && !land);
        double horizontal=std::hypot(s.forward,s.right);
        double speed=std::hypot(horizontal,s.vertical);
        glide.tick(r,s,mode==Mode::Glide,horizontal);
        if (mode==Mode::Glide && s.instant.group=="FIREWORK" && !first) carry.capture(displayed);
        auto use=[&](Clip const* c,double t) {
            if (!c) return;
            p=frame(c,t);
            state.locomotion=name(c);
        };
        if (!first && (prior!=entry.variant || wasLoop!=entry.looping)) {
            double seconds=entry.looping?r.number("water_dive","entry_blend_seconds",.45):
                           entry.swimming?r.number("water_dive","swim_blend_seconds",.6):1./6.;
            carry.capture(displayed,1./std::clamp(seconds,.05,5.));
        }
        if (entry.variant!=dive::Variant::None) {
            auto air=r.clip("water_dive",entry.air());
            auto effect=r.clip("water_dive",entry.loop());
            if (air) {
                if (entry.looping || entry.variant!=dive::Variant::Dive) jump=nullptr;
                double t=entry.looping?entry.loopTime:entry.airTime;
                double weight=smoother(t*8.);
                if (entry.looping) {
                    p=mix(p,frame(air,length(*air)),weight);
                    state.locomotion=name(effect);
                } else {
                    if (jump) {
                        jumpTime+=dt;
                        if (jumpTime<length(*jump)) p=mix(p,frame(jump,jumpTime),.15);
                        else jump=nullptr;
                    }
                    add(p,frame(air,entry.clipTime),weight);
                    state.locomotion=name(air);
                }
                add(p,frame(effect,t),weight);
                state.transition=name(effect);
                land=nullptr;deepest=fastest=state.fall=state.landing=state.descent=0.;
                displayed=carry.apply(p,dt);
                return displayed;
            }
        }
        if (mode==Mode::Air) {
            if (!first && old==Mode::Ground && s.vertical>.01) {
                foot=!foot;
                auto type=s.sprint?"running":horizontal>.0125?"moving":"idle";
                jump=r.jump(type,foot?"right":"left");
                jumpTime=0.;
            }
            deepest=std::max(deepest,s.fallDistance);
            fastest=std::max(fastest,-s.vertical);
            state.descent=std::max(deepest,s.vertical<0.?s.projectedFall:0.);
            bool dry=!s.dive.inWater && !s.dive.inLava && !s.underwater;
            bool falling=dry && (state.fall>0. || (s.vertical<-.05 &&
                state.descent>std::max(5.,r.number("falling","trigger_distance",5.))));
            if (!dry) state.fall=0.;
            if (falling) {
                jump=nullptr;
                bool free=state.descent>=r.number("falling","free_fall_distance",7.) ||
                          -s.vertical>=r.number("falling","free_fall_velocity",.72);
                bool effect=state.descent>=r.number("falling","effect_distance",13.) ||
                            -s.vertical>=r.number("falling","effect_velocity",1.05);
                auto c=r.clip("falling",free?"free_fall":"normal");
                if (c) {
                    state.fall=approach(state.fall,1.,r.number("falling","blend_in_response",1.2));
                    auto target=frame(c,time);
                    if (effect) add(target,frame(r.clip("falling","effect"),time));
                    p=mix(p,target,state.fall);
                    state.locomotion=name(c);
                    if (effect) state.transition=name(r.clip("falling","effect"));
                }
            } else if (jump) {
                jumpTime+=dt;
                if (jumpTime<length(*jump)) use(jump,jumpTime);
                else jump=nullptr;
            }
        } else {
            if (mode==Mode::Ground && old==Mode::Air && !first) {
                bool early=jump && jumpTime<r.number("jump","landing_before_seconds",.7) &&
                           jump==r.jump("idle",foot?"right":"left");
                land=early?r.jump("idle","landing"):r.clip("landing",deepest>=5.?"heavy":deepest>=3.?"medium":"light");
                landTime=0.;
                state.landing=early?1.:detail::fraction(std::max(
                    deepest/std::max(.01,r.number("landing","full_strength_distance",5.)),fastest/.8));
            }
            jump=nullptr; deepest=fastest=state.descent=state.fall=0.;
            if (mode==Mode::Swim) {
                auto c=r.clip("swimming",!s.underwater?"surface":std::abs(s.vertical)>horizontal?"vertical":"underwater");
                double scale=std::clamp(speed/.2,.45,1.);
                if (s.sprint) scale*=std::clamp(r.number("swimming","sprint_playback_multiplier",1.),1.,1.25);
                state.swimTime+=dt*scale;
                use(c,state.swimTime);
            } else if (mode==Mode::Fly || mode==Mode::Sit) {
                auto group=mode==Mode::Fly?"creative_fly":"sitting_state";
                use(r.clip(group,"pose"),time);
                add(p,frame(r.clip(group,"idle"),time));
            } else if (mode==Mode::Ride) {
                bool moving=speed>r.number("passenger_state","speed_threshold",.12);
                use(r.clip("passenger_state",moving?"moving":"idle"),time);
            } else if (mode==Mode::Glide) {
                auto intense=r.clip("elytra","high_speed");
                use(r.clip("elytra","normal"),time);
                if (intense) {
                    p=mix(p,frame(intense,time),smoother(glide.speed));
                    if (glide.speed>.5) state.locomotion=name(intense);
                }
                glide.apply(p);
            } else if (mode==Mode::Climb) {
                auto c=r.clip("climbing");
                climbTime=unit(climbTime+s.vertical*r.number("climbing","timer_scale",1.)*dt);
                if (c) use(c,climbTime*length(*c));
            }
            if (land) {
                landTime+=dt;
                if (landTime>=length(*land)) land=nullptr;
                else {
                    state.transition=name(land);
                    if (land==r.jump("idle","landing")) p=mix(p,frame(land,landTime),smooth((length(*land)-landTime)/.15));
                    else add(p,frame(land,landTime),state.landing);
                }
            }
            if (!land) state.landing=0.;
        }
        displayed=carry.apply(p,dt);
        return displayed;
    }
};
} // namespace movement
} // namespace punchy_moves
