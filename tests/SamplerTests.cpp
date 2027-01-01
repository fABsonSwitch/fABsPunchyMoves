#include "MovesPlayer.h"
#include "MovesView.h"
#include <cassert>
#include <iostream>
#include <iterator>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using namespace punchy_moves;
static constexpr auto arm = Bone::RightArm;
static constexpr auto rot = Component::Rotation;
static constexpr auto axis = slot(arm, rot);

static bool near(double x, double y) { return std::abs(x-y) < 1.e-8; }
static double x(Pose const& p) { return p.value[axis][0]; }
static void curves() {
    Track t{"right_arm","rotation", {
        {0., {0,0,0}, {0,0,0}, Curve::Linear},
        {1., {20,0,0}, {40,0,0}, Curve::Linear},
        {2., {60,0,0}, {60,0,0}, Curve::Linear}}};
    assert(sample(t,-1.)[0]==0. && sample(t,.5)[0]==10.);
    assert(sample(t,1.)[0]==40. && sample(t,1.5)[0]==50. && sample(t,3.)[0]==60.);
    t.keys[1].curve = Curve::InOutSine;
    assert(near(sample(t,.25)[0], 10.-5.*std::sqrt(2.)));
    for (auto& k : t.keys) k.curve=Curve::CatmullRom;
    assert(near(sample(t,.5)[0],7.5));
    t.keys[1].post=t.keys[1].pre;
    assert(near(sample(t,.5)[0],7.5));
    Clip clip;
    clip.tracks.push_back(t);
    assert(length(clip)==2.);
    clip.duration=1.;
    clip.loop=Loop::Repeat;
    assert(x(sample(clip,1.))==0. && x(sample(clip,0.,true))==20.);
    assert(near(x(sample(clip,.7,false,true)),x(sample(clip,.3))));
    clip.loop=Loop::Hold;
    assert(x(sample(clip,10.))==20.);
    assert(sample(clip,10.).get(arm,Component::Scale)[2]==1.);
    clip.loop=Loop::Repeat;
    clip.events={{0., "timeline", 1}, {.5, "timeline", 2}};
    std::vector<int> seen;
    auto emit=[&](Event const& cue){seen.push_back(cue.payload.get<int>());};
    assert(visitEvents(clip,-1.,.5,emit));
    assert(visitEvents(clip,.5,2.,emit));
    assert((seen==std::vector<int>{1,2,1,2,1}));
    assert(!visitEvents(clip,2.,1.,emit) && !visitEvents(clip,1.,60.,emit));
}
static void ownership() {
    ViewTable<> views;
    assert(!views.query(0,100,20));
    assert(!views.releasesBody(0,100,20));
    for(auto signal:{ModeSignal::Absent,ModeSignal::Build,ModeSignal::Combat,ModeSignal::Unknown}) {
        views.publish(0,{100,20,signal,false,false,false,false});
        assert(views.releasesBody(0,100,20)==(signal==ModeSignal::Absent || signal==ModeSignal::Build));
        assert(!views.releasesBody(0,100,21) && !views.releasesBody(1,100,20));
        assert(!views.releasesBody(0,101,20) && !views.releasesBody(4,100,20));
        assert(!views.query(0,100,20));
        for(unsigned value=0;value<4;++value) {
            bool blocked=signal==ModeSignal::Combat || signal==ModeSignal::Unknown;
            views.publish(0,{100,20,signal,true,true,bool(value&1u),bool(value&2u)});
            assert(views.query(0,100,20)==(blocked?0u:value));
            assert(!views.releasesBody(0,100,20));
            assert(!views.query(0,100,21) && !views.query(1,100,20) && !views.query(0,101,20));
        }
    }
    views.publish(0,{100,20,ModeSignal::Absent,true,true,true,true});
    views.reset();
    assert(!views.query(0,100,20));
}
static void transforms() {
    Pose waist;
    waist.set(slot(Bone::Waist,Component::Rotation),{0.,0.,90.});
    modelSpace(waist,false);
    auto right=waist.get(Bone::RightArm,Component::Position);
    assert(near(right[0],3.) && near(right[1],7.));
    assert(near(waist.get(Bone::Head,rot)[2],90.));
    assert(waist.get(Bone::LeftLeg,rot)==Vector{});
    Pose idle;
    idle.set(slot(Bone::Root,rot),{0.,0.,90.});
    modelSpace(idle,true);
    auto root=idle.get(Bone::Root,Component::Position);
    assert(near(root[0],12.) && near(root[1],-12.));
    auto middle=rotation::mix({0.,0.,170.},{0.,0.,-170.},.5);
    assert(near(std::abs(middle[2]),180.));
    for(auto turn: {Vector{45.,-28.,77.},Vector{80.,90.,20.},Vector{-70.,-90.,51.}}) {
        auto q=rotation::quat(turn);
        assert(near(std::abs(rotation::dot(q,rotation::quat(rotation::angles(q)))),1.));
    }
    Track periodic{"head","position", {
        {0.,{0,0,0},{0,0,0},Curve::CatmullRom},
        {.25,{2,0,0},{2,0,0},Curve::CatmullRom},
        {.75,{4,0,0},{4,0,0},Curve::CatmullRom},
        {1.,{0,0,0},{0,0,0},Curve::CatmullRom}}};
    assert(near(sample(periodic,.125,1.)[0],.625));
    assert(near(sample(periodic,.875,1.)[0],2.));
}
static void emoteOverlay() {
    Clip c;
    c.duration=.168; // Loop metadata still plays once and ends partway through tick 4.
    c.loop=Loop::Repeat;
    c.tracks={{"right_arm","rotation",{{0.,{300,180,-181},{300,180,-181},Curve::Linear}}}};
    Action a;
    a.clip=&c;
    a.greeting=true;
    a.additive=true;
    Pose base;
    base.set(axis,{4.,-2.,3.});
    Player player;
    assert(player.trigger(a,{}));
    for (double weight:{.31744,.94208,1.,1.,.83692,.31744,.00856,0.}) {
        auto values=player.update(base,.05).value[axis];
        assert(near(values[0],4.-60.*weight));
        assert(near(values[1],-2.-180.*weight));
        assert(near(values[2],3.+179.*weight));
    }
    assert(!player.current());
}
static void partialGreeting() {
    Clip c;
    c.duration=1.;
    c.tracks={{"right_arm","rotation",{{0.,{0.,0.,0.},{0.,0.,0.},Curve::Linear},
                                    {.025,{85.,44.,-82.},{85.,44.,-82.},Curve::Linear},
                                    {.05,{0.,0.,0.},{0.,0.,0.},Curve::Linear}}}};
    Action a;
    a.clip=&c;
    a.greeting=true;
    a.additive=true;
    Pose base;
    base.set(axis,{4.,-2.,3.});
    Player player;
    assert(player.trigger(a,{}));
    auto end=player.update(base,.05);
    GreetingWindow window{{},player.greetingClock(end)};
    assert(window.active());
    auto values=window.at(base,end,.5).value[axis];
    assert(near(values[0],4.+85.*smoother(.2)));
    assert(near(values[1],-2.+44.*smoother(.2)));
    assert(near(values[2],3.-82.*smoother(.2)));
    assert(window.at(base,end,0.).value==base.value);
    assert(window.at(base,end,1.).value==end.value);
    auto copied=end;
    copied.set(axis,{1.,2.,3.});
    assert(!player.greetingClock(copied).clip);
    auto interrupted=player.update(base,.05,Motion::Walking);
    assert(!player.greetingClock(interrupted).clip);
    window.start=window.finish;
    window.finish={};
    assert(!window.active());
    assert(window.at(base,end,.5).value==mix(base,end,.5).value);
}
static void transitions() {
    Clip c;
    c.duration=1.;
    c.tracks={{"right_arm","rotation",{{0.,{10,0,0},{10,0,0},Curve::Linear},
                                         {1.,{50,0,0},{50,0,0},Curve::Linear}}}};
    Action a;
    a.clip=&c;
    a.fade=.2;
    a.retrigger=.5;
    Pose base;
    base.set(axis,{2.,0.,0.});
    Player player;
    assert(player.play(a,Priority::Item));
    assert(x(player.update(base,0))==2.);
    assert(near(x(player.update(base,.05)),3.5625));
    assert(near(x(player.update(base,.05)),8.));
    assert(!player.play(a,Priority::Item));
    assert(!player.play(a,Priority::Idle));
    a.reverse=true;
    assert(player.play(a,Priority::Item,true));
    assert(near(x(player.update(base,0)),8.));
    assert(near(x(player.update(base,.1)),32.));
    auto interruption=player.update(base,0);
    assert(player.play(a,Priority::Item,true));
    assert(near(x(player.update(base,0)),x(interruption)));
    assert(near(x(player.update(base,.05)),41.4609375));
    assert(player.stop(Priority::Item,.1));
    assert(near(x(player.update(base,0)),41.4609375));
    assert(near(x(player.update(base,.1)),2.));
    assert(player.play(a,Priority::Reaction));
    assert(!player.play(a,Priority::Item));
    assert(near(x(player.update(base,1.1)),6.));
    assert(player.priority()==Priority::Base);
    player.foreign(true);
    assert(!player.play(a,Priority::Reaction,true));
    assert(near(x(player.update(base,.1)),2.));
    player.foreign(false);
    assert(!player.current() && x(player.update(base,0))==2.);
    Pose original, delta;
    original.set(axis, {3.,0.,0.});
    original.set(axis-1,{5.,0.,0.});
    delta.set(axis, {7.,0.,0.});
    Mask mask;
    mask.set(size_t(arm));
    overlay(original,delta,Mode::Additive,mask);
    assert(x(original)==10.);
    overlay(original,delta,Mode::Override,mask);
    assert(x(original)==7. && original.value[axis-1][0]==5.);
    overlay(original,delta,Mode::Exclusive,mask);
    assert(x(original)==7. && original.value[axis-1][0]==0.);
}
static void supplied(Bundle const& b) {
    std::size_t counts{}, samples{}, actions{};
    for (auto const& [id,c] : b.clips) {
        assert(resolve(b,id)==&c);
        for (auto const& t:c.tracks) {
            for (auto const& key:t.keys) {
                assert(sample(t,key.seconds)==key.post);
                ++counts;
            }
            for (size_t j=1;j<t.keys.size();++j) {
                auto const& a=t.keys[j-1];
                auto const& d=t.keys[j];
                Vector value=sample(t,.5*(a.seconds+d.seconds));
                for(size_t k=0;k<3;++k) {
                    double expected=.5*(a.post[k]+d.pre[k]);
                    if(a.curve==Curve::CatmullRom) {
                        auto u=j>=2?t.keys[j-2].post[k]:a.post[k];
                        auto v=j+1<t.keys.size()?t.keys[j+1].pre[k]:d.pre[k];
                        expected+=(a.post[k]+d.pre[k]-u-v)/16.;
                    }
                    assert(near(value[k],expected));
                }
                ++samples;
            }
        }
    }
    assert(counts==50667 && samples==48335);
    assert(near(length(b.clips.at("step_add_right")),.5833));
    assert(resolve(b,"flint_use_alt",Hand::Left)==resolve(b,"flint_use_left_alt"));
    assert(resolve(b,"shield_blocking",Hand::Left)==resolve(b,"shield_blocking_left"));
    assert(resolve(b,"shield_blocking",Hand::Right)==resolve(b,"shield_blocking_right"));
    assert(!action(b,{"UNKNOWN","missing"}));
    for (auto const& [name,group]:b.compat.at("item_groups").items()) {
        if(!group.contains("animations")) continue;
        for (auto const& [key,binding]:group.at("animations").items()) {
            std::vector<std::string> phases{""};
            if(key=="crossbow") phases={"charge","charge_idle","idle","charged","shoot"};
            if(key=="spear") phases={"charge","attack"};
            size_t n=binding.contains("variants")?binding.at("variants").size():1;
            for (auto const& phase:phases) for (auto hand:{Hand::Left, Hand::Right})
                for (bool occupied:{false,true}) for (size_t i=0;i<n;++i) {
                    auto a=action(b,{name,key,hand,occupied,i,phase});
                    if(!a) {
                        std::cerr<<"unresolved "<<name<<"/"<<key<<" "<<phase<<" "<<int(hand)<<" "<<occupied<<" "<<i<<"\n";
                        continue;
                    }
                    auto pose=a->compose({},.1,Motion::Walking);
                    assert(pose.authored.any());
                    ++actions;
                }
        }
    }
    auto bow=action(b,{"BOW","hold"});
    assert(bow && bow->holdLast && bow->clip==resolve(b,"bow_charge_right") && near(bow->fade,.16));
    assert(near(bow->retrigger,.7) && bow->overlays.size()==1 && bow->overlays[0].mode==Mode::Additive);
    assert(near(bow->perBone[size_t(Bone::LeftLeg)].value(),1.));
    auto flint=action(b,{"FLINT","use",Hand::Left,true});
    assert(flint && flint->clip==resolve(b,"flint_use_left_alt") && flint->overlays[0].mode==Mode::Exclusive);
    auto axe=action(b,{"AXE","mining",Hand::Right,true});
    assert(axe && axe->overlays.size()==2 && axe->clip==resolve(b,"pickaxe_mining_right"));
    auto shield=action(b,{"SHIELD","use_item",Hand::Left});
    assert(shield && near(*shield->perBone[size_t(Bone::RightArm)],.2));
    auto fist=action(b,{"","attack",Hand::Left});
    assert(fist && *fist->perBone[size_t(Bone::LeftArm)]==0. && *fist->perBone[size_t(Bone::RightArm)]==1.);
    auto sword=action(b,{"SWORD","attack",Hand::Left,false,1});
    assert(sword && sword->clip==resolve(b,"sword_attack_2_left") && near(sword->retrigger,.1));
    Player p;
    auto hello=emote(b,"hello");
    auto both=emote(b,"hello_b");
    assert(hello && both && both->clip==resolve(b,"hello_nlegB"));
    assert(!emote(b,"no_such_emote"));
    assert(p.play(*hello,Priority::Emote));
    p.update({},.2);
    assert(!hello->ready(.2));
    assert(p.trigger(*both,{}));
    p.update({},1.25);
    assert(!p.emotePlaying());
    p.update({},.2);
    assert(!p.current());
    EmoteContext busy;
    busy.attack=true;
    assert(!p.trigger(*both,busy));
    busy.attack=false;
    busy.onGround=false;
    assert(!p.trigger(*both,busy));
    busy.onGround=true;
    busy.displacement=.01251;
    assert(!p.trigger(*both,busy));
    busy.displacement=.0125;
    assert(p.trigger(*hello,busy));
    p.update({},.15);
    assert(p.emotePlaying());
    p.update({},.05,Motion::Walking);
    assert(!p.emotePlaying() && !p.current());
    for(auto id:{"cool_emote","shuuba_dance"}) {
        auto dance=emote(b,id);
        assert(dance && p.play(*dance,Priority::Emote));
        p.update({},.25);
        assert(p.current()==dance->clip && p.emotePlaying());
        p.update({},4.*length(*dance->clip));
        assert(!p.current());
    }
    assert(actions==304);
    Action pose;
    pose.clip=resolve(b,"shield_blocking_right");
    Action alternate;
    alternate.clip=resolve(b,"hello_nleg");
    std::array<Layer,2> ordered{{{Pass::Greeting,&alternate,.1},{Pass::Shield,&pose,.1}}};
    auto full=compose({},ordered);
    assert(full.authored.any());
    std::swap(ordered[0],ordered[1]);
    bool failed=false;
    try { (void)compose({},ordered); } catch(std::invalid_argument const&) { failed=true; }
    assert(failed);
    auto first=action(b,{"SWORD","attack",Hand::Right,false,0});
    assert(p.play(*first,Priority::Item));
    p.update({},.08);
    assert(!p.play(*sword,Priority::Item));
    p.update({},.01);
    assert(p.play(*sword,Priority::Item));
    auto charge=action(b,{"BOW","charge"});
    assert(p.play(*charge,Priority::Item));
    assert(p.play(*bow,Priority::Item));
    std::cout<<"PASS "<<counts<<" keys, "<<samples<<" interval midpoints, "<<actions<<" item cases, emotes and layer transitions\n";
}
int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    std::ios::sync_with_stdio(false);
    curves();
    transforms();
    ownership();
    emoteOverlay();
    partialGreeting();
    transitions();
    std::string bytes((std::istreambuf_iterator<char>(std::cin)), {});
    if (!bytes.empty()) supplied(parse(bytes));
    else std::cout<<"PASS synthetic curves, transformations, interruptions and ownership\n";
}
