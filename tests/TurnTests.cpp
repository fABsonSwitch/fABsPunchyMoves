#include "MovesTurn.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>

using namespace punchy_moves;
unsigned checks{};
#define CHECK(x) do { ++checks; if (!(x)) { std::cerr<<"Turn check failed at "<<__LINE__<<" "<<#x<<"\n";std::exit(1); } } while(0)

static Bundle fixture() {
    Bundle b;
    b.compat["defaults"]["animations"]["turn_in_place"]={
        {"enabled",true},{"minimum_turn_degrees",60},{"look_idle_seconds",.25},{"fade_out_seconds",.12},
        {"left","step_left"},{"right","step_right"},{"left_overlay","step_add_left"},{"right_overlay","step_add_right"}};
    for (bool left:{false,true}) {
        auto& c=b.clips[left?"step_left":"step_right"];
        c.id=left?"step_left":"step_right";
        c.duration=.6667;
        for (auto bone:{"left_leg","right_leg","left_arm","right_arm","head"}) {
            Vector v{1.,left?-10.:10.,0.};
            c.tracks.push_back({bone,"rotation",{{0.,v,v,Curve::Linear}}});
        }
        auto& a=b.clips[left?"step_add_left":"step_add_right"];
        a.id=left?"step_add_left":"step_add_right";a.duration=.5833;
        Vector v{0.,left?-3.:3.,0.};
        a.tracks.push_back({"head","rotation",{{0.,v,v,Curve::Linear}}});
    }
    return b;
}

struct Driver {
    Bundle const& b;
    turn::Steps t;
    Sample s;
    ControllerState state;
    Pose previous,current;
    explicit Driver(Bundle const& data,float yaw=0):b(data) { tick(yaw,yaw); }
    void tick(float yaw,float body=0,bool orbit=false,int gap=1) {
        s.tick+=gap;previous=current=Pose{};
        t.advance(b,s,state,body,yaw,orbit,previous,current);
    }
};
static void verify(Bundle const& b) {
    auto cfg=turn::Settings::read(b);
    CHECK(cfg.left && cfg.right && cfg.leftAdd && cfg.rightAdd);
    CHECK(cfg.threshold==60. && cfg.delay==.25 && cfg.fade==.12 && cfg.reference==45.);
    for (float sign:{-1.f,1.f}) {
        Driver d(b);
        d.tick(sign*60.f);
        CHECK(d.t.playing && d.t.current.left==(sign<0));
        CHECK(d.t.current.weight==0. && d.t.strength==1.);
        auto c=sign<0?cfg.left:cfg.right;
        auto add=sign<0?cfg.leftAdd:cfg.rightAdd;
        CHECK(c->id==(sign<0?"step_left":"step_right"));
        CHECK(add->id==(sign<0?"step_add_left":"step_add_right"));
        CHECK(length(*c)==.6667 && length(*add)==.5833);
        bool sawOverlay=false;
        for (int n=1;n<=13;++n) {
            auto prior=d.current;
            d.tick(sign*60.f);
            CHECK(d.t.playing);
            CHECK(d.previous.value==prior.value && d.previous.authored==prior.authored);
            auto t=.05*n, f=t/.6667;
            auto step=[](double x){x=std::clamp(x,0.,1.);return x*x*(3.-2.*x);};
            auto w=step(t/.08)*step((.6667-t)/.12);
            CHECK(std::abs(d.t.current.weight-w)<1.e-7);
            CHECK(std::abs(d.t.offset(1.f)-60.*sign*f*f*(3-2*f))<.0001);
            auto x=sample(*c,t,false,false,true);modelSpace(x,false);
            auto y=sample(*add,t,false,false,true);modelSpace(y,false);
            double extra=step((.6667-t)/(.6667-.5833));
            for (auto bone:{Bone::RightLeg,Bone::LeftLeg,Bone::LeftArm,Bone::RightArm,Bone::Head,Bone::Body}) {
                auto a=x.get(bone,Component::Rotation);
                auto v=y.get(bone,Component::Rotation);
                auto got=d.current.get(bone,Component::Rotation);
                for (int i=0;i<3;++i) CHECK(std::abs((a[i]+v[i]*extra)*w-got[i])<1.e-6);
                if (bone==Bone::Head && std::abs(v[1])>1.e-4) sawOverlay=true;
            }
            CHECK(!d.current.authored[slot(Bone::Root,Component::Rotation)]);
            auto one=d.current;
            d.tick(-sign*60,0,false,0);
            CHECK(one.value==d.current.value && one.authored==d.current.authored);
        }
        CHECK(sawOverlay);
        d.tick(-sign*90);
        CHECK(!d.t.playing && d.t.offset(1)==sign*60.f && !d.current.authored.any());
        d.tick(-sign*90);CHECK(d.t.playing && d.t.current.left==(sign>0));
        d.s.forward=.013;
        d.tick(0);CHECK(d.t.releasing && !d.t.playing && d.t.offset(1)*sign<60.f);
        d.tick(0);d.tick(0);CHECK(!d.t.managed && d.t.offset(1)==0.f);
    }
    {
        Driver d(b);d.tick(20);
        for (int i=0;i<4;++i) { d.tick(20); CHECK(!d.t.playing); }
        d.s.pitch=1.;d.tick(20);
        for (int i=0;i<4;++i) { d.tick(20); CHECK(!d.t.playing); }
        d.tick(20);CHECK(d.t.playing && std::abs(d.t.strength-20./45.)<1.e-6);
    }
    {
        Driver d(b,179.f);d.s.attack=true;d.tick(-179,179);
        CHECK(d.t.playing && !d.t.current.left && d.t.target==181.f);
        d.tick(-179,179);
        CHECK(d.current.authored[slot(Bone::RightLeg,Component::Rotation)]);
        CHECK(!d.current.authored[slot(Bone::Head,Component::Rotation)]);
        CHECK(!d.current.authored[slot(Bone::RightArm,Component::Rotation)]);
        d.s.attack=false;d.state.emote="step_left";d.tick(-179,179);
        CHECK(!d.current.authored.any());
        d.tick(35,30,true);CHECK(!d.t.ready && d.t.offset(1)==0.f);
        d.tick(35,30);CHECK(d.t.ready && !d.t.playing && d.t.body==30.f);
        d.tick(90,10,false,7);CHECK(!d.t.playing && d.t.body==10.f);
        d.tick(std::numeric_limits<float>::quiet_NaN());CHECK(!d.t.ready);
    }
    for (auto flag:{&Sample::foreign,&Sample::spectator,&Sample::crouch,&Sample::swimming,&Sample::climbing,
                   &Sample::flying,&Sample::gliding,&Sample::underwater,&Sample::crawling}) {
        Driver d(b);d.tick(90);d.tick(90);CHECK(d.t.playing);
        d.s.*flag=true;d.tick(90);CHECK(!d.t.ready && !d.current.authored.any());
    }
    {
        Driver d(b);d.s.directionMagnitude=.051;d.tick(90);
        CHECK(!d.t.playing);
        d.s.directionMagnitude=0.;d.s.grounded=false;d.tick(90);CHECK(!d.t.ready);
        d.s.grounded=true;d.s.riding="minecraft:boat";d.tick(90);CHECK(!d.t.ready);
        d.s.riding.clear();d.s.group="MAP";d.state.item="map_pose";d.tick(90);CHECK(!d.t.ready);
    }
}
int main() {
    auto b=fixture();verify(b);
    auto& e=b.compat["defaults"]["animations"]["turn_in_place"]["enabled"];
    e=false;CHECK(!turn::Settings::read(b).left);e=true;
    b.clips["step_left"].tracks.erase(b.clips["step_left"].tracks.begin());
    CHECK(!turn::Settings::read(b).left);
    if (std::ifstream f("animations.bundle",std::ios::binary);f) {
        std::string text;std::getline(f,text);
        verify(parse(text));
        std::cout<<"Fluid & Foolish step clips and overlays checked. ";
    }
    std::cout<<"PASS "<<checks<<" stationary turn, timing, interpolation and ownership checks\n";
}
