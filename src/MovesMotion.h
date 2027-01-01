#pragma once
#include "MovesSample.h"
#include <limits>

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
    bool vehicle(char const* group,std::string_view id) const {
        auto d=detail::find(defaults,group);
        auto ids=d?detail::find(*d,"entities"):nullptr;
        if (!ids || !ids->is_array()) return false;
        for (auto const& e:*ids) if (e.is_string()) {
            std::string_view pattern=e.get_ref<std::string const&>();
            if (pattern==id) return true;
            auto star=pattern.find('*');
            if (star!=pattern.npos && id.size()+1>=pattern.size() &&
                id.starts_with(pattern.substr(0,star)) && id.ends_with(pattern.substr(star+1))) return true;
        }
        return false;
    }
    Document const* direction(bool crawl,char const* key) const {
        auto d=detail::find(defaults,crawl?"crawling":"walking");
        auto directions=d ? detail::find(*d,"directions") : nullptr;
        return directions ? detail::find(*directions,key) : nullptr;
    }
};

// Interpolate the three angles before applying them. Interpolating the
// compensated positions instead moves the feet in an arc between ticks.
struct LeanFrame {
    struct Angles { float turn{},pitch{},roll{},fall{}; } before,after;
    bool visible{};
    Angles at(float alpha) const {
        auto f=[&](float a,float b) { return a+(b-a)*std::clamp(alpha,0.f,1.f); };
        return {visible?f(before.turn,after.turn):0.f,f(before.pitch,after.pitch),
                f(before.roll,after.roll),f(before.fall,after.fall)};
    }
    void apply(Pose& p,float alpha) const {
        if (p.authored.none()) return;
        auto a=at(alpha);
        float roll=std::clamp(a.turn+a.roll,-14.f,14.f),pitch=a.pitch+a.fall;
        if (std::abs(roll)<.001f && std::abs(pitch)<.001f) return;
        auto i=slot(Bone::Root,Component::Position);
        auto old=rotation::quat(p.value[i+1]);
        auto next=rotation::multiply(rotation::quat({pitch,0.,roll}),old);
        Vector foot{0.,24.*p.value[i+2][1],0.};
        auto start=rotation::transform(old,foot),end=rotation::transform(next,foot);
        auto pos=p.value[i];
        for (size_t j=0;j<3;++j) pos[j]+=(start[j]-end[j])*(j==1?-1.:1.);
        p.set(i,pos);
        p.set(i+1,rotation::angles(next));
    }
};

struct Lean {
    LeanFrame frame;
    float yaw{},travelX{},travelZ{},impulse{};
    bool initialized{},holding{},tracking{},applied{};
    int slow{};
    static float ease(float old,float goal,float ratio) {
        float v=old+(goal-old)*ratio;
        return std::abs(v)<.001f?0.f:v;
    }
    // Controller advances exactly once per simulation tick, resetting on
    // actor changes, seeks or bundle swaps. Nothing here runs per draw.
    void advance(float view,float body,double x,double z,float forward,float left,
                 bool ground,bool jump,bool air,bool onset,bool freeFall) {
        if (!std::isfinite(view) || !std::isfinite(body)) { *this={};return; }
        frame.before=frame.after;
        auto& v=frame.after;
        auto speed=std::hypot(x,z);
        float radians=body*(std::numbers::pi_v<float>/180.f);
        // Arm once at the start of a long drop or when creative flight
        // ends. A normal jump, water entry or a backward drop adds no pitch.
        if (!freeFall) { impulse=0.f;applied=false; }
        else if (onset && !applied) {
            float along=float(z*std::cos(double(radians))-x*std::sin(double(radians)));
            impulse=-10.f*std::clamp((along-.16f)/.24f,0.f,1.f);
            applied=impulse<0.f;
        }
        v.fall+=(impulse-v.fall)*.45f;
        impulse*=.78f;
        if (!initialized) { yaw=view;initialized=true;return; }
        float delta=std::remainder(view-yaw,360.f);
        yaw=view;
        holding=air && (holding || (jump && frame.visible));
        frame.visible=ground || holding;
        if (!holding) {
            auto turn=std::abs(delta)<=60.f?-delta*1.4f*forward:0.f;
            auto scale=std::clamp((float(speed)-.01f)/.205f,0.f,1.25f);
            float goal=ground?std::clamp((turn+left*6.f)*scale,-14.f,14.f):0.f;
            v.turn=ease(v.turn,goal,goal==0.f?.3f:.38f);
        }
        if (!ground) {
            tracking=false;
            slow=0;
            frame.before.pitch=frame.before.roll=v.pitch=v.roll=0.f;
            return;
        }
        float pitch{},roll{};
        if (speed>=.04f) {
            auto dx=float(x/speed),dz=float(z/speed);
            if (tracking) {
                float ax=dx-travelX,az=dz-travelZ;
                // Java's direction filter rounds yaw to a 65536-entry circle.
                constexpr double step=std::numbers::pi/32768.;
                double angle=std::round(double(radians)/step)*step;
                float sn=float(std::sin(angle)),cs=float(std::cos(angle));
                auto scale=std::clamp(float(speed)/.215f,0.f,1.f);
                roll=std::clamp(-(ax*cs+az*sn)*5.f*scale,-3.f,3.f);
                pitch=std::clamp(-(-ax*sn+az*cs)*5.f*scale,-3.f,3.f);
            } else { travelX=dx;travelZ=dz;tracking=true; }
            travelX+=(dx-travelX)*.45f;
            travelZ+=(dz-travelZ)*.45f;
            slow=0;
        } else if (slow<4 && ++slow>3) tracking=false;
        v.pitch=ease(v.pitch,pitch,.4f);
        v.roll=ease(v.roll,roll,.4f);
    }

    void tick(Sample const& s,bool grounded,bool jump,bool airborne,bool falling,bool onset) {
        auto a=s.yaw*(std::numbers::pi/180.);
        auto x=-s.forward*std::sin(a)-s.right*std::cos(a);
        auto z=s.forward*std::cos(a)-s.right*std::sin(a);
        bool input=s.hasAxes && (std::abs(s.inputForward)>=.01 || std::abs(s.inputRight)>=.01);
        double f=s.inputForward,l=-s.inputRight;
        if (!input) {
            double body=s.bodyYaw*(std::numbers::pi/180.);
            f=z*std::cos(body)-x*std::sin(body);
            l=x*std::cos(body)+z*std::sin(body);
        }
        bool moving=input || std::hypot(x,z)>.0125;
        bool longitudinal=input?std::abs(f)>=.01:std::abs(f)>=std::abs(l);
        bool eligible=!s.crouch && !s.wading && !s.fence && !falling;
        advance(float(s.yaw),s.bodyYaw,x,z,
                moving && longitudinal?(f<0.?-1.f:1.f):0.f,
                moving && !longitudinal?(l<0.?-1.f:1.f):0.f,
                eligible && grounded,jump,eligible && airborne,onset,
                airborne && !s.underwater && !s.dive.inWater && !s.dive.inLava);
    }
};

inline float wrapDegrees(float degrees) {
    auto r=std::fmod(degrees,360.f);
    return r>=180.f?r-360.f:r< -180.f?r+360.f:r;
}

// A render snapshot owns no actor or bundle pointers. Only the current
// passenger rule may tilt the rider. A mount swap starts neutral.
struct RideFrame {
    struct Tilt { float pitch{},bank{}; } before,after;
    std::uint64_t actor{};
    Tilt at(float alpha) const {
        auto f=[&](float a,float b) { return a+(b-a)*std::clamp(alpha,0.f,1.f); };
        return {f(before.pitch,after.pitch),f(before.bank,after.bank)};
    }
    void apply(Pose& p,float alpha) const {
        if (!actor || p.authored.none()) return;
        auto a=at(alpha);
        if (std::abs(a.pitch)<=.001f) a.pitch=0.f;
        if (std::abs(a.bank)<=.001f) a.bank=0.f;
        if (a.pitch==0.f && a.bank==0.f) return;
        // The renderer banks around the seat before the (-1,-1,1)
        // model scale and -1.501 block avatar translation.
        auto tilt=rotation::multiply(rotation::quat({-a.pitch,0.,0.}),rotation::quat({0.,0.,a.bank}));
        auto i=slot(Bone::Root,Component::Position);
        auto v=p.value[i];
        constexpr double pivot=1.501*16.;
        auto pos=rotation::transform(tilt,{v[0],-v[1]-pivot,v[2]});
        p.set(i,{pos[0],-pos[1]-pivot,pos[2]});
        p.set(i+1,rotation::angles(rotation::multiply(tilt,rotation::quat(p.value[i+1]))));
    }
};

struct Passenger {
    RideFrame frame;
    float lastYaw{},turnRate{},offset{};
    int tick{};
    void update(Rules const& r,Sample const& s,float threshold) {
        auto group=detail::find(r.defaults,"passenger_state");
        auto dynamics=group?detail::find(*group,"dynamics"):nullptr;
        if (!dynamics) { *this={}; return; }
        auto setting=[&](char const* k,float def) {
            return float(detail::setting(*dynamics,k,def));
        };
        bool same=frame.actor && frame.actor==s.vehicleActor;
        if (same && tick==s.tick) return;
        if (!same) *this={};
        tick=s.tick;
        offset=setting("rider_vertical_offset",0.f);
        if (!s.vehicleActor) return;
        frame.actor=s.vehicleActor;
        frame.before=frame.after;
        auto gain=[](float lo,float hi,float v) {
            float t=std::clamp((v-lo)/(hi-lo),0.f,1.f);
            return t*t*(3.f-2.f*t);
        };
        float lo=std::max(.02f,.65f*threshold);
        float forward=gain(lo,std::max(lo+.001f,threshold),s.vehicleHorizontal);
        float vertical=gain(.015f,std::max(.04f,.5f*threshold),std::abs(s.vehicleVertical));
        float degrees=std::max(0.f,setting("vertical_tilt_degrees",0.f));
        float pitch=-s.vehicleVertical*std::max(0.f,setting("vertical_sensitivity",4.f))*degrees;
        float dy=wrapDegrees(s.vehicleYaw-lastYaw);
        float turn=same && forward>0.f && std::abs(dy)>=.2f?dy*forward:0.f;
        turnRate+=(turn==0.f?.45f:.28f)*(turn-turnRate);
        if (std::abs(turnRate)<.05f) turnRate=0.f;
        lastYaw=s.vehicleYaw;
        float bank=std::max(0.f,setting("bank_degrees",0.f));
        float target=-turnRate*std::max(0.f,setting("bank_sensitivity",1.f));
        float response=std::max(.1f,setting("response",5.f));
        float factor=1.f-float(std::exp(double(-response/20.f)));
        auto& a=frame.after;
        a.pitch+=factor*(std::clamp(pitch,-degrees,degrees)*vertical-a.pitch);
        a.bank+=factor*(std::clamp(target,-bank,bank)-a.bank);
    }
};


// Minecart grip belongs to the seated pose. The rim is a rotated
// rectangle. A hand follows the first intersection on its own side.
struct CartGrip {
    float previousYaw{},yaw{},before{},weight{};
    unsigned hands{3u},previousHands{3u};
    void tick(Sample const& s,bool seated) {
        if (!seated || !std::isfinite(s.vehicleYaw) || !std::isfinite(s.bodyYaw)) { *this={};return; }
        bool cart=s.riding.ends_with("minecart");
        float next=cart?wrapDegrees(s.vehicleYaw-s.bodyYaw):yaw;
        previousYaw=weight>0.f?yaw:next;
        yaw=next;
        before=weight;
        weight=std::clamp(weight+(cart?.2f:-.2f),0.f,1.f);
        previousHands=before>0.f?hands:3u;
        hands=3u;
    }
    void protect(Pose const& base,Pose const& overlaid) {
        if (before==0.f && weight==0.f) return;
        for (bool right:{true,false}) {
            auto i=slot(right?Bone::RightArm:Bone::LeftArm,Component::Rotation);
            auto a=rotation::quat(base.value[i]),b=rotation::quat(overlaid.value[i]);
            if (std::abs(rotation::dot(a,b))<.99999999) hands&=~(right?1u:2u);
        }
    }
    static Vector rim(float degrees,bool right) {
        double theta=double(degrees)*std::numbers::pi/180.;
        float c=float(std::cos(theta)),s=float(std::sin(theta));
        constexpr float a=9.6f,b=7.4666667f,z=-6.f;
        struct Point { float x,z; };
        Point corners[]={{c*a+s*b,-s*a+c*b},{c*a-s*b,-s*a-c*b},
                         {-c*a-s*b,s*a-c*b},{-c*a+s*b,s*a+c*b}};
        float side=right?-1.f:1.f;
        float distance=std::numeric_limits<float>::infinity();
        for (int i=0;i<4;++i) {
            auto p=corners[i],q=corners[(i+1)%4];
            if (std::abs(q.z-p.z)<1.e-6f) continue;
            float t=(z-p.z)/(q.z-p.z);
            float d=side*(p.x+t*(q.x-p.x));
            if (t>=0.f && t<=1.f && d>0.f) distance=std::min(distance,d);
        }
        return {side*(std::isfinite(distance)?distance:b),16.f*(1.501f-1.1f/.9375f),z};
    }
    static Vector aim(Vector shoulder,Vector target) {
        for (unsigned i=0;i<3;++i) target[i]-=shoulder[i];
        double n=std::hypot(target[0],target[1],target[2]);
        if (n<.0001) return {};
        if (target[1]+n<1.e-10) return {180.,0.,0.};
        return rotation::angles(rotation::normalize({n+target[1],target[2],0.,-target[0]}));
    }
    void apply(Pose& p,float alpha) const {
        if ((before==0.f && weight==0.f) || p.authored.none()) return;
        float partial=std::clamp(alpha,0.f,1.f);
        float w=before+(weight-before)*partial;
        double amount=smoother(w);
        p.cartGrip=amount;
        auto i=slot(Bone::Root,Component::Position);
        auto seat=p.value[i];
        seat[2]+=3.*amount;
        p.set(i,seat);
        float step=wrapDegrees(yaw-previousYaw);
        // The rim repeats every half-turn. Avoid flipping through 180
        // degrees when the cart reverses or rounds a track corner.
        if (step>90.f) step-=180.f;
        if (step< -90.f) step+=180.f;
        float angle=previousYaw+step*partial;
        for (bool right:{true,false}) {
            auto leg=slot(right?Bone::RightLeg:Bone::LeftLeg,Component::Rotation);
            if (w>.0001f)
                p.set(leg,rotation::mix(p.value[leg],{-120.,right?12.:-12.,0.},amount));
            unsigned bit=right?1u:2u;
            double available=std::lerp(double((previousHands&bit)!=0),double((hands&bit)!=0),smoother(partial));
            if (amount<=.0001 || available<=0.) continue;
            auto arm=slot(right?Bone::RightArm:Bone::LeftArm,Component::Position);
            auto pos=p.value[arm];
            Vector origin{(right?-5.:5.)+pos[0]+seat[0],2.-pos[1]-seat[1],pos[2]+seat[2]};
            auto grip=aim(origin,rim(angle,right));
            p.set(arm+1,rotation::mix(p.value[arm+1],grip,amount*available));
        }
    }
};


template<class Score>
float matchPhase(float phase,Score&& score) {
    float best=phase;
    double error=score(phase);
    if (!std::isfinite(error)) return phase;
    auto test=[&](float t) {
        auto candidate=t-std::floor(t);
        auto cost=score(candidate);
        if (std::isfinite(cost) && cost<error-.0001) {
            best=candidate;
            error=cost;
        }
    };
    for (int i=1;i<64;++i) test(phase+float(i)/64.f);
    auto coarse=best;
    for (int i=-8;i<=8;++i) test(coarse+float(i)/512.f);
    return best;
}

struct Contact {
    Clip const* jump{};
    double before{},now{};
    Pose const* previous{};
};

// Resolve each direction once per tick. A running landing checks 81 phases
// without rebuilding the pack mappings or touching the actor.
struct Gait {
    struct Layer { Clip const* clip{}; double strength{}; bool reverse{}; };
    std::array<Layer,9> parts{};
    size_t count{};
    Pose rest;
    static void accumulate(Pose& p,Pose const& src,double weight) {
        if (!(weight>0.)) return;
        p.authored|=src.authored;
        for (size_t i=0;i<slots;++i) if (src.authored[i]) {
            for (size_t j=0;j<3;++j) {
                auto delta=src.value[i][j];
                if (i%3==2) delta-=1.;
                if (i%3==1) delta=wrapDegrees(float(delta));
                p.value[i][j]+=weight*delta;
            }
        }
    }
    void layer(Clip const* clip,double weight,bool reverse=false) {
        if (clip && weight>.0001) parts[count++]={clip,weight,reverse};
    }
    Pose at(double phase) const {
        auto p=rest;
        for (size_t i=0;i<count;++i) {
            auto const& part=parts[i];
            accumulate(p,frame(part.clip,phase*length(*part.clip),part.reverse),part.strength);
        }
        return p;
    }
    double match(double phase,double step,Contact const& contact) const {
        if (!contact.jump || !contact.previous || !count || step<.0001) return phase;
        constexpr Bone limbs[]{Bone::RightArm,Bone::LeftArm,Bone::RightLeg,Bone::LeftLeg};
        auto once=[&](double t) {
            auto p=sample(*contact.jump,t,false,false,true);
            modelSpace(p,false);
            return p;
        };
        auto now=once(contact.now),then=once(contact.before);
        float change[2]{};
        bool velocity=false;
        for (size_t i=0;i<2;++i) {
            auto k=slot(limbs[i],Component::Rotation);
            change[i]=wrapDegrees(float(now.value[k][0])-float(then.value[k][0]));
            velocity|=std::abs(change[i])>.25f;
        }
        float interval=std::min(.15f,float(step));
        return matchPhase(float(phase),[&](float candidate) {
            auto pose=at(candidate);
            auto next=velocity?at(unit(candidate+interval)):Pose{};
            double error{};
            for (size_t i=0;i<4;++i) {
                auto k=slot(limbs[i],Component::Rotation);
                if (!contact.previous->authored[k]) continue;
                float cost{};
                for (size_t j=0;j<3;++j) {
                    auto difference=wrapDegrees(float(pose.value[k][j])-float(contact.previous->value[k][j]));
                    cost+=difference*difference;
                }
                error+=cost*(i<2?1.f:.15f);
                if (i<2 && std::abs(change[i])>.25f) {
                    auto advance=wrapDegrees(float(next.value[k][0])-float(pose.value[k][0]));
                    if (change[i]*advance<0.f) error+=400.f+advance*advance;
                }
            }
            return error;
        });
    }
};

// Dry crawling keeps AvatarRenderer's outer X rotation and its offset.
// Java subtracts the clip's initial root pitch before that transform,
// while the Bedrock rig writes a single root from the standing neck.
inline void crawlRoot(Pose& pose,Clip const& clip) {
    auto i=slot(Bone::Root,Component::Position);
    auto angle=pose.value[i+1];
    for (auto const& track:clip.tracks) if (track.bone=="root" && track.channel=="rotation") {
        angle[0]-=sample(track,0.)[0];
        break;
    }
    auto outer=rotation::quat({90.,0.,0.});
    auto p=pose.value[i];
    // Rotate the Java 1.0 down, 0.3 forward player offset and the
    // renderer's -1.501 block model origin, in model pixels.
    pose.set(i,{p[0],p[2]+.3*16.-24.,(1.-1.501)*16.-p[1]});
    pose.set(i+1,rotation::angles(rotation::multiply(outer,rotation::quat(angle))));
}


struct Ground {
    double crawlPhase{}, idleTime{}, crouchTime{}, useScale{1.};
    std::array<double,4> weights{1.,0.,0.,0.};
    Clip const* run{};
    double runTime{};
    bool running{},nextRunRight{true},wasCrawling{};

    Pose tick(Rules const& r,Sample const& s,ControllerState& state,bool grounded,bool crawl,bool first,
              bool startAllowed,bool airborne,Contact match) {
        double speed=std::hypot(s.forward,s.right);
        bool crouching=grounded && s.crouch;
        double forward=s.forward,right=s.right;
        bool commanded=s.hasAxes && (std::abs(s.inputForward)>=.01 || std::abs(s.inputRight)>=.01);
        if (commanded) {
            forward=s.inputForward;
            right=s.inputRight;
        }
        // Java prefers forward/back over a simultaneous strafe, then the
        // dominant displacement axis if there is no directional input.
        bool longitudinal=commanded?std::abs(forward)>=.01:std::abs(forward)>=std::abs(right);
        size_t direction=longitudinal?(forward<0.?1u:0u):(right<0.?2u:3u);
        double magnitude=commanded?s.directionMagnitude:speed;
        bool strideActive=grounded || airborne;
        bool sprinting=strideActive && !crouching && !s.wading && s.sprint && direction==0 && (speed>.0125 || magnitude>.05);
        double minimum=std::max(0.,r.number("walking","minimum_displacement",.0005));
        double maximum=std::max(minimum,r.number("walking","maximum_displacement",.35));
        double distance=speed<minimum || speed>8. ? 0. : std::min(maximum,speed);
        bool moving=speed>.0125 || magnitude>.05;
        double use=s.usingItem ? std::clamp(s.useSpeed,.1,1.) : 1.;
        useScale=approach(useScale,use,9.);
        double stride=std::max(.05,r.number("walking",crouching?"crouch_stride_blocks_per_cycle":
                           sprinting?"sprint_stride_blocks_per_cycle":"stride_blocks_per_cycle",crouching?1.15:1.67));
        double cap=std::max(0.,r.number("walking",crouching?"crouch_max_cycles_per_second":
                         sprinting?"sprint_max_cycles_per_second":"max_cycles_per_second",
                         crouching?.75:sprinting?1.5833334:1.25));
        double step=strideActive?std::min(distance/stride,dt*cap):0.;
        state.phase=unit(state.phase+step);
        if (crawl && !wasCrawling) {
            crawlPhase=0.;
            state.crouch=crouchTime=0.;
            weights={};
            weights[magnitude>.05?direction:0]=1.;
        }
        if (crawl && moving) crawlPhase=unit(crawlPhase+dt*std::clamp(speed*10.,.35,1.45));
        wasCrawling=crawl;
        double reference=r.number("walking","amplitude_reference_speed",0.)*use;
        double maxAmp=std::max(0.,r.number("walking","max_amplitude",1.2));
        state.amplitude=approach(state.amplitude,reference>0.?std::clamp(distance/reference,0.,maxAmp):1.,9.);
        state.walk=approach(state.walk,strideActive&&moving?detail::fraction(speed/(.11*use)):0.,9.);
        state.sprint=approach(state.sprint,sprinting?1.:0.,9.);
        if ((crawl && magnitude>.05) || (strideActive && moving)) {
            for (size_t i=0;i<4;++i) {
                double goal=i==direction?1.:0.;
                weights[i]=first?goal:approach(weights[i],goal,8.);
            }
        }
        idleTime+=dt;
        auto idle=r.clip("idle");
        Pose base=frame(idle,idleTime);
        state.locomotion=name(idle);
        state.motion=!grounded ? Motion::Jumping : sprinting ? Motion::Sprinting :
                     moving ? Motion::Walking : Motion::Standing;
        constexpr char const* keys[]={"forward","backward","left","right"};
        double best=-1.;
        if (crawl) {
            double sum{};
            for (size_t i=0;i<4;++i) if (weights[i]>.0001) {
                auto d=r.direction(true,keys[i]);
                auto clip=r.lookup(d,"clip");
                if (!clip) continue;
                bool reverse=d->value("reverse",false);
                auto part=frame(clip,crawlPhase*length(*clip),reverse);
                if (auto extra=r.lookup(d,"add")) add(part,frame(extra,crawlPhase*length(*extra),reverse));
                crawlRoot(part,*clip);
                sum+=weights[i];
                base=mix(base,part,weights[i]/sum);
                if (weights[i]>best) { best=weights[i];state.locomotion=name(clip); }
            }
        } else if (state.walk>.0001) {
            Gait gait;
            Gait::accumulate(gait.rest,base,1.-state.walk);
            double sum=weights[0]+weights[1]+weights[2]+weights[3];
            auto overlay=r.clip("walking","sprint_overlay");
            if (sum>.0001) for (size_t i=0;i<4;++i) {
                double w=weights[i]/sum;
                if (overlay) w=std::lerp(w,i==0?1.:0.,state.sprint);
                w*=state.walk;
                if (w<.0001) continue;
                auto d=r.direction(false,keys[i]);
                auto clip=r.lookup(d,"clip");
                if (!clip) continue;
                bool reverse=d->value("reverse",false);
                // Only normalized stride offsets use gait amplitude. Additive
                // waist and arm channels must retain the artist's amplitude.
                gait.layer(clip,w*state.amplitude*useScale,reverse);
                gait.layer(r.lookup(d,"add"),w*useScale,reverse);
                if (w>best && moving) {best=w;state.locomotion=name(clip);}
            }
            if (best>=0.) {
                gait.layer(overlay,state.sprint*state.walk*useScale);
                if (sprinting && state.sprint>=.5 && match.jump)
                    state.phase=gait.match(state.phase,step,match);
                base=gait.at(state.phase);
            }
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
        if (rotate.clip) {
            auto layer=rotate.pose();
            // Bedrock's actor renderer already pitches the entire gliding
            // player and its elytra. Remove only the Java upright-to-flight
            // basis from the rotate track. Keep its neck pose and any roll.
            auto i=slot(Bone::Root,Component::Rotation);
            if (layer.authored[i] && rotate.clip->id=="legacy_review_elytra_rotate")
                layer.value[i][0]-=90.;
            add(p,layer,rotate.weight());
        }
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

// Apply the waterline translation at render time, after the stroke and
// transition blends. Height is measured in world blocks until this step.
struct SwimHeightFrame {
    struct State {
        double feet{},eye{},surface{Waterline::missing},amount{},edge{};
    } before,after;
    double reference{},scale{1.},depth{.12};
    static double blend(double a,double b,double t) {
        auto w=std::lerp(a,b,t);
        return w*w*(3.-2.*w);
    }
    double offset(double partial) const {
        auto t=std::clamp(partial,0.,1.);
        double weight=blend(before.amount,after.amount,t);
        if (!weight || !(scale>1.e-5)) return 0.;
        auto target=std::lerp(before.eye,after.eye,t)-.2*scale;
        if (std::isfinite(before.surface) && std::isfinite(after.surface)) {
            auto contact=std::lerp(before.surface,after.surface,t)-std::lerp(before.feet,after.feet,t)-depth*scale;
            target=std::lerp(target,contact,blend(before.edge,after.edge,t));
        }
        return (target-reference*scale)*weight;
    }
    // The shoulder camera follows the same animated torso waterline.
    // The native eye used for interaction reach stays at its real position.
    double cameraShift(double eyeY,double partial) const {
        if (!(partial>=0. && partial<=1. && scale>1.e-5 && scale<=16.)) return 0.;
        double weight=blend(before.amount,after.amount,partial);
        if (!weight) return 0.;
        double feet=std::lerp(before.feet,after.feet,partial);
        double change=(feet+(reference+.2)*scale-eyeY)*weight+offset(partial);
        return std::abs(change)<=4.*scale ? change:0.;
    }
    void apply(Pose& pose,double partial) const {
        if (!(scale>1.e-5) || !pose.authored.any()) return;
        double pixels=offset(partial)*16./(.9375*scale);
        if (!(std::abs(pixels)>1.e-6 && std::abs(pixels)<=64.)) return;
        auto v=pose.get(Bone::Root,Component::Position);
        v[1]+=pixels;
        pose.set(slot(Bone::Root,Component::Position),v);
    }
};
struct SwimHeight {
    SwimHeightFrame frame;
    bool initialized{},calibrated{},below{};

    // The controller and this scalar cache reset together on bundle swap.
    static double center(Clip const& clip) {
        double sum{};
        for (int i=0;i<64;++i) {
            auto pose=sample(clip,length(clip)*i/64.);
            Vector point{0.,.375,0.};
            for (auto bone:{Bone::Body,Bone::Root}) {
                auto const& scale=pose.get(bone,Component::Scale);
                auto const& shift=pose.get(bone,Component::Position);
                for (size_t j=0;j<3;++j) point[j]*=scale[j];
                point=rotation::transform(rotation::quat(pose.get(bone,Component::Rotation)),point);
                for (size_t j=0;j<3;++j) point[j]+=shift[j]*(j==1?-1.:1.)/16.;
            }
            sum+=(1.501-point[1])*.9375;
        }
        return sum/64.;
    }
    void tick(Rules const& rules,Sample const& s,bool stroke) {
        auto const& line=s.line;
        if (!(std::isfinite(line.feet) && std::abs(line.eye)<=8. && line.scale>1.e-5 && line.scale<=16.)) {
            *this={};
            below=stroke && s.underwater;
            return;
        }
        auto& from=frame.before;
        auto& to=frame.after;
        if (initialized && std::abs(to.feet-line.feet)>4.) {
            initialized=below=false;
            to={};
        }
        if (!initialized) {
            to.feet=line.feet;
            to.eye=line.eye;
            initialized=true;
        }
        from=to;
        to.feet=line.feet;
        frame.scale=line.scale;
        to.eye=approach(to.eye,line.eye,10.);
        // Hysteresis around the eyes prevents an alternating surface clip.
        auto over=line.level-line.feet-line.eye;
        below=stroke && (s.underwater || over>=.1 || (over>-.05 && below));
        if (stroke && !calibrated) {
            auto ref=rules.clip("swimming","surface");
            if (!ref) ref=rules.clip("swimming","underwater");
            if (!ref) ref=rules.clip("swimming","vertical");
            if (ref) {
                frame.reference=center(*ref);
                calibrated=true;
            }
        }
        auto ramp=[](double v,bool active) { return std::clamp(v+(active?.25:-.25),0.,1.); };
        to.amount=ramp(to.amount,stroke && calibrated);
        if (!stroke) return;
        to.edge=ramp(to.edge,!below);
        frame.depth=std::max(0.,rules.number("swimming","surface_body_depth",.12));
        if (std::isfinite(line.level)) {
            if (!std::isfinite(from.surface) || std::abs(from.surface-line.level)>4.)
                from.surface=line.level;
            to.surface=approach(from.surface,line.level,10.);
        }
    }
};


// SwimLayer uses the signed control direction for clip choice and measured
// velocity for playback. Keep a normalized cycle across unequal clip lengths.
struct Swim {
    Clip const* clip{};
    double time{},playback{},pitch{},blend{},entryRate{5.};
    // A 200 ms transition at 20 ticks/s can retain at most three
    // unfinished source transitions. Keep the outgoing playback rate
    // frozen while its phase continues, including on an interruption.
    struct Stroke {
        Clip const* clip{};
        double time{},rate{};
        int age{};
    };
    std::array<Stroke,4> outgoing{};
    size_t count{};
    int age{};
    static double fadeRate(Rules const& r,char const* key,double seconds) {
        auto value=r.number("water_dive",key,seconds);
        return 1./std::clamp(value>0. && std::isfinite(value)?value:seconds,.05,5.);
    }
    double weight() const { return smoother(blend); }
    void tick(Rules const& r,Sample const& s,double horizontal,double speed,bool active,bool fromDive,bool below) {
        // The remote branch of swimIntent uses signed vertical motion,
        // not the observer's input. A drift below 0.025 does not pitch.
        int vertical=s.replicated ? (s.vertical>=.025f?1:s.vertical<=-.025f?-1:0) :
                                  int(s.dive.jump)-int(s.dive.sneak);
        auto surface=r.clip("swimming","surface"), submerged=r.clip("swimming","underwater");
        auto upright=r.clip("swimming","vertical");
        bool upDown=vertical && upright;
        auto next=upDown?upright:(below && submerged?submerged:surface);
        if (!next) next=submerged?submerged:upright;
        active=active && next;
        if (active && next!=clip) {
            if (clip) {
                outgoing[count++]={clip,time,playback,age};
                time=unit(time/length(*clip))*length(*next);
            }
            age=clip?0:4;
            clip=next;
        }
        if (fromDive) entryRate=fadeRate(r,"swim_blend_seconds",.6);
        auto before=blend;
        blend=std::clamp(blend+(active?entryRate:-5.)*dt,0.,1.);
        if (!active || blend>=1.-1.e-7) entryRate=5.;
        pitch=approach(pitch,active?-vertical*std::max(0.,r.number("swimming","vertical_tilt_degrees",30.8)):0.,5.);
        if (!active && before<=1.e-4) { *this={};return; }
        double movement=s.hasAxes?std::min(1.,std::abs(s.inputForward)+std::abs(s.inputRight)):s.directionMagnitude;
        if (s.replicated) movement=std::min(1.f,float(horizontal)/.1f);
        double rate=0.;
        if (upDown) rate=std::clamp(speed/.2,.45,1.);
        else if (movement>.01 || horizontal>.015) {
            rate=std::clamp(std::max(horizontal,movement*.09)/.2,.45,1.);
            if (s.sprint || s.flightSprint) rate*=std::clamp(r.number("swimming","sprint_playback_multiplier",1.25),1.,1.25);
            bool reverse=s.replicated?s.forward<=-.01:(s.hasAxes?s.inputForward:s.forward)<-.01;
            if (reverse) rate=-rate;
        }
        playback=std::lerp(playback,rate*std::max(0.,r.number("swimming","timer_scale",1.)),.35);
        time+=dt*playback;
        age=std::min(4,age+1);
        if (age==4) count=0;
        size_t first=0;
        for (size_t i=0;i<count;++i) {
            auto& o=outgoing[i];
            o.time+=dt*o.rate;
            o.age=std::min(4,o.age+1);
            if (o.age==4) first=i;
        }
        if (first>0) {
            count-=first;
            for (size_t i=0;i<count;++i) outgoing[i]=outgoing[i+first];
        }
    }
    Pose stroke() const {
        if (!clip) return {};
        auto cycle=[](Clip const* c,double t){return frame(c,unit(t/length(*c))*length(*c));};
        auto goal=cycle(clip,time);
        if (!count) return goal;
        auto prior=cycle(outgoing[0].clip,outgoing[0].time);
        for (size_t i=1;i<count;++i) {
            auto& o=outgoing[i];
            prior=mix(prior,cycle(o.clip,o.time),smooth(o.age*.25));
        }
        return mix(prior,goal,smooth(age*.25));
    }
    void apply(Pose& pose,ControllerState& state) const {
        if (!clip) return;
        state.swimTime=time;
        state.locomotion=name(clip);
        pose=mix(pose,stroke(),weight());
        if (std::abs(pitch)>.0001) {
            auto root=pose.get(Bone::Root,Component::Rotation);
            root[0]+=pitch;
            pose.set(slot(Bone::Root,Component::Rotation),root);
        }
    }
};


// Creative flight follows controls even when blocked. Coasting uses
// measured displacement when no directional command is available.
struct CreativeFlight {
    double pitch{},roll{};
    void tick(Sample const& s,bool active) {
        if (!active && std::abs(pitch)+std::abs(roll)<1.e-6) { pitch=roll=0.; return; }
        double forward{},right{};
        if (active) {
            if (s.hasAxes && std::isfinite(s.inputForward) && std::isfinite(s.inputRight)) {
                forward=std::clamp(s.inputForward,-1.,1.);
                right=std::clamp(s.inputRight,-1.,1.);
            }
            if (std::abs(forward)+std::abs(right)<.01 && std::hypot(s.forward,s.right)>.0125) {
                forward=s.forward;
                right=s.right;
            }
            double magnitude=std::hypot(forward,right);
            if (magnitude<.0001) forward=right=0.;
            else if (magnitude>1.) { forward/=magnitude; right/=magnitude; }
        }
        bool fast=s.sprint || s.crouch || s.dive.sneak || s.flightSprint;
        pitch=approach(pitch,forward*(forward<0.?14.:fast?35.:18.),5.5);
        roll=approach(roll,-right*16.,5.5);
    }
    void apply(Pose& p) const {
        auto root=p.get(Bone::Root,Component::Rotation);
        root[0]+=pitch;
        root[2]+=roll;
        p.set(slot(Bone::Root,Component::Rotation),root);
        auto head=p.get(Bone::Head,Component::Rotation);
        auto inverse=rotation::angles(rotation::inverse(rotation::quat({pitch,0.,roll})));
        for (size_t i=0;i<3;++i) head[i]+=inverse[i];
        p.set(slot(Bone::Head,Component::Rotation),head);
    }
};

// Match an airborne pose to the first frame of its family-specific contact.
// Score only bones named by the landing clip. The virtual waist contributes
// its own channel as well as the transformed torso and arms.
inline double airHold(Clip const& jump,Clip const* contact,double before) {
    if (!contact || contact->tracks.empty()) return std::numeric_limits<double>::infinity();
    Mask included;
    for (auto const& track:contact->tracks) included.set(size_t(boneId(track.bone)));
    auto snapshot=[](Clip const& clip,double seconds) {
        auto pose=sample(clip,seconds,false,false,true);
        auto i=slot(Bone::Waist,Component::Position);
        auto pos=pose.value[i],rot=pose.value[i+1];
        modelSpace(pose,clip.id=="idle");
        pose.value[i]=pos;
        pose.value[i+1]=rot;
        return pose;
    };
    auto target=snapshot(*contact,0.);
    auto limit=float(length(jump));
    if (std::isfinite(before) && before>0.) limit=std::min(limit,float(before));
    float result=limit,best=std::numeric_limits<float>::max();
    for (int step=0;step<=96;++step) {
        auto time=limit*step/96.f;
        auto pose=snapshot(jump,time);
        float score{};
        for (size_t bone=0;bone<bones;++bone) if (included[bone]) {
            for (size_t axis=0;axis<3;++axis) {
                float pos=float(pose.value[bone*3][axis])-float(target.value[bone*3][axis]);
                float rot=float(pose.value[bone*3+1][axis])-float(target.value[bone*3+1][axis]);
                score+=rot*rot+16.f*pos*pos;
            }
        }
        if (score<best-.0001f) { best=score; result=time; }
    }
    return result;
}

// The additive landing uses peak downward speed against the speed reached
// after a reference drop. Distance alone must not strengthen a slow fall.
inline double landingAmplitude(double downward,double distance) {
    if (!std::isfinite(downward) || downward<=0.) return 0.;
    if (!std::isfinite(distance) || distance<=0.) distance=5.;
    double height{},speed{};
    for (int tick=0;tick<1024 && height<distance;++tick) {
        speed=(speed+.08)*double(.98f);
        height+=speed;
    }
    return detail::fraction(downward/speed);
}
inline Clip const* landingClip(Rules const& r,double distance,double speed) {
    auto heavy=std::max(.5,r.number("landing","heavy_distance",8.));
    auto fast=std::max(.05,r.number("landing","heavy_velocity",.95));
    auto medium=std::clamp(r.number("landing","medium_distance",4.),.5,heavy);
    auto moderate=std::clamp(r.number("landing","medium_velocity",.58),.05,fast);
    Clip const* clip=nullptr;
    if (distance>=heavy || speed>=fast) clip=r.clip("landing","heavy");
    if (!clip && (distance>=medium || speed>=moderate)) clip=r.clip("landing","medium");
    if (!clip) clip=r.clip("landing","light");
    return clip?clip:r.clip("landing");
}
struct AirClock {
    double blend{},hold{};
    void advance(double& time,Clip const& clip,bool moving,bool landing) {
        auto rate=landing?(moving?8.:4.):(moving?10.:6.);
        blend=std::min(1.,blend+dt*rate);
        double limit=landing?length(clip):std::min(length(clip),hold);
        time=std::min(limit,time+dt);
    }
    double weight(Clip const& clip,double time,bool landing) const {
        double gain=smoother(blend);
        if (landing && clip.loop!=Loop::Repeat) gain*=smoother((length(clip)-time)/(5./24.));
        return gain;
    }
};


// ClimbMotion drives seconds, not a fraction of a clip. At the foot of a
// ladder a player may be pressing forward without changing height yet.
// The clock keeps its signed velocity during the four-tick exit fade.
struct Climb {
    Clip const* clip{};
    float time{},blend{},playback{};
    double weight() const { return smoother(blend); }
    Pose pose() const {
        if (!clip) return {};
        double t=time;
        if (clip->loop==Loop::Repeat) t=unit(t/length(*clip))*length(*clip);
        return frame(clip,t);
    }
    static bool verticalTimer(Rules const& r) {
        auto group=detail::find(r.defaults,"climbing");
        auto value=group?detail::find(*group,"timer_effect"):nullptr;
        if (!value || !value->is_string()) return false;
        std::string_view wanted="verticaldelta";
        for (char ch:value->get_ref<std::string const&>()) {
            if (ch=='-' || ch=='_' || ch==' ') continue;
            if (ch>='A' && ch<='Z') ch=char(ch-'A'+'a');
            if (wanted.empty() || ch!=wanted.front()) return false;
            wanted.remove_prefix(1);
        }
        return wanted.empty();
    }
    void tick(Rules const& r,Sample const& s,bool attached) {
        float previous=blend;
        if (attached) {
            if (!clip) {
                clip=r.clip("climbing","pose");
                if (!clip) clip=r.clip("climbing");
                if (!clip) clip=r.clip("climbing","idle");
                if (!clip) return;
            }
            double delta=s.vertical;
            if (s.grounded && std::abs(delta)<=.003) {
                double travel=std::hypot(s.forward,s.right);
                if (travel>8. || !std::isfinite(travel)) travel=0.;
                delta=std::max(travel,.1*detail::fraction(std::abs(s.directionMagnitude)));
            }
            bool scaled=verticalTimer(r);
            float scale=float(std::clamp(r.number("climbing","timer_scale",1.),0.,double(std::numeric_limits<float>::max())));
            playback=scaled?float(delta)*scale:1.f;
            if (std::abs(delta)<=double(.003f) || std::abs(playback)<=.003f || !std::isfinite(playback))
                playback=0.f;
            blend=std::min(1.f,blend+.35f);
        } else {
            blend=std::max(0.f,blend-.25f);
            if (previous<=1.e-4f) { *this={};return; }
        }
        time+=playback*.05f;
    }
};


struct MotionDriver {
    enum class Mode { Ground, Air, Climb, Crawl, Swim, Fly, Glide, Sit, Ride, NativeSeat };
    Mode mode{Mode::Ground};
    Ground ground;
    dive::Entry entry;
    Clip const* jump{};
    Clip const* land{};
    Clip const* contact{};
    Clip const* cachedJump{};
    Clip const* cachedContact{};
    double cachedTime{},landingMotion{},beforeJump{};
    AirClock airClock;
    bool additiveLanding{};
    Glide glide;
    CreativeFlight creative;
    Swim swim;
    SwimHeight water;
    Climb climb;
    double passengerMoving{};
    Passenger passenger;
    CartGrip cart;
    double time{}, jumpTime{}, landTime{}, deepest{}, fastest{};
    bool foot{};
    Carry carry;
    Pose displayed;
    static Mode choose(Rules const& r,Sample const& s) {
        if (!s.riding.empty()) {
            if (r.vehicle("passenger_state",s.riding)) return Mode::Ride;
            if (r.vehicle("sitting_state",s.riding)) return Mode::Sit;
            return Mode::NativeSeat;
        }
        if (s.gliding) return Mode::Glide;
        if (s.flying) return Mode::Fly;
        if (s.climbing) return Mode::Climb;
        if (s.swimming) return Mode::Swim;
        if (s.crawling) return Mode::Crawl;
        return s.grounded?Mode::Ground:Mode::Air;
    }
    Pose tick(Rules const& r,Sample const& s,ControllerState& state,bool first,Pose const* rendered=nullptr) {
        auto old=mode;
        auto prior=entry.variant;
        bool wasLoop=entry.looping;
        auto loop=prior==dive::Variant::None?nullptr:r.clip("water_dive",entry.loop());
        entry.advance(s,r,dt,loop?length(*loop):0.);
        mode=choose(r,s);
        // Entry completion allows an actual swim. A wading player or a
        // passenger must never stay in the stroke loop just from contact.
        if (entry.looping) mode=Mode::Swim;
        if (mode!=old) cart.apply(displayed,1.f);
        cart.tick(s,mode==Mode::Sit);
        if (mode!=Mode::Ride) passenger={};
        else if (passenger.frame.actor!=s.vehicleActor) passengerMoving=0.;
        if (mode!=old) {
            time=0.;
            if (!first) carry.capture(displayed);
            if (mode!=Mode::Ground) land=nullptr;
            state.swimTime=0.;
            passengerMoving=0.;
            if (mode==Mode::NativeSeat) carry={};
        }
        time+=dt;
        state.transition={};
        bool dryJump=entry.variant==dive::Variant::None && !s.swimming && !s.underwater;
        Contact match;
        if (mode==Mode::Ground && old==Mode::Air && dryJump && !first && !s.usingItem && !s.mining && !s.attack)
            match={jump,beforeJump,jumpTime,rendered?rendered:&displayed};
        auto p=ground.tick(r,s,state,mode==Mode::Ground,mode==Mode::Crawl,first,
                           old==Mode::Ground && !jump && !land,mode==Mode::Air && dryJump && !state.fall,match);
        double horizontal=std::hypot(s.forward,s.right);
        double speed=std::hypot(horizontal,s.vertical);
        bool inMotion=horizontal>.0125 || s.directionMagnitude>.05;
        bool input=s.hasAxes?std::abs(s.inputForward)+std::abs(s.inputRight)>=.01:inMotion;
        landingMotion=approach(landingMotion,input && (mode==Mode::Ground || mode==Mode::Air)?1.:0.,5.);
        bool stroke=mode==Mode::Swim && entry.variant==dive::Variant::None;
        water.tick(r,s,stroke);
        if (stroke || swim.clip) {
            if (mode==Mode::Sit || mode==Mode::Ride || mode==Mode::NativeSeat ||
                mode==Mode::Climb || mode==Mode::Fly || mode==Mode::Glide || mode==Mode::Crawl)
                swim={};
            else swim.tick(r,s,horizontal,speed,stroke,stroke && prior!=dive::Variant::None && entry.swimming,water.below);
        }
        glide.tick(r,s,mode==Mode::Glide,horizontal);
        creative.tick(s,mode==Mode::Fly);
        if (mode==Mode::NativeSeat || mode==Mode::Ride || mode==Mode::Sit) climb={};
        else climb.tick(r,s,mode==Mode::Climb);
        if (mode==Mode::Glide && s.instant.group=="FIREWORK" && !first) carry.capture(displayed);
        auto use=[&](Clip const* c,double t) {
            if (!c) return;
            p=frame(c,t);
            state.locomotion=name(c);
        };
        if (mode!=Mode::NativeSeat && !first && (prior!=entry.variant || wasLoop!=entry.looping)) {
            double rate=entry.looping?Swim::fadeRate(r,"entry_blend_seconds",.45):
                        entry.swimming && mode==Mode::Swim?Swim::fadeRate(r,"swim_blend_seconds",.6):6.;
            carry.capture(displayed,rate);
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
            if (!first && old==Mode::Ground && s.vertical>.04) {
                auto type=inMotion && s.sprint?"running":inMotion?"moving":"idle";
                auto chooseFoot=[&](char const* family) {
                    auto clip=r.jump(family,foot?"left":"right");
                    return clip?clip:r.jump(family,foot?"right":"left");
                };
                jump=chooseFoot(type);
                if (!jump && inMotion && s.sprint) {
                    type="moving";
                    jump=chooseFoot(type);
                }
                contact=jump?r.jump(type,"landing"):nullptr;
                if (!jump) {
                    jump=r.clip("jump",foot?"left":"right");
                    if (!jump) jump=r.clip("jump",foot?"right":"left");
                }
                if (!contact) contact=r.clip("jump","landing");
                if (jump) {
                    foot=!foot;
                    // The controller resets on a bundle swap. Repeated jumps in
                    // this bundle reuse their match without another pose search.
                    if (contact && (jump!=cachedJump || contact!=cachedContact)) {
                        cachedJump=jump;
                        cachedContact=contact;
                        cachedTime=airHold(*jump,contact,r.number("jump","landing_before_seconds",.7));
                    }
                    bool handoff=inMotion && s.sprint && state.sprint>=.5 && !s.usingItem && !s.attack && !s.mining;
                    airClock={handoff?1.:0.,contact?cachedTime:std::numeric_limits<double>::infinity()};
                    if (handoff) carry.capture(displayed,8.);
                    jumpTime=0.;
                }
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
                beforeJump=jumpTime;
                airClock.advance(jumpTime,*jump,inMotion,false);
                p=mix(p,frame(jump,jumpTime),airClock.weight(*jump,jumpTime,false));
                state.locomotion=name(jump);
            }
        } else {
            if (mode==Mode::Ground && old==Mode::Air && !first) {
                bool early=jump && contact && jumpTime<length(*jump) &&
                           jumpTime<r.number("jump","landing_before_seconds",.7);
                land=early?contact:landingClip(r,deepest,fastest);
                if (inMotion) carry.capture(displayed,8.);
                auto landing=detail::find(r.defaults,"landing");
                additiveLanding=early || (landing && landing->value("additive",false));
                airClock={};
                landTime=0.;
                if (additiveLanding)
                    state.landing=early?1.:landingAmplitude(fastest,r.number("landing","full_strength_distance",5.));
                else {
                    double full=r.number("landing","full_strength_distance",0.);
                    double velocity=std::max(.01,r.number("landing","full_strength_velocity",.8));
                    state.landing=full>0.?detail::fraction(std::max(deepest/full,fastest/velocity)):1.;
                }
            }
            jump=nullptr; deepest=fastest=state.descent=state.fall=0.;
            if (mode==Mode::Swim) {
                swim.apply(p,state);
            } else if (mode==Mode::Fly) {
                use(r.clip("creative_fly","pose"),time);
                add(p,frame(r.clip("creative_fly","idle"),time));
                creative.apply(p);
            } else if (mode==Mode::Sit) {
                auto seat=r.clip("sitting_state","pose");
                use(seat,time);
                if (seat) {
                    // The native vehicle already provides the seat height.
                    auto position=p.get(Bone::Root,Component::Position);
                    position[1]-=frame(seat,0.).get(Bone::Root,Component::Position)[1];
                    p.set(slot(Bone::Root,Component::Position),position);
                }
                if (s.riding.ends_with("minecart")) add(p,frame(r.clip("sitting_state","idle"),time));
            } else if (mode==Mode::Ride) {
                auto idle=r.clip("passenger_state","idle"), moving=r.clip("passenger_state","moving");
                double threshold=std::max(.001,r.number("passenger_state","speed_threshold",.12));
                double v=s.vehicleSpeed>=0.?s.vehicleSpeed:speed;
                double target=moving?smooth((v/threshold-.65)/.35):0.;
                passengerMoving=approach(passengerMoving,target,6.);
                auto weight=smoother(passengerMoving);
                passenger.update(r,s,float(threshold));
                p={};
                if (auto seat=r.clip("passenger_state","pose")) {
                    p=frame(seat,time);
                    auto origin=frame(seat,0.).get(Bone::Root,Component::Position);
                    auto pos=p.get(Bone::Root,Component::Position);
                    pos[1]-=origin[1];
                    p.set(slot(Bone::Root,Component::Position),pos);
                    state.locomotion=name(seat);
                }
                if (idle || moving) {
                    auto power=detail::fraction(r.number("passenger_state","idle_strength",1.));
                    if (idle) add(p,frame(idle,time),(1.-weight)*power);
                    if (moving) add(p,frame(moving,time),weight);
                    state.locomotion=name(!idle || weight>.5?moving:idle);
                }
                if (passenger.offset!=0.f) {
                    auto pos=p.get(Bone::Root,Component::Position);
                    pos[1]-=passenger.offset;
                    p.set(slot(Bone::Root,Component::Position),pos);
                }
            } else if (mode==Mode::NativeSeat) {
                p={};state.locomotion={};state.motion=Motion::Standing;
            } else if (mode==Mode::Glide) {
                auto intense=r.clip("elytra","high_speed");
                use(r.clip("elytra","normal"),time);
                if (intense) {
                    p=mix(p,frame(intense,time),smoother(glide.speed));
                    if (glide.speed>.5) state.locomotion=name(intense);
                }
                glide.apply(p);
            }
            if (land) {
                airClock.advance(landTime,*land,inMotion,true);
                if (landTime>=length(*land)) land=nullptr;
                else {
                    state.transition=name(land);
                    auto pose=frame(land,landTime);
                    auto weight=airClock.weight(*land,landTime,true);
                    if (additiveLanding) addOneShot(p,pose,state.landing*weight);
                    else {
                        auto target=state.landing>=1.?pose:mix({},pose,state.landing);
                        addOneShot(target,p,landingMotion);
                        p=mix(p,target,weight);
                    }
                }
            }
            if (!land) state.landing=0.;
        }
        if (climb.clip && climb.blend>1.e-4f && mode!=Mode::Fly && mode!=Mode::Glide) {
            p=mix(p,climb.pose(),climb.weight());
            if (mode==Mode::Climb) state.locomotion=name(climb.clip);
        }
        displayed=carry.apply(p,dt);
        return displayed;
    }
};
} // namespace movement
} // namespace punchy_moves
