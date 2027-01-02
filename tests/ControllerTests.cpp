#include "MovesController.h"
#include "MovesCamera.h"
#include "MovesClimb.h"
#include "MovesTurn.h"
#include <mutex>
#include <unordered_map>
namespace punchy_moves::host {
#include "poses.inl"
}
#include "RigFixtures.h"
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
using namespace punchy_moves;
namespace r=punchy_moves::body::rig;
using Input=std::vector<r::Node>;
static unsigned checks{},frames{};
#define CHECK(a) do { ++checks; if (!(a)) { std::cerr << "failed line " << __LINE__ << " " << #a << "\n"; return 1; } } while (false)
int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    std::ios::sync_with_stdio(false);
    auto inputs=fixtures::skeletons();
    std::string bytes((std::istreambuf_iterator<char>(std::cin)),{});
    auto bundle=parse(bytes);
    {
        // Fluid & Foolish authors Mace actions as deltas from the last idle frame.
        for (bool occupied:{false,true}) for (Hand hand:{Hand::Right,Hand::Left}) {
            auto idle=action(bundle,{"MACE","idle",hand,occupied});
            CHECK(idle && !idle->underlay);
            auto item=hand==Hand::Right?Bone::RightItem:Bone::LeftItem;
            auto i=slot(item,Component::Position);
            for (auto verb:{"charge","slam","attack"}) {
                auto a=action(bundle,{"MACE",verb,hand,occupied});
                CHECK(a && a->underlay==idle->clip);
                auto frame=a->compose({},.1);
                CHECK(frame.authored[i] && std::abs(frame.value[i][0]-(hand==Hand::Right?2.:-2.))<1.e-6);
                Player player;
                CHECK(player.play(*a,Priority::Item) && player.overIdle() && player.authors(item));
                Pose held,walk;
                held.set(i,{10.,0.,0.});
                walk.set(i,{.5,0.,0.});
                auto t=std::max(.05,a->fade);
                auto result=player.update(held,t,Motion::Walking,{},nullptr,&walk);
                CHECK(result.value[i]==a->compose(walk,t,Motion::Walking).value[i]);
                player.reset();
                CHECK(!player.overIdle());
            }
        }
        Bundle alternate=bundle;
        auto& settings=alternate.compat["item_groups"]["MACE"]["sequence"]["defaults"];
        settings["over_idle"]=false;
        auto a=action(alternate,{"MACE","charge"});
        CHECK(a && !a->underlay);
        settings["over_idle"]=1.;
        a=action(alternate,{"MACE","charge"});
        CHECK(a && a->underlay);
        alternate.compat["item_groups"]["MACE"]["animations"].erase("idle");
        a=action(alternate,{"MACE","charge"});
        CHECK(a && !a->underlay);
    }
    {
        // Separate movement, observation and lifetime for each player.
        auto source=std::make_shared<Bundle const>(bundle);
        host::SeenPlayers world;
        int samples{};
        auto draw=[&](int tick,bool second,std::uintptr_t identity=666,int dimension=2) {
            world.advance(source,[&](auto collect) {
                for (std::uint64_t actor:{11u,22u}) {
                    if (actor==22 && !second) continue;
                    collect(actor,identity+actor,dimension,tick,[&](ReplicatedMotion& history) {
                        ++samples;
                        Sample s;
                        s.tick=tick;s.actor=actor;s.dimension=dimension;
                        s.forward=actor==11?.19:-.12;
                        if (actor==22) s.crawling=true;
                        s.sprint=actor==11;
                        history.tick=tick;
                        return s;
                    });
                }
            });
        };
        for (int tick=1;tick<=22;++tick) draw(tick,true);
        auto p=world.find({0,11,22,2,1.f,677});
        auto q=world.find({0,22,22,2,1.f,688});
        CHECK(p && q && p!=q && p->current.authored.any() && q->current.authored.any());
        auto first=world.actors.at(11).control.state().locomotion;
        auto second=world.actors.at(22).control.state().locomotion;
        CHECK(first!=second && second=="crawling_backward");
        draw(22,true);
        CHECK(samples==44 && p==world.find({0,11,23,2,.5f,677}));
        CHECK(!world.find({0,11,24,2,1.f,677}) && !world.find({0,11,22,2,1.f,688}));
        draw(23,false);
        CHECK(world.actors.size()==1 && !world.find({0,22,23,2,.5f,688}));
        draw(23,false,123);
        CHECK(!world.find({0,11,23,2,.5f,677}) && world.find({0,11,23,2,.5f,134}));
        draw(5,false,123,7);
        CHECK(world.actors.at(11).motion.tick==5 && world.actors.at(11).dimension==7);
        world.advance(source,[](auto){});
        CHECK(world.actors.empty() && !world.visible.load());
    }


    {
        {
        // Timelines and actor clocks pause, seek and rewind independently.
        auto source=std::make_shared<Bundle const>(bundle);
        host::SeenPlayers peersByView;
        static host::Poses::Timeline sourceTime;
        sourceTime={1099,5,.375f,true,false,[]() noexcept { return sourceTime; }};
        int observed{};
        auto advance=[&](int native) {
            peersByView.advance(source,[&](auto collect) {
                collect(43,431,0,native,[&](ReplicatedMotion& history) {
                    ++observed;
                    Sample s;
                    s.actor=43;s.tick=sourceTime.active()?sourceTime.tick:native;
                    s.forward=.1;
                    history.tick=s.tick;
                    return s;
                });
            },sourceTime);
        };
        advance(100);
        auto current=peersByView.find({0,43,100,0,1.f,431});
        CHECK(current && current->tick==1099 && observed==1);
        for (int native=101;native<=200;++native) {
            advance(native);
            float alpha=.001f*float(native);
            auto held=peersByView.find({0,43,native,0,alpha,431},&alpha);
            CHECK(held==current && observed==1 && alpha==.375f);
        }
        CHECK(!peersByView.find({0,43,100,0,.5f,431}));
        sourceTime.paused=false;
        sourceTime.alpha=.875f;
        float fraction=.5f;
        CHECK(peersByView.find({0,43,200,0,.5f,431},&fraction)==current && fraction==.875f);
        ++sourceTime.tick;
        advance(201);
        CHECK(observed==2 && peersByView.actors.at(43).control.state().steps==2);
        sourceTime.tick+=2;
        advance(202);
        CHECK(observed==3 && peersByView.actors.at(43).control.state().steps==4);
        ++sourceTime.generation;
        CHECK(!peersByView.find({0,43,202,0,.5f,431}));
        sourceTime.seeking=true;
        advance(203);
        CHECK(!peersByView.visible.load() && observed==3);
        sourceTime.seeking=false;
        sourceTime.paused=true;
        sourceTime.alpha=-1.f;
        advance(204);
        CHECK(peersByView.find({0,43,204,0,.5f,431},&fraction) && fraction==1.f);
        CHECK(observed==4 && peersByView.actors.at(43).control.state().steps==1);
        sourceTime.tick=12;
        advance(205);
        CHECK(observed==5 && peersByView.actors.at(43).control.state().steps==1);
        sourceTime={};
        CHECK(!peersByView.find({0,43,205,0,.5f,431}));
        advance(206);
        CHECK(observed==6 && peersByView.actors.at(43).control.state().steps==1);
        CHECK(peersByView.find({0,43,206,0,.5f,431},&fraction)->tick==206);
    }

    {
        // Seek inside a recorded sword stroke. The reconstructed arm must
        // agree with sequential playback at every render fraction.
        auto source=std::make_shared<Bundle const>(bundle);
        static host::Poses::Cue packet;
        packet={1,1094};
        auto query=[](std::uint64_t actor,std::uint64_t generation,int tick,char const* main) noexcept {
            if (actor==53 && generation==7 && tick>=1094 &&
                std::string_view(main)=="minecraft:iron_sword") return packet;
            return host::Poses::Cue{};
        };
        auto advance=[&](host::SeenPlayers& roster,int tick,int native) {
            host::Poses::Timeline replay{tick,7,.375f,true,false,nullptr,query};
            roster.advance(source,[&](auto collect) {
                collect(53,531,0,native,[&](ReplicatedMotion& history) {
                    Sample s;
                    s.actor=53;s.tick=tick;s.item="minecraft:iron_sword";s.group="SWORD";
                    history.held=s.item;
                    return s;
                });
            },replay);
            return roster.find({0,53,native,0,.375f,531});
        };
        host::SeenPlayers forward,seek,late;
        for (int i=1094;i<1099;++i) advance(forward,i,i);
        auto normal=advance(forward,1099,1099);
        auto cold=advance(seek,1099,777);
        CHECK(normal && cold && seek.actors.at(53).control.state().item=="sword_attack_1_right");
        CHECK(cold==advance(seek,1099,778));
        auto arm=[](auto const& p,float fraction) {
            return p->greeting.at(p->previous,p->current,fraction).get(Bone::RightArm,Component::Rotation);
        };
        for (float fraction:{0.f,.125f,.375f,.75f,1.f}) {
            auto a=rotation::quat(arm(normal,fraction));
            auto b=rotation::quat(arm(cold,fraction));
            CHECK(std::abs(rotation::dot(a,b))>.9999999);
        }
        packet={};
        auto noAction=advance(late,1099,1);
        CHECK(noAction && late.actors.at(53).control.state().item.empty());
        packet={1,1094};
        auto joined=advance(late,1099,2);
        CHECK(joined && joined!=noAction && joined==advance(late,1099,3));
        CHECK(arm(joined,.375f)==arm(cold,.375f));
        CHECK(!host::Poses::Cue{}.valid(1099));
        CHECK((!host::Poses::Cue{4,1094}.valid(1099)));
        CHECK((!host::Poses::Cue{1,1100}.valid(1099)));
        CHECK((!host::Poses::Cue{1,std::numeric_limits<std::int64_t>::min()}.valid(1099)));
        packet={2,1096};
        host::SeenPlayers mining;
        CHECK(advance(mining,1099,2));
        CHECK(mining.actors.at(53).control.state().item.starts_with("mine"));
        packet={3,1096};
        host::SeenPlayers wrong;
        auto invalid=advance(wrong,1099,1);
        CHECK(invalid && invalid==advance(wrong,1099,2) && wrong.actors.at(53).control.state().item.empty());
    }

    {
        // Same-tick equipment catch-up must refresh both sockets once and
        // restore the matching channel without advancing on later frames.
        auto source=std::make_shared<Bundle const>(bundle);
        auto event=[](std::uint64_t,std::uint64_t,int,char const* main) noexcept {
            return std::string_view(main)=="epicfight:iron_greatsword"?host::Poses::Cue{1,1207}:host::Poses::Cue{};
        };
        int captured=0;
        host::SeenPlayers view;
        auto restore=[&](int native,int main,int off) {
            host::Poses::Timeline time{1211,3,.5f,true,false,nullptr,event};
            view.advance(source,[&](auto collect) {
                collect(51,517,0,native,[&](ReplicatedMotion& history) {
                    ++captured;
                    Sample s;
                    s.tick=time.tick;s.actor=51;
                    s.equipment.main=main;
                    s.equipment.off=off;
                    if (main==866) { s.item="epicfight:iron_greatsword";s.group="SWORD"; }
                    history.held=s.item;
                    return s;
                },std::array{main,off});
            },time);
            return view.find({0,51,native,0,.5f,517});
        };
        auto empty=restore(1,-1,-1);
        CHECK(empty && empty->main==-1 && captured==1);
        auto blade=restore(2,866,-1);
        CHECK(blade && blade->main==866 && blade!=empty && captured==2);
        CHECK(view.actors.at(51).control.state().item=="sword_attack_1_right");
        CHECK(blade==restore(3,866,-1) && captured==2);
        auto both=restore(4,866,432);
        CHECK(both && both!=blade && both->off==432 && captured==3);
        CHECK(view.actors.at(51).control.state().item=="sword_attack_1_right");
        CHECK(both==restore(5,866,432) && captured==3);
        auto cleared=restore(6,-1,-1);
        CHECK(cleared && cleared!=both && cleared->main==-1 && cleared->off==-1 && captured==4);
        CHECK(view.actors.at(51).control.state().item.empty());
    }


    // Fluid & Foolish dry crawl, Java 26.4 outer renderer included.
        // The authored 85-degree pitch is relative to its first key.
        using namespace movement;
        Rules rules(bundle);
        constexpr Vector necks[]{
            {0.,7.8,-8.016}, {0.,6.686,-7.902}, {.21375,7.686,-7.902}, {-.21375,7.686,-7.902}
        };
        for (int d=0;d<4;++d) {
            Ground ground;
            ControllerState state;
            Sample input;
            input.crawling=true;
            input.forward=d==1?-.095:0.;
            input.right=d==2?-.095:d==3?.095:0.;
            auto p=ground.tick(rules,input,state,false,true,true,false,false,{});
            for (auto const& rig:inputs) {
                auto solved=r::solve(rig,fixtures::hierarchy,p,false);
                CHECK(solved.write[r::Root]);
                auto root=r::read(solved.target[r::Root]);
                auto neck=r::chain(root,r::Transform{{0.,-24.,0.}}).pos;
                CHECK(std::abs(-neck[0]-necks[d][0])<.001);
                CHECK(std::abs(24.-neck[1]-necks[d][1])<.001);
                CHECK(std::abs(neck[2]-necks[d][2])<.001);
                CHECK(std::abs(24.-root.pos[1]-(d==0?7.8:d==1?6.17270:7.17270))<.001);
                CHECK(std::abs(root.pos[2]-(d==0?15.984:16.09251))<.001);
            }
        }
    }

    // Exercise both glove corners and the hinge through a complete cycle.
    // Solved transforms are in model pixels, Y down from the standing neck.
    {
        using namespace movement;
        Rules rules(bundle);
        Controller controller;
        Sample input;
        input.crawling=true;
        CHECK(controller.pose(bundle,input,1.f).crawlContact==1.);
        input.crawling=false;
        ++input.tick;
        CHECK(controller.pose(bundle,input,.5f).crawlContact==.5);
        CHECK(controller.pose(bundle,input,1.f).crawlContact==0.);
        for(auto direction:{"forward","backward","left","right"}) {
            auto rule=rules.direction(true,direction);
            auto clip=rules.lookup(rule,"clip");
            CHECK(clip);
            for(int i=0;i<360;++i) {
                bool reverse=rule->value("reverse",false);
                auto pose=frame(clip,i*length(*clip)/360.,reverse);
                if(auto extra=rules.lookup(rule,"add"))
                    add(pose,frame(extra,i*length(*extra)/360.,reverse));
                crawlRoot(pose,*clip);
                for(auto const& model:inputs) {
                    pose.crawlContact=0.;
                    auto original=r::solve(model,fixtures::hierarchy,pose,false);
                    pose.crawlContact=1.;
                    auto solved=r::solve(model,fixtures::hierarchy,pose,false);
                    CHECK(solved.write==original.write && solved.write[r::Root]);
                    bool hinged=solved.layout.kind==r::Kind::Epic;
                    auto node=[&](r::Part j) {
                        return r::read(solved.write[j]?solved.target[j]:model[solved.layout.index[j]].rest);
                    };
                    for (size_t j=0;j<r::Count;++j)
                        if(j!=r::RightArm && j!=r::LeftArm) CHECK(solved.target[j]==original.target[j]);
                    auto chest=r::chain(r::chain(node(r::Root),node(r::Waist)),node(r::Body));
                    for(auto part:{r::RightArm,r::LeftArm}) {
                        auto arm=r::chain(chest,node(part));
                        bool left=part==r::LeftArm;
                        for(int k=0;k<3;++k) CHECK(solved.target[part][k]==original.target[part][k]);
                        if(hinged) arm=r::chain(arm,node(left?r::LeftForearm:r::RightForearm));
                        double pad=hinged?.30:.1;
                        double center=hinged?0.:left?1.:-1.;
                        for(double x:{center-2.-pad,center+2.+pad})
                            for(double y:{(hinged?0.:5.)-pad,(hinged?5.49683:10.)+pad})
                                for(double z:{-2.-pad,2.+pad})
                                    CHECK(r::chain(arm,r::Transform{{x,y,z}}).pos[1]<24.);
                    }
                }
            }
        }
    }

    {
        // A render can end at the very start of a tick. It still counts
        // for handoff, and a repeat callback cannot replace that receipt.
        using namespace movement;
        auto select=[&](float alpha,int duration) {
            Controller c;
            Sample x;
            x.actor=42;x.forward=.28;x.sprint=true;
            for (int i=0;i<75;++i) {
                ++x.tick;
                c.pose(bundle,x,1.f);
            }
            x.grounded=false;x.vertical=.3;
            for (int i=0;i<duration;++i) {
                ++x.tick;
                c.pose(bundle,x,1.f);
                x.vertical=-.12;
            }
            auto prior=c.pose(bundle,x,alpha);
            auto jump=resolve(bundle,std::string(c.state().locomotion));
            auto phase=c.state().phase;
            ++x.tick;x.grounded=true;x.vertical=0.;
            c.pose(bundle,x,0.f,alpha);
            double chosen=c.state().phase;
            c.pose(bundle,x,1.f,1.f-alpha);
            Gait gait;
            gait.layer(resolve(bundle,"normal_forward"),1.2);
            gait.layer(resolve(bundle,"nf_add"),1.);
            gait.layer(resolve(bundle,"sprint_add"),1.);
            double step=.05*1.5833334;
            auto expected=gait.match(unit(phase+step),step,{jump,.05*(duration-1),.05*duration,&prior});
            if (!jump || std::abs(expected-chosen)>1.e-5 || c.state().phase!=chosen) return -1.;
            return chosen;
        };
        int changed{};
        for (int ticks:{4,6,9,12,14}) {
            auto start=select(0.f,ticks),middle=select(.5f,ticks),end=select(1.f,ticks);
            CHECK(start>=0. && middle>=0. && end>=0.);
            if (start!=end) ++changed;
        }
        CHECK(changed>0);
    }
    {
        using namespace movement;
        CHECK(matchPhase(.3f,[](float){return .88;})==.3f);
        CHECK(matchPhase(.4f,[](float){return std::numeric_limits<double>::infinity();})==.4f);
        CHECK(std::abs(matchPhase(.95f,[](float t){return (t-.02)*(t-.02);})-.02)<.01);
        Lean lean;
        Sample x;
        x.forward=.28;
        x.bodyYaw=178.f;x.yaw=178.;
        lean.tick(x,true,false,false,false,false);
        x.bodyYaw=-176.f;x.yaw=-176.;
        lean.tick(x,true,false,false,false,false);
        CHECK(std::abs(lean.frame.after.turn+3.99f)<.00001f);
        auto angle=lean.frame.after.turn;
        lean.tick(x,false,true,true,false,false);
        CHECK(lean.frame.visible && lean.frame.at(.5f).turn==angle);
        x.bodyYaw=0.f;x.yaw=0.;
        lean.tick(x,false,false,true,false,false);
        CHECK(lean.frame.at(.25f).turn==angle);
        lean.tick(x,false,false,true,true,true);
        CHECK(!lean.frame.visible && std::abs(lean.frame.after.fall+2.25f)<.00001f);
        auto impact=lean.impulse;
        lean.tick(x,false,false,true,true,true);
        CHECK(std::abs(lean.impulse-impact*.78f)<.00001f);
        x.dive.inWater=true;
        lean.tick(x,false,false,true,true,true);
        CHECK(lean.impulse==0.f && !lean.applied);
        for (double speed:{-.42,.12,.16}) {
            Lean slow;
            x.forward=speed;x.dive.inWater=false;
            slow.tick(x,false,false,true,true,true);
            CHECK(slow.frame.after.fall==0.f);
        }
        x={};
        x.right=.22;
        lean={};
        lean.tick(x,true,false,false,false,false);
        lean.tick(x,true,false,false,false,false);
        CHECK(lean.frame.after.turn<0.f);
        x.right=-.22;
        lean.tick(x,true,false,false,false,false);
        CHECK(lean.frame.after.roll<0.f);
        x.crouch=true;
        lean.tick(x,true,false,false,false,false);
        CHECK(!lean.frame.visible && lean.frame.after.roll==0.f);
        LeanFrame frame;
        frame.visible=true;
        frame.after={13.f,-4.f,3.f,-1.f};
        auto foot=[](Pose const& p) {
            auto v=rotation::transform(rotation::quat(p.value[1]),{0.,24.*p.value[2][1],0.});
            v[0]+=p.value[0][0];v[1]-=p.value[0][1];v[2]+=p.value[0][2];
            return v;
        };
        for (float phase:{0.f,.25f,.5f,1.f}) {
            Pose p;
            p.set(0,{.15,.37,-.11});
            p.set(1,{10.,-33.,4.});
            p.set(2,{1.,.9,1.});
            auto origin=foot(p);
            frame.apply(p,phase);
            for (size_t i=0;i<3;++i) CHECK(std::abs(foot(p)[i]-origin[i])<1.e-9);
        }
        // Reference running-right snapshot at .15 s. Its incoming arm
        // velocity changes the best contact compared to a pose-only search.
        auto hop=resolve(bundle,"hoprunning_right");
        auto last=movement::frame(hop,.15);
        Gait gait;
        gait.layer(resolve(bundle,"normal_forward"),1.2);
        gait.layer(resolve(bundle,"nf_add"),1.);
        gait.layer(resolve(bundle,"sprint_add"),1.);
        Contact contact{hop,.10000001,.15,&last};
        CHECK(std::abs(gait.match(.15244794,.07916667,contact)-.99815106)<1.e-6);
        CHECK(gait.match(.45,.00001,contact)==.45);
        CHECK(gait.match(.45,.079,{})==.45);
    }
    {
        // Swapping an import must not re-use an old emote at the same
        // actor/tick. A render callback may finish on the previous frame.
        Controller live;
        Sample x;
        x.actor=101;
        auto advance=[&](auto const& input) {
            Pose first,last;
            for(int i=0;i<18;++i) {
                ++x.tick;
                x.emote=i==10?"hello_b":"";
                first=live.pose(input,x,0.f);
                last=live.pose(input,x,1.f);
            }
            return std::pair{first,last};
        };
        std::shared_ptr<Bundle const> old=std::make_shared<Bundle>(bundle);
        std::weak_ptr<Bundle const> lifetime=old;
        auto [a,b]=advance(old);
        auto frame=live.greetingWindow();
        CHECK(frame.active() && frame.sourceOwner==old);
        auto expected=live.pose(old,x,.5f);
        CHECK(expected.value==frame.at(a,b,.5).value);
        old.reset();
        CHECK(!lifetime.expired());
        std::shared_ptr<Bundle const> replacement=std::make_shared<Bundle>(bundle);
        CHECK(live.advances(*replacement,x));
        live.pose(replacement,x,.5f);
        CHECK(!live.greetingWindow().active() && !live.emotePlaying());
        CHECK(frame.at(a,b,.5).value==expected.value);
        live.reset();
        CHECK(!live.greetingWindow().active() && !lifetime.expired());
        frame={};
        CHECK(lifetime.expired());
        advance(replacement);
        CHECK(live.greetingWindow().active());
        ++x.tick;
        x.foreign=true;
        CHECK(!live.pose(replacement,x,.5f).authored.any() && !live.greetingWindow().active());
        x.foreign=false;
        ++x.tick;
        live.pose(replacement,x,.5f);
        CHECK(!live.emotePlaying() && !live.greetingWindow().active());
        advance(bundle);
        CHECK(live.emotePlaying() && !live.greetingWindow().active());
        live.reset();
    }
    {
        // Fluid & Foolish 1.0.2 matches the start of jump-landing to sample
        // 80 of 96 across the first 0.7 s. Long hops must hold there.
        using namespace movement;
        Rules rules(bundle);
        MotionDriver driver;
        ControllerState state;
        Sample player;
        auto tick=[&](bool first=false) { return driver.tick(rules,player,state,first); };
        tick(true);
        player.grounded=false;player.vertical=.04;
        tick();CHECK(!driver.jump);
        player.grounded=true;player.vertical=0.;tick();
        player.grounded=false;player.vertical=.4;
        tick();CHECK(driver.jump && driver.contact);
        CHECK(std::abs(driver.airClock.weight(*driver.jump,driver.jumpTime,false)-.16308002)<.000001);
        player.vertical=.01;
        for (int i=0;i<28;++i) tick();
        CHECK(state.locomotion=="jumping" && std::abs(driver.jumpTime-.5833333)<1.e-6);
        player.grounded=true;player.vertical=0.;tick();
        CHECK(state.transition=="jump-landing" && driver.additiveLanding && state.landing==1.);
        CHECK(std::abs(driver.airClock.weight(*driver.land,driver.landTime,true)-.05792)<1.e-6);
        for (int i=0;i<11;++i) tick();
        CHECK(std::abs(driver.airClock.weight(*driver.land,driver.landTime,true)-.014318767)<1.e-6);
        tick();CHECK(!driver.land && state.transition.empty());
        // A sprint flag without motion still selects the stationary family.
        player.sprint=true;
        player.grounded=false;player.vertical=.35;tick();
        CHECK(state.locomotion=="jumping" && driver.contact);
        player.grounded=true;player.vertical=0.;tick();
        player.forward=.28;
        for (int i=0;i<20;++i) tick();
        for (auto leg:{"hoprunning_right","hoprunning_left"}) {
            player.grounded=false;player.vertical=.35;tick();
            CHECK(state.locomotion==leg && !driver.contact && std::isinf(driver.airClock.hold));
            CHECK(driver.airClock.blend==1.);
            player.vertical=-.39;
            for (int i=0;i<9;++i) tick();
            CHECK(state.sprint>.99 && state.walk>.99);
            auto plain=unit(state.phase+.05*1.5833334);
            player.grounded=true;player.vertical=0.;tick();
            CHECK(std::abs(state.phase-plain)>.0001);
            CHECK(state.transition=="squash" && driver.additiveLanding);
            CHECK(std::abs(state.landing-landingAmplitude(.39,5.))<1.e-6);
            CHECK(std::abs(driver.airClock.weight(*driver.land,driver.landTime,true)-.31743997)<.000001);
            for (int i=0;i<22;++i) tick();
        }
        player.sprint=false;player.grounded=false;
        player.forward=0.;player.vertical=.25;tick();
        player.vertical=-.9;player.projectedFall=10.;tick();CHECK(!driver.jump && state.fall>0.);
        player.projectedFall=0.;player.grounded=true;player.vertical=0.;tick();
        CHECK(state.transition=="squash" && state.landing==1.);
        auto custom=bundle;
        auto& options=custom.compat["defaults"]["animations"]["landing"];
        options["additive"]=false;
        options["light"]="sidestep_left";
        options["medium"]="sidestep_right";
        Rules other(custom);
        CHECK(landingClip(other,1.,.11)->id=="sidestep_left");
        CHECK(landingClip(other,1.,.62)->id=="sidestep_right");
        CHECK(landingClip(other,1.,.98)->id=="squash");
        CHECK(landingClip(other,4.,.11)->id=="sidestep_right");
        CHECK(landingClip(other,8.,.11)->id=="squash");
        MotionDriver alternate;
        ControllerState extra;
        Sample drop;
        drop.grounded=false;drop.fallDistance=2.;drop.vertical=-.12;
        alternate.tick(other,drop,extra,true);
        drop.grounded=true;drop.vertical=0.;
        alternate.tick(other,drop,extra,false);
        CHECK(!alternate.additiveLanding && std::abs(extra.landing-.4)<1.e-6);
        CHECK(landingAmplitude(0.,5.)==0. && landingAmplitude(.1,0.)==landingAmplitude(.1,5.));
    }

    Controller controller;
    Sample s;
    auto const& st=controller.state();
    Pose pose;
    auto step=[&](int count=1) {
        while (count-->0) {
            ++s.tick;
            pose=controller.pose(bundle,s,1.f);
            for (auto const& input:inputs) {
                auto result=r::solve(input,23,pose,false);
                if (!result.write.any()) {
                    std::cerr<<"rig solve failed tick="<<s.tick<<" base="<<st.locomotion<<" item="<<st.item<<"\n";
                    std::exit(1);
                }
                ++frames;
            }
        }
    };
    auto start=[&](std::string group="") {
        controller.reset(); s={}; s.group=group; step();
    };
    start();
    CHECK(st.locomotion=="idle" && st.steps==1);
    auto old=pose;
    s.forward=.215;
    step();
    CHECK(st.locomotion=="normal_forward");
    CHECK(std::abs(st.phase-.0625)<1.e-6);
    CHECK(controller.pose(bundle,s,0.f).value==old.value);
    CHECK(controller.pose(bundle,s,1.f).value==pose.value);
    CHECK(controller.pose(bundle,s,.5f).value==mix(old,pose,.5).value);
    CHECK(st.steps==2);
    s.sprint=true;
    step();
    CHECK(st.transition=="run_start_right");
    CHECK(st.motion==Motion::Sprinting && std::abs(st.phase-.0625-.05*1.5833334)<1.e-6);
    step(24);
    CHECK(st.sprint>.99);
    s.sprint=false; step(); CHECK(st.transition=="stop_running");
    // Back-to-back starts can hit the same walk phase. A resumed sprint on
    // landing must neither overlay a start nor consume the next foot.
    s.forward=0.; step(24);
    s.sprint=true; s.forward=.215; step(); CHECK(st.transition=="run_start_left");
    s.grounded=false; s.vertical=.32; step(3);
    s.grounded=true; s.vertical=0.; step(18); CHECK(st.transition.empty());
    s.sprint=false; s.forward=0.; step(24);
    s.sprint=true; s.forward=.215; step(); CHECK(st.transition=="run_start_right");
    s.sprint=false; step();
    s.crouch=true; double phase=st.phase;
    step(); CHECK(std::abs(st.crouch-.4)<1.e-6);
    CHECK(std::abs(st.phase-phase-.0375)<1.e-6);
    step(2); CHECK(st.crouch==1.);
    s.forward=0.; step(6); CHECK(st.locomotion=="sneaking");
    s.crouch=false; step(); CHECK(std::abs(st.crouch-.8)<1.e-6);
    step(5); CHECK(st.crouch==0.);
    s.right=-.15; step(8); CHECK(st.locomotion=="sidestep_left");
    s.right=.15; step(8); CHECK(st.locomotion=="sidestep_right");
    s.crawling=true; step(); CHECK(st.locomotion=="crawling_rightward");
    s.right=0; s.forward=-.15; step(10); CHECK(st.locomotion=="crawling_backward");
    start();
    s.grounded=false; s.vertical=.35; step(5); CHECK(st.locomotion=="jumping");
    s.grounded=true; s.vertical=0; step(); CHECK(st.transition=="jump-landing");
    s.grounded=false; s.vertical=-.4; s.fallDistance=5; step(); CHECK(st.fall==0.);
    s.projectedFall=5.25; s.vertical=-.05; step(); CHECK(st.fall==0.);
    s.vertical=-.4; step(); CHECK(st.locomotion=="legacy_review_falling");
    s.projectedFall=4.75; step(); CHECK(st.locomotion=="legacy_review_falling");
    s.vertical=-.73; step(); CHECK(st.locomotion=="free_fall");
    s.vertical=-.9; s.projectedFall=13; step(10); CHECK(st.transition=="fall_effect");
    s.grounded=true; s.vertical=s.projectedFall=s.fallDistance=0; step();
    CHECK(st.transition=="squash" && st.landing==1.);
    s.swimming=true; s.grounded=false; step();
    CHECK(st.locomotion=="swimming_overwater" && st.swimTime==0.);
    s.underwater=true; s.forward=.2; s.sprint=true; step();
    CHECK(st.locomotion=="swimming_underwater" && std::abs(st.swimTime-.05*.35*1.25)<1.e-6);
    s.vertical=.3; step(); CHECK(st.locomotion=="swimming_underwater");
    s.dive.jump=true; step(); CHECK(st.locomotion=="swimming_vertical");
    s.dive.jump=false;
    // ClimbMotion.cycleDelta and ClimbLayer.tick, Fluid & Foolish 1.0.2.
    // Pushing into a ladder on the ground advances the clip even before
    // the first upward tick. A small vertical correction must not jitter it.
    {
        movement::Climb layer;
        movement::Rules rules(bundle);
        Sample input;
        input.directionMagnitude=1.;input.right=.033;input.vertical=.0008;
        layer.tick(rules,input,true);
        CHECK(layer.clip==rules.clip("climbing"));
        CHECK(std::abs(layer.time-.04)<1.e-6 && std::abs(layer.weight()-.235169381)<1.e-6);
        input.directionMagnitude=0.;
        layer.tick(rules,input,true);
        CHECK(std::abs(layer.time-.0532)<1.e-6 && std::abs(layer.weight()-.836920023)<1.e-6);
        input.grounded=false;input.vertical=.003;
        layer.tick(rules,input,true);
        CHECK(layer.weight()==1. && std::abs(layer.time-.0532)<1.e-6 && layer.playback==0.f);
        input.vertical=-.15;
        layer.tick(rules,input,true);
        CHECK(std::abs(layer.time+.0068)<1.e-6);
        auto angle=layer.pose().get(Bone::RightArm,Component::Rotation);
        auto expected=movement::frame(layer.clip,.9932).get(Bone::RightArm,Component::Rotation);
        for (unsigned j=0;j<3;++j) CHECK(std::abs(angle[j]-expected[j])<1.e-4);
        layer.tick(rules,input,false);
        CHECK(std::abs(layer.time+.0668)<1.e-6 && std::abs(layer.weight()-.896484375)<1.e-6);
        layer.tick(rules,input,false);
        CHECK(layer.weight()==.5);
        for (int j=0;j<3;++j) layer.tick(rules,input,false);
        CHECK(!layer.clip && layer.time==0.f);
        // Alternate pack with a longer clip and a different timer policy.
        Bundle other;
        auto& asc=other.clips["steps"];
        asc.id="steps";asc.duration=1.25;asc.loop=Loop::Repeat;
        auto& controls=other.compat["defaults"]["animations"]["climbing"];
        controls={{"pose","steps"},{"timer_effect","VERTICAL-Delta"},{"timer_scale",8.}};
        movement::Rules alternate(other);
        input.vertical=.2;
        layer.tick(alternate,input,true);
        CHECK(layer.clip==&asc && std::abs(layer.time-.08)<1.e-6);
        controls.erase("timer_effect");
        input.vertical=-.13;
        layer.tick(alternate,input,true);
        CHECK(std::abs(layer.time-.13)<1.e-6 && layer.playback==1.f);
    }

    {
        movement::Rules rules(bundle);
        auto swim=[&](Sample const& stroke) {
            movement::Swim layer;
            auto speed=std::hypot(stroke.forward,stroke.right);
            layer.tick(rules,stroke,speed,std::hypot(speed,stroke.vertical),true,false,true);
            return layer;
        };
        Sample peer;
        peer.trackRemote(0.,.025,0.);
        CHECK(swim(peer).clip->id=="swimming_underwater" && swim(peer).pitch==0.);
        peer.trackRemote(0.,.025f,0.);
        CHECK(swim(peer).clip->id=="swimming_vertical" && swim(peer).pitch<0.);
        peer.trackRemote(0.,-.13,0.);
        CHECK(swim(peer).clip->id=="swimming_vertical" && swim(peer).pitch>0.);
        peer.trackRemote(0.,0.,-.01);
        CHECK(std::abs(swim(peer).playback+.1575)<1.e-6);
        peer.trackRemote(0.,0.,.0011);
        CHECK(std::abs(swim(peer).playback-.1575)<1.e-6);
        peer.trackRemote(6.,4.,5.);
        CHECK(peer.vertical==0. && peer.forward==0. && peer.right==0. && swim(peer).playback==0.);
        peer.trackRemote(0.,0.,8.);
        CHECK(peer.forward==8.);
        peer.trackRemote(std::numeric_limits<double>::infinity(),0.,1.);
        CHECK(peer.forward==0.);
        // A local swimmer descending without a keypress must not enter a vertical stroke.
        Sample local;
        local.hasAxes=true;
        local.vertical=-.2;
        CHECK(swim(local).clip->id=="swimming_underwater" && swim(local).pitch==0.);
        local.dive.jump=true;
        CHECK(swim(local).clip->id=="swimming_vertical" && swim(local).pitch<0.);
    }
    // SwimLayer plus ClipPoseBlend on the three Fluid & Foolish strokes.
    // Interrupt the submerge transition with two changes of direction.
    {
        movement::Swim layer;
        movement::Rules rules(bundle);
        Sample stroke;
        stroke.hasAxes=true;
        auto arm=[&](Vector expected) {
            auto now=layer.stroke().get(Bone::RightArm,Component::Rotation);
            return std::abs(rotation::dot(rotation::quat(now),rotation::quat(expected)))>.999999999;
        };
        for (int i=0;i<=53;++i) {
            stroke.flightSprint=i<14;
            stroke.underwater=(i>11 && i<29) || (i>34 && i<45);
            stroke.inputForward=i<21 || (i>=38 && i<52) ? 1. : i<34 ? -1. : 0.;
            stroke.forward=i<12?.11:i<20?.19:stroke.inputForward*.15;
            stroke.dive.jump=i>30 && i<35;
            stroke.dive.sneak=i==28 || i==37 || (i>44 && i<49);
            stroke.vertical=stroke.dive.jump?.13:stroke.dive.sneak?-.13:0.;
            layer.tick(rules,stroke,std::abs(stroke.forward),std::hypot(stroke.forward,stroke.vertical),
                       i!=51 && i!=52,false,stroke.underwater);
            if (i==0) CHECK(std::abs(layer.weight()-.103515625)<1.e-6 && std::abs(layer.time-.01203125)<1.e-6);
            if (i==12) CHECK(arm({-34.258686,55.905483,4.227725}));
            if (i==29) CHECK(arm({-59.092823,78.639267,1.579468}));
            if (i==31) CHECK(arm({-22.330427,60.731762,1.228330}));
            if (i==52) CHECK(layer.weight()==.5);
        }
        CHECK(std::abs(layer.weight()-.896484375)<1.e-6 && std::abs(layer.time-.170768499)<1.e-6);
        for (int i=0;i<5;++i) layer.tick(rules,stroke,0.,0.,false,false,stroke.underwater);
        CHECK(!layer.clip && !layer.count);
        layer.tick(rules,stroke,0.,0.,true,true,stroke.underwater);
        CHECK(std::abs(layer.weight()-.005087771)<1.e-6);
        for (int i=0;i<120;++i) {
            stroke.dive.jump=i%3==0;
            stroke.underwater=i%3==1;
            layer.tick(rules,stroke,.2,.2,true,false,stroke.underwater);
            CHECK(layer.count<=3 && layer.stroke().authored.any());
        }
    }

    s.climbing=true; step(); CHECK(st.locomotion=="climbing_up");
    s.flying=true; step(); CHECK(st.locomotion=="creative_fly_pose");
    s.gliding=true; step(); CHECK(st.locomotion=="elytra_loop");
    s.vertical=-1.; step(6); CHECK(st.locomotion=="elytra_loop");
    s.forward=1.3; step(6); CHECK(st.locomotion=="elytra_intense_loop");
    {
        movement::Rules rules(bundle);
        movement::Glide g;
        Sample flight;
        flight.yaw=179.;
        g.tick(rules,flight,true,0.);
        CHECK(g.speed==0. && g.bank==0. && g.rotate.clip);
        flight.yaw=-179.;
        flight.mainRocket=true;
        g.tick(rules,flight,true,.9);
        CHECK(g.bank<0. && g.bank>-10. && g.hold.clip && !g.use.clip);
        auto prior=g.bank;
        flight.yaw=90.;
        flight.instant.group="FIREWORK";
        g.tick(rules,flight,true,1.5);
        CHECK(g.use.clip && g.bank>prior && g.bank<31.);
        auto boosted=g;
        auto baseline=g;
        baseline.hold={}; baseline.use={};
        Pose a,b;
        boosted.apply(a); baseline.apply(b);
        CHECK(std::abs(b.get(Bone::Root,Component::Rotation)[0])<.001);
        CHECK(std::abs(b.get(Bone::Root,Component::Rotation)[2]-g.bank)<.001);
        CHECK(b.get(Bone::Head,Component::Rotation)[0]<-60.);
        CHECK(a.value!=b.value);
        for(auto bone:{Bone::Root,Bone::Body,Bone::RightLeg,Bone::LeftLeg,Bone::LeftItem})
            for(auto c:{Component::Position,Component::Rotation,Component::Scale})
                CHECK(a.get(bone,c)==b.get(bone,c));
        flight.instant={};
        for (int i=0;i<100;++i) g.tick(rules,flight,true,1.5);
        CHECK(!g.use.clip && g.hold.clip && g.speed>.99);
        flight.mainRocket=false;
        for (int i=0;i<100;++i) g.tick(rules,flight,false,0.);
        CHECK(!g.hold.clip && !g.yawKnown && g.speed==0. && g.bank==0.);
        flight.yaw=-37.;g.tick(rules,flight,true,0.);
        CHECK(g.bank==0.);
    }
    s.riding="minecraft:oak_boat"; step(); CHECK(st.locomotion=="sit");
    s.riding="minecraft:nautilus"; step(); CHECK(st.locomotion=="idle_nautilus");
    step(3); CHECK(st.locomotion=="sprint_nautilus");
    {
        movement::Rules rules(bundle);
        movement::MotionDriver d;
        ControllerState state;
        Sample raw{};
        auto draw=[&](bool first=false) { return d.tick(rules,raw,state,first); };
        raw.hasAxes=true;
        raw.inputForward=raw.inputRight=.7;
        raw.directionMagnitude=1.;
        raw.right=.16;
        draw(true);
        CHECK(state.locomotion=="normal_forward");
        raw.crawling=true;raw.inputForward=-.7;
        draw();
        CHECK(state.locomotion=="crawling_backward");
        raw.crawling=false;draw();
        raw.right=raw.inputForward=raw.inputRight=raw.directionMagnitude=0.;
        raw.crawling=true;draw();
        CHECK(state.locomotion=="crawling_forward" && d.ground.crawlPhase==0.);
        raw.inputRight=-1.;raw.directionMagnitude=1.;
        for (int i=0;i<10;++i) draw();
        CHECK(state.locomotion=="crawling_leftward" && std::abs(d.ground.crawlPhase-.175)<1.e-6);
        raw.crawling=false;raw.inputRight=0.;raw.directionMagnitude=0.;
        {
            Waterline line{4.52,.4};
            int calls=0;
            auto loaded=[&](int,int,int) { ++calls;return true; };
            line.measure(.2,.8,.2,.8,1.35,loaded,[](int,int y,int){return y<=4?8./9.:0.;});
            CHECK(calls==1 && std::abs(line.level-4.-8./9.)<1.e-6);
            line.level=Waterline::missing;
            line.measure(.75,1.35,.2,.8,1.35,loaded,[](int x,int y,int){return x==0?-1.:y<=6?.875:0.;});
            CHECK(calls==3 && line.level==6.875);
            line.level=Waterline::missing;
            line.measure(.75,1.35,.2,.8,1.35,[](int,int,int){return false;},[](int,int,int){return 1.;});
            CHECK(!std::isfinite(line.level));
            line.measure(.2,.8,.2,.8,1.35,loaded,[](int,int y,int){return y==4?-1.:.875;});
            CHECK(!std::isfinite(line.level));
            movement::SwimHeight h;
            Sample swimmer;
            swimmer.line={3.,.4,3.38};
            for (int i=0;i<4;++i) h.tick(rules,swimmer,true);
            CHECK(!h.below && h.frame.after.amount==1.);
            auto initial=h.frame;
            CHECK(std::abs(initial.cameraShift(3.4,1.)-.06)<1.e-6);
            CHECK(std::abs(initial.cameraShift(4.62,1.)+1.16)<1.e-6);
            CHECK(initial.cameraShift(1500.,.5)==0.);
            CHECK(initial.cameraShift(3.4,1.1)==0.);
            CHECK(initial.cameraShift(std::numeric_limits<double>::quiet_NaN(),.5)==0.);
            swimmer.line.level=3.53;
            h.tick(rules,swimmer,true);
            CHECK(h.below);
            swimmer.line.level=3.39;
            h.tick(rules,swimmer,true);
            CHECK(h.below);
            swimmer.line.level=3.3;
            h.tick(rules,swimmer,true);
            CHECK(!h.below);
            swimmer.underwater=true;
            for (int i=0;i<4;++i) h.tick(rules,swimmer,true);
            CHECK(h.below && std::abs(h.frame.offset(1.)+h.frame.reference-.2)<1.e-6);
            CHECK(std::abs(h.frame.cameraShift(3.4,1.))<1.e-6);
            CHECK(std::abs(initial.offset(1.)+initial.reference-.26)<1.e-6);
            Pose body;
            initial.apply(body,1.);
            CHECK(!body.authored.any());
            body.set(0,{.1,2.,-.2});
            initial.apply(body,1.);
            CHECK(std::abs(body.value[0][1]-2.-initial.offset(1.)*16./.9375)<1.e-6);
            for (int i=0;i<4;++i) h.tick(rules,swimmer,false);
            CHECK(h.frame.offset(1.)==0.);
            CHECK(h.frame.cameraShift(4.62,1.)==0.);
            swimmer.line.feet=18.;
            h.tick(rules,swimmer,false);
            CHECK(h.frame.offset(0.)==0.);
        }

        raw.swimming=raw.dive.inWater=true;raw.grounded=false;
        draw();draw();
        CHECK(state.swimTime==0.);
        raw.forward=.2;raw.inputForward=-1.;raw.directionMagnitude=1.;
        draw();
        CHECK(std::abs(state.swimTime+.0175)<1.e-6);
        auto prior=state.swimTime;
        raw.underwater=true;
        draw();
        double continued=movement::unit(prior/length(*rules.clip("swimming","surface")))*
                         length(*rules.clip("swimming","underwater"))+.05*std::lerp(-.35,-1.,.35);
        CHECK(std::abs(continued-state.swimTime)<1.e-7);
        raw.dive.jump=true;raw.sprint=true;
        for (int i=0;i<30;++i) draw();
        CHECK(state.locomotion=="swimming_vertical" && d.swim.pitch<-30. && d.swim.playback<=1.);
        raw.dive.sneak=true;
        draw();
        CHECK(state.locomotion=="swimming_underwater");
        raw.dive.jump=false;raw.underwater=false;
        for (int i=0;i<30;++i) draw();
        CHECK(state.locomotion=="swimming_vertical" && d.swim.pitch>30.);
        raw={};raw.riding="minecraft:chest_boat";
        Pose seat;
        for (int i=0;i<8;++i) seat=draw();
        CHECK(state.locomotion=="sit");
        CHECK(std::abs(seat.get(Bone::Root,Component::Position)[1])<1.e-6);
        CHECK(std::abs(seat.get(Bone::Root,Component::Rotation)[2])<1.e-6);
        raw.riding="minecraft:bamboo_raft";draw();
        CHECK(state.locomotion=="sit");
        raw.riding="minecraft:chest_minecart";
        CHECK(std::abs(draw().get(Bone::Root,Component::Rotation)[2])>.01);
        CHECK(d.cart.before==0.f && d.cart.weight==.2f);
        for (int i=0;i<4;++i) seat=draw();
        auto seated=seat;
        d.cart.apply(seated,1.f);
        CHECK(d.cart.weight==1.f && std::abs(seated.get(Bone::Root,Component::Position)[2]-
              seat.get(Bone::Root,Component::Position)[2]-3.)<1.e-6);
        for (bool right:{true,false}) {
            auto tuck=seated.get(right?Bone::RightLeg:Bone::LeftLeg,Component::Rotation);
            CHECK(std::abs(rotation::dot(rotation::quat(tuck),rotation::quat({-120.,right?12.:-12.,0.})))>.9999999);
        }
        auto front=movement::CartGrip::rim(0,true);
        CHECK(std::abs(front[0]+9.6)<1.e-6 && front[2]==-6.);
        auto angle=movement::CartGrip::rim(90,false);
        CHECK(std::abs(angle[0]-7.4666667)<1.e-6);
        auto action=seat;
        auto arm=slot(Bone::RightArm,Component::Rotation);
        action.set(arm,{13.,4.,6.});
        d.cart.protect(seat,action);
        d.cart.apply(action,1.f);
        CHECK(action.value[arm][0]==13. && action.value[arm][1]==4. && action.value[arm][2]==6.);
        CHECK(action.value[slot(Bone::LeftArm,Component::Rotation)]==
              seated.value[slot(Bone::LeftArm,Component::Rotation)]);
        raw.riding="minecraft:oak_boat";
        for (int i=0;i<7;++i) draw();
        CHECK(d.cart.weight==0.f && d.cart.before==0.f);
        Controller rider;
        Sample riding;
        riding.riding="minecraft:minecart";
        riding.bodyYaw=7.f;
        for (int t=0;t<80;++t) {
            riding.tick=t;
            riding.vehicleYaw=float(5*t);
            auto unmodified=rider.pose(bundle,riding,1.f);
            auto grip=rider.cartFrame();
            CHECK(grip.hands==3u);
            auto drawing=unmodified;
            grip.apply(drawing,1.f);
            if (t>=5)
                CHECK(std::abs(drawing.get(Bone::Root,Component::Position)[2]-
                      unmodified.get(Bone::Root,Component::Position)[2]-3.)<1.e-6);
            for (auto const& input:inputs) CHECK(r::solve(input,23,drawing,false).write.any());
        }
        // Fluid & Foolish at tick 52. The rod's waist channel does not
        // own the left arm. Its right arm translation is relative to the seat.
        for (bool fishing:{false,true}) {
            Controller player;
            Sample event;
            event.riding="minecraft:minecart";event.vehicleActor=387;
            event.yaw=event.bodyYaw=159.994f;event.pitch=11.9974;event.grounded=false;
            if (fishing) {
                event.item="minecraft:fishing_rod";event.group="FISHING_ROD";
                event.equipment.main=909;event.equipment.mainGroup=event.group;
            }
            Pose rawPose;
            for (int t=1;t<=52;++t) {
                event.tick=t;
                rawPose=player.pose(bundle,event,1.f);
            }
            auto seatGrip=player.cartFrame();
            CHECK(seatGrip.hands==(fishing?2u:3u));
            seatGrip.apply(rawPose,1.f);
            for (bool epic:{false,true}) {
                auto nodes=fixtures::skeleton(epic?75:22);
                auto solved=r::solve(nodes,23,rawPose,false);
                auto at=[&](r::Part i) {
                    return r::read(solved.write[i]?solved.target[i]:nodes.at(solved.layout.index[i]).live);
                };
                auto torso=r::chain(r::chain(at(r::Root),at(r::Waist)),at(r::Body));
                for (bool right:{false,true}) {
                    auto wrist=r::chain(torso,at(right?r::RightArm:r::LeftArm));
                    if (epic) wrist=r::chain(wrist,at(right?r::RightForearm:r::LeftForearm));
                    auto center=r::chain(wrist,{{epic?0.:(right?-1.:1.),epic?5.49683:10.,0.}});
                    auto expected=!right?Vector{9.28205,4.44333,-5.94136}:
                        fishing?Vector{-8.62107,-1.42354,1.33402}:Vector{-6.05872,5.62226,-6.65896};
                    for (size_t i=0;i<3;++i) CHECK(std::abs(center.pos[i]-expected[i])<.0001);
                }
            }
        }

        riding.riding.clear(); ++riding.tick;
        rider.pose(bundle,riding,1.f);
        CHECK(rider.cartFrame().weight==0.f && rider.cartFrame().before==0.f);
        raw.riding="minecraft:horse";raw.sprint=true;raw.forward=.2;raw.grounded=false;
        CHECK(draw().authored.none() && state.locomotion.empty());
        raw.riding="pack:airboat";
        CHECK(draw().authored.none());
        raw.riding="minecraft:zombie_nautilus";raw.vehicleSpeed=0.;
        for (int i=0;i<12;++i) draw();
        CHECK(state.locomotion=="idle_nautilus");
        raw.forward=0.;raw.vehicleSpeed=.2;
        for (int i=0;i<4;++i) draw();
        CHECK(state.locomotion=="sprint_nautilus");
        raw.vehicleActor=8;raw.vehicleHorizontal=.18f;raw.vehicleVertical=.12f;
        raw.tick=901;raw.vehicleYaw=179.f;
        draw();
        CHECK(d.passenger.offset==10.f && d.passenger.frame.actor==8);
        CHECK(d.passenger.frame.before.pitch==0.f && d.passenger.frame.after.bank==0.f);
        CHECK(std::abs(d.passenger.frame.after.pitch+2.73696f)<.001f);
        auto first=d.passenger.frame.after;
        raw.vehicleYaw=-171.f;
        draw();
        CHECK(d.passenger.frame.after.pitch==first.pitch && d.passenger.frame.after.bank==0.f);
        ++raw.tick;draw();
        CHECK(std::abs(d.passenger.frame.after.bank+1.08856f)<.001f);
        auto f=d.passenger.frame;
        CHECK(f.at(.5f).bank==.5f*f.after.bank && f.at(1.2f).pitch==f.after.pitch);
        raw.vehicleActor=9;++raw.tick;draw();
        CHECK(d.passenger.frame.before.pitch==0.f && d.passenger.frame.after.bank==0.f);
        raw.riding="minecraft:oak_boat";++raw.tick;draw();
        CHECK(!d.passenger.frame.actor && d.passenger.offset==0.f);
    }

    // Crawling cancels standing layers, including the old crouch and
    // sword swing. Explicit shield use still affects the correct arm.
    start("SWORD");
    s.crouch=true;s.attack=true;step();
    CHECK(st.crouch>0. && st.item=="sword_attack_1_right");
    s.crawling=true;s.hurt=true;step();
    CHECK(st.locomotion=="crawling_forward" && st.crouch==0. && st.item.empty() && st.reaction.empty());
    s.group="LANTERN";s.item="minecraft:lantern";s.mining=true;step(3);
    CHECK(st.item.empty() && st.held.empty() && st.equipment.empty());
    s.shield=true;s.left=true;step();
    CHECK(st.item=="shield_blocking_left" && st.reaction=="shield_impact_left");
    s.hurt=false;s.left=false;step();
    CHECK(st.item=="shield_blocking_right");
    s.shield=false;s.left=true;s.brokenShield=true;s.brokenLeft=true;step();
    CHECK(st.item.empty() && st.reaction=="shield_break_left");
    s.crawling=s.crouch=s.attack=s.mining=s.brokenShield=s.left=false;step();
    CHECK(st.item.empty() && st.reaction.empty() && st.held=="lantern_animation_pose_right");
    start("SWORD");
    s.attack=true;step();s.grounded=false;s.vertical=s.dive.vertical=-.5;
    s.dive.water=9.;s.dive.clear=true;step();
    CHECK(st.locomotion=="dive" && st.item.empty());
    s.dive.inWater=true;s.swimming=true;s.vertical=s.dive.vertical=0.;step();
    CHECK(st.item.empty());
    s.attack=false;s.riding="minecraft:horse";++s.tick;
    CHECK(controller.pose(bundle,s,1.f).authored.none());
    start("BOW");
    s.swimming=true;s.forward=.2;s.grounded=false;s.usingItem=true;step(3);
    CHECK(st.item=="bow_charge_right");
    start("SWORD");
    s.attack=true; step(); CHECK(st.item=="sword_attack_1_right");
    step(); CHECK(st.item=="sword_attack_1_right");
    step(); CHECK(st.item=="sword_attack_2_right");
    s.attack=false; s.hurt=true; step();
    CHECK(st.reaction=="hurt_forward" && st.item=="sword_attack_2_right");
    s.hurt=false; s.mining=true; step(22);
    CHECK(st.item=="mine_right" && st.reaction.empty());
    s.mining=false; step(); CHECK(st.item.empty());
    s.group="TORCH"; s.item="minecraft:torch"; s.left=true; step();
    CHECK(st.held=="torch_item_in_pose_left" && !st.item.empty());
    step(30); CHECK(st.item.empty());
    s.group="LANTERN"; step(); CHECK(st.held=="lantern_animation_pose_left");
    start("BOW"); s.usingItem=true; step(2); CHECK(st.item=="bow_charge_right");
    s.usingItem=false; step(); CHECK(st.item.empty());
    s.usingItem=true; step(19); CHECK(st.item=="bow_charge_right");
    auto charged=pose;
    step(6); CHECK(st.item=="bow_charge_right" && pose.value!=charged.value);
    s.usingItem=false; step(); CHECK(st.item=="bow_shoot_right");
    step(24); CHECK(st.item.empty());
    for (bool left:{false,true}) {
        start("BOW");s.left=left;s.usingItem=true;step(73);
        auto hand=left?Bone::LeftItem:Bone::RightItem;
        auto rotation=pose.get(hand,Component::Rotation);
        unsigned changes{};
        for (unsigned i=0;i<20;++i) {
            step();
            auto next=pose.get(hand,Component::Rotation);
            changes+=rotation!=next;rotation=next;
        }
        CHECK(changes>=16);
        s.usingItem=false;step();
        CHECK(st.item==(left?"bow_shoot_left":"bow_shoot_right"));
    }
    start("BOW"); s.usingItem=true; step(30);
    s.group="SWORD"; s.usingItem=false; s.attack=true; step(); CHECK(st.item=="sword_attack_1_right");
    start("TRIDENT"); s.usingItem=true; s.left=true; step(9);
    CHECK(st.item=="trident_charge_left");
    s.usingItem=false; step(); CHECK(st.item.empty());
    s.usingItem=true; step(10);
    s.usingItem=false; step(); CHECK(st.item=="trident_throw_left");
    start("CROSSBOW"); CHECK(st.held=="crossbow_idle_right");
    s.usingItem=true; step(34); CHECK(st.item=="crossbow_charge_right");
    s.charged=true; step(); CHECK(st.item=="crossbow_charged_right");
    s.usingItem=false; step(); CHECK(st.held=="crossbow_charged_right" && st.item.empty());
    s.charged=false; step(); CHECK(st.item=="crossbow_shoot_right");
    step(17); CHECK(st.item.empty());
    s.slot=0; s.charged=true; step(); CHECK(st.item.empty());
    s.charged=false; s.slot=1; step(); CHECK(st.held=="crossbow_idle_right" && st.item.empty());
    s.charged=true; step(); s.charged=false; step(); CHECK(st.item=="crossbow_shoot_right");
    start("BOW"); s.slot=0; s.usingItem=true; step(9);
    s.usingItem=false; s.slot=1; step(); CHECK(st.item.empty());
    start("TRIDENT"); s.slot=0; s.usingItem=true; step(19);
    s.slot=1; step(); s.usingItem=false; step(); CHECK(st.item.empty());
    start("TRIDENT"); s.left=true; s.slot=0; s.usingItem=true; step(12);
    s.slot=1; s.usingItem=false; step(); CHECK(st.item=="trident_throw_left");
    start("SPEAR"); s.usingItem=true; step(21); CHECK(st.item=="spear");
    s.usingItem=false; step(); CHECK(st.item=="spear_lunge_var_1");
    {
        // LocomotionController.AttackCombo and ItemSequenceController.attack
        // have distinct inclusive timeouts. Test expiry and rejected input.
        Controller combat;
        Sample q;
        auto advance=[&](int ticks=1) {
            while(ticks-->0) { ++q.tick;combat.pose(bundle,q,1.f); }
            return combat.state().item;
        };
        auto equip=[&](std::string group) {
            combat.reset();q={};q.group=group;advance();
        };
        for (auto w:{20,30}) {
            auto group=w==20?"SWORD":"MACE";
            auto prefix=std::string(w==20?"sword":"mace");
            for (auto gap:{w,w+1}) {
                equip(group);
                q.attack=true;CHECK(advance()==prefix+"_attack_1_right");
                q.attack=false;advance(gap-1);
                q.attack=true;CHECK(advance()==prefix+(gap==w?"_attack_2_right":"_attack_1_right"));
            }
        }
        for (auto const& [group,expected]:std::array<std::pair<char const*,char const*>,3>{{
             {"FLINT","flint_use_right"},{"SHEARS","shears_use_right"},{"THROWABLE","throw_throwable_right"}}}) {
            equip(group);q.attack=true;CHECK(advance()==expected);
        }
        equip("MACE");q.grounded=false;q.vertical=q.dive.vertical=-.4;q.projectedFall=3.;
        CHECK(advance().empty());
        q.projectedFall=3.01;CHECK(advance()=="mace_charge_right");
        q.projectedFall=.4;CHECK(advance()=="mace_charge_right");
        q.attack=true;q.fallDistance=1.5;CHECK(advance()=="mace_attack_1_right");
        q.attack=false;q.projectedFall=12.;CHECK(advance()=="mace_attack_1_right");
        equip("MACE");q.grounded=false;q.projectedFall=10.;q.vertical=q.dive.vertical=.15;
        CHECK(advance().empty());
        q.attack=true;q.vertical=q.dive.vertical=-.1;q.fallDistance=.1;
        CHECK(advance()=="mace_attack_1_right");
        equip("MACE");q.attack=true;q.fallDistance=3.;
        CHECK(advance()=="mace_attack_1_right");
        equip("MACE");q.attack=true;q.attackStart=Sample::Strike{false,1.51};
        CHECK(advance()=="mace_slam_right");
        equip("MACE");q.grounded=false;q.fallDistance=4.;q.attack=true;q.attackStart=Sample::Strike{true,4.};
        CHECK(advance()=="mace_attack_1_right");
    }
    start("MACE"); s.occupied=true; s.grounded=false; s.fallDistance=3.1;
    s.dive.vertical=s.vertical=-.4;s.projectedFall=4.;
    step(20); CHECK(st.item=="mace_charge_alt_right");
    s.attack=true; step(); CHECK(st.item=="mace_slam_alt_right");
    start("SHIELD"); s.shield=true; step(26); CHECK(st.item=="shield_blocking_right");
    s.hurt=true; step(); CHECK(st.reaction=="shield_impact_right");
    s.shield=false; s.hurt=false; step(); CHECK(st.item.empty());
    start("CONSUMABLE"); s.item="minecraft:potion"; s.usingItem=true;
    step(35); CHECK(st.item=="drink_right");
    s.item="minecraft:bread"; step(); CHECK(st.item=="eat_right");
    s.phase="drinking"; step(); CHECK(st.item=="drink_right");
    s.usingItem=false; step(); CHECK(st.item.empty());
    start("SPYGLASS"); s.usingItem=true; step(33); CHECK(st.item=="spy_glass_use_right");
    start("MAP"); s.pitch=56.; step(); CHECK(st.item=="map_pose");
    s.pitch=22.; step(); CHECK(st.item=="map_pose");
    s.pitch=15.; step(); CHECK(st.item.empty());
    start("FISHING_ROD"); s.usingItem=true; step(); CHECK(st.item=="fishing_rod_throw_right");
    s.usingItem=false; step(18); CHECK(st.item=="fishing_rod_cast_fish_torso_right");
    s.usingItem=true; step(); CHECK(st.item=="fishing_rod_cast_right");
    start("THROWABLE"); s.usingItem=true; step(); CHECK(st.item=="throw_throwable_right");
    step(22); CHECK(st.item.empty());
    start(); s.emote="hello"; step(); CHECK(st.emote=="hello_nleg");
    s.emote.clear(); s.forward=.02; step(); CHECK(st.emote.empty());
    s.forward=0; s.emote="hello_nleg"; step(); CHECK(st.emote=="hello_nleg");
    s.attack=true; step(); CHECK(st.item=="punch_right" && st.emote.empty());
    s.foreign=true;
    CHECK(controller.pose(bundle,s,.5f).authored.none() && st.steps==0);
    s.foreign=false; s.attack=false; s.emote="mine_right"; step(); CHECK(st.emote.empty());
    s.emote="hello"; s.directionMagnitude=.06; step(); CHECK(st.emote.empty());
    s.directionMagnitude=0.; s.usingItem=true; step(); CHECK(st.emote.empty());
    s.usingItem=false; s.hurt=true; s.hurtBackward=true; step();
    CHECK(st.emote.empty() && st.reaction=="hurt_backward");
    s.hurt=false; s.emote.clear(); s.actor=1; step(); CHECK(st.steps==1 && st.reaction.empty());
    s.dimension=1; step(); CHECK(st.steps==1);
    s.tick-=12; step(); CHECK(st.steps==1);
    s.tick+=2; step(); CHECK(st.steps==4);
    s.tick+=9; step(); CHECK(st.steps==1);
    s.forward=std::numeric_limits<double>::infinity(); step(0);
    CHECK(controller.pose(bundle,s,1.f).authored.none() && st.steps==0);

    // Check the solved head in torso-independent coordinates, including
    // the client's second interpolation of published tick endpoints.
    auto ease=[](double x) { return x*x*x*(6.*x*x-15.*x+10.); };
    for (int use=0;use<4;++use) for (bool left:{false,true}) {
        controller.reset();s={};s.left=left;
        s.group=use<2?"CONSUMABLE":use==2?"SPYGLASS":"";
        s.item=use==0?"minecraft:bread":use==1?"minecraft:potion":use==2?"minecraft:spyglass":"";
        double aim=1.,hold=0.;
        for (int t=0;t<18;++t) {
            s.tick=t;
            bool active=t>=1 && t<=8;
            s.usingItem=active && use!=3;
            s.gliding=active && use==3;
            s.grounded=!s.gliding;
            double nextAim=use<2?std::clamp(aim+(active?-.3333333:.125),0.,1.):1.;
            double nextHold=use>=2?std::clamp(hold+(active?.4:-.3),0.,1.):0.;
            auto a=controller.pose(bundle,s,0.f),z=controller.pose(bundle,s,1.f);
            if (active && use!=3) CHECK(st.item.ends_with(left?"_left":"_right"));
            for (double alpha:{0.,.25,.5,.75,1.}) {
                auto rendered=mix(a,z,alpha);
                auto weight=ease(std::lerp(aim,nextAim,alpha));
                double retain=1.-ease(std::lerp(hold,nextHold,alpha));
                auto target=rendered.get(Bone::Head,Component::Rotation);
                target[0]+=(left?80.:-63.)*weight*retain;
                target[1]+=(left?-52.:85.)*weight*(use==2?retain:1.);
                for (auto input:inputs) {
                    auto layout=r::identify(input,23);
                    auto& raw=input[layout.index[r::Head]].live;
                    raw[3]=left?89.f:-63.f;
                    raw[4]=left?-52.f:99.f;
                    auto result=r::solveHands(input,23,rendered,0);
                    CHECK(result.write[r::Head]);
                    auto upper=r::chain(r::read(result.target[r::Waist]),r::read(result.target[r::Body]));
                    auto actual=r::chain(upper,r::read(result.target[r::Head]));
                    CHECK(std::abs(std::abs(rotation::dot(actual.rot,rotation::quat(target)))-1.)<1.e-7);
                    ++frames;
                }
            }
            aim=nextAim; hold=nextHold;
        }
        CHECK(st.steps==18);
    }
    // Keep native look if a custom spyglass layer does not cover the head.
    {
        Action a;
        auto extra=resolve(bundle,"spy_glass_head_effect");
        CHECK(extra);
        Clip body;
        a.clip=&body;
        a.overlays.push_back({extra,Mode::Additive,{}});
        Player layer;
        CHECK(layer.play(a,Priority::Item) && !layer.authors(Bone::Head));
        a.overlays.front().mask.set(size_t(Bone::Head));
        CHECK(layer.play(a,Priority::Item,true) && layer.authors(Bone::Head));
    }
    for (auto group:{"SPYGLASS","CONSUMABLE"}) {
        start(group);
        s.usingItem=true;
        s.grounded=false; s.gliding=true; step(5);
        CHECK(st.item.empty());
        s.gliding=false; s.climbing=true; step(5);
        CHECK(st.item.empty());
        s.climbing=false; s.fallDistance=20.; s.vertical=-1.; step(5);
        CHECK(st.fall>0. && st.item.empty());
        s.grounded=true; s.vertical=s.fallDistance=0.; step(5);
        CHECK(!st.item.empty());
    }
    {
        movement::CreativeFlight lean;
        Sample input;
        input.hasAxes=true; input.inputForward=1.;
        double k=1.-std::exp(-5.5/20.);
        lean.tick(input,true);
        CHECK(std::abs(lean.pitch-18.*k)<1.e-9 && lean.roll==0.);
        input.inputRight=1.;
        input.flightSprint=true;
        lean.tick(input,true);
        CHECK(std::abs(lean.pitch-std::lerp(18.*k,35./std::sqrt(2.),k))<1.e-9);
        CHECK(std::abs(lean.roll+16.*k/std::sqrt(2.))<1.e-9);
        Pose applied;
        lean.apply(applied);
        auto root=rotation::quat(applied.get(Bone::Root,Component::Rotation));
        auto head=rotation::quat(applied.get(Bone::Head,Component::Rotation));
        CHECK(std::abs(rotation::multiply(root,head).w-1.)<1.e-12);
        input.inputForward=-1.; input.inputRight=0.;
        for (int i=0;i<90;++i) lean.tick(input,true);
        CHECK(std::abs(lean.pitch+14.)<1.e-6);
        lean={}; input={}; input.right=-.5;
        lean.tick(input,true);
        CHECK(std::abs(lean.roll-8.*k)<1.e-9);
        lean.tick(input,false);
        CHECK(std::abs(lean.roll-8.*k*(1.-k))<1.e-9);
    }
    // Compare the complete swing, including its final fade, to an
    // identical non-attacking player. Sequences keep their own rules.
    for (bool glide:{true,false}) for (auto group:{"SWORD","AXE",""}) {
        start(group);
        Controller reference;
        (void)reference.pose(bundle,s,1.f);
        s.grounded=false; s.gliding=glide; s.flying=!glide;
        s.hasAxes=true; s.inputForward=1.; s.inputRight=.4;
        bool moved=false;
        for (int tick=0;tick<45;++tick) {
            s.attack=tick==10; step();
            s.attack=false;
            for (float alpha:{.25f,.5f,1.f}) {
                auto rest=reference.pose(bundle,s,alpha);
                auto hit=controller.pose(bundle,s,alpha);
                for (auto bone:{Bone::Root,Bone::Body,Bone::Head,Bone::RightLeg,Bone::LeftLeg})
                    for (auto c:{Component::Position,Component::Rotation,Component::Scale})
                        CHECK(rest.get(bone,c)==hit.get(bone,c));
                moved|=rest.get(Bone::RightArm,Component::Rotation)!=hit.get(Bone::RightArm,Component::Rotation);
            }
        }
        CHECK(moved);
    }
    std::cout<<"PASS "<<checks<<" assertions, "<<frames<<" stock and Epic rig solutions\n";
}
