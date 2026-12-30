#include "MovesFaceGeometry.h"
#include "MovesSample.h"
#include <cstdlib>
#include <iostream>
#include <limits>

using namespace punchy_moves::face;
namespace {
int checks{};
void check(bool pass,int line) {
    ++checks;
    if (!pass) {
        std::cerr<<"Face geometry check failed at line "<<line<<'\n';
        std::exit(1);
    }
}
#define CHECK(x) check(bool(x),__LINE__)
bool near(float a,float b) { return std::abs(a-b)<.00001f; }
Grid hood(std::string_view row,std::string_view second={}) {
    Grid grid{};
    grid.scale=1;grid.height=64;
    for (int y=0;y<8;++y) for (int x=0;x<8;++x) {
        bool cloth=y<3 || x==0 || x==7;
        grid.texels[64*(8+y)+8+x]=cloth?0xff342f33u:0xff5a7139u;
        if (cloth) grid.texels[64*(8+y)+40+x]=0xff211a1eu;
    }
    int y=12;
    for (auto pattern:{row,second}) {
        int index=64*y+8;
        for (auto c:pattern) {
            if (c!='.') grid.texels[index]=c=='R'?0xffe12422u:c=='P'?0xff580c17u:
                                          c=='W'?0xffffffffu:0xff260900u;
            ++index;
        }
        ++y;
    }
    return grid;
}
void matches() {
    CHECK(classic("geometry.humanoid.custom",false,false,false));
    CHECK(classic("geometry.humanoid.customSlim",false,false,false));
    CHECK(!classic("geometry.humanoid.custom",true,false,false));
    CHECK(!classic("geometry.humanoid.custom",false,true,false));
    CHECK(!classic("geometry.humanoid.custom",false,false,true));
    CHECK(!classic("geometry.other",false,false,false));
    // These four distinct layouts were measured on the supplied Java finder.
    for (auto pattern:{".RR..RR.","..R..R..",".RP..PR.",".WR..RW."}) {
        auto match=detect(hood(pattern));
        CHECK(match);
        bool single=pattern[1]=='.';
        bool solid=pattern[2]=='R' && pattern[1]!='W';
        CHECK(match->solid==solid);
        for (int j=0;j<2;++j) {
            auto& e=match->pair.eyes[j];
            CHECK(e.y==4 && e.height==1);
            CHECK(e.width==(single?1:2) && e.x==(j?5:(single?2:1)));
            CHECK(e.lidY==3 && e.lidX==(j?(single?5:6):(single?2:1)));
            CHECK(e.whiteX==(solid?-1:j?6:1) && e.whiteY==(solid?-1:4));
            CHECK(e.pupilX==(solid?-1:j?5:2) && e.pupilWidth==(solid?0:1));
        }
    }
    CHECK(!detect(hood(".RR..RR.",".RR..RR.")));
    CHECK(!detect(hood(".RR..RR.",".PP..PP.")));
    CHECK(!detect(hood(".RR.....")));
    CHECK(!detect(hood(".BBB.BBB")));
    CHECK(!detect(hood("........")));
    CHECK(!detect(hood(".R...R..")));
    auto hidden=hood(".RR..RR.");
    hidden.texels[64*12+41]=0xff222222u;
    CHECK(!detect(hidden));
    hidden=hood(".WR..RW.");
    hidden.texels[64*12+45]=0xff222222u;
    CHECK(!detect(hidden));
    hidden=hood(".RR..RR.");
    hidden.texels[64*12+10]=0xff118531u;
    CHECK(!detect(hidden));
    hidden=hood(".RR..RR.");
    hidden.texels[64*12+10]=0x33e12422u;
    CHECK(!detect(hidden));
}
void overlays() {
    auto red=*detect(hood(".RR..RR."));
    CHECK(compose(red,{},64).size==0);
    auto lids=compose(red,{1.f},64);
    CHECK(lids.size==2);
    for (int j=0;j<2;++j) {
        auto& q=lids.quads[j];
        CHECK(near(q.x0,j?1.f:-3.f) && near(q.x1,j?3.f:-1.f));
        CHECK(near(q.y0,-4.f) && near(q.y1,-3.f));
        CHECK(near(q.z,-4.02f));
        CHECK(near(q.u,(j?14.5f:9.5f)/64.f) && near(q.v,11.5f/64.f));
        glm::vec3 e1(0,q.y1-q.y0,0),e2(q.x1-q.x0,q.y1-q.y0,0);
        CHECK(glm::cross(e1,e2).z<0);
    }
    CHECK(near(compose(red,{1.f},32).quads[0].v,11.5f/32.f));
    CHECK(!compose(red,{1.f},128).size);
    CHECK(!compose(red,{.24f},64).size);
    CHECK(near(compose(red,{.25f},64).quads[0].y1,-3.5f));
    CHECK(near(compose(red,{.9f},64).quads[0].y1,-3.5f));
    CHECK(!compose(red,{0,0,.14f,-.14f},64).size);
    auto turn=compose(red,{1.f,0,.8f,-.6f},64);
    CHECK(turn.size==8);
    CHECK(near(turn.quads[0].x0,-3.f) && near(turn.quads[0].z,-4.01f));
    CHECK(near(turn.quads[1].x0,-2.5f) && near(turn.quads[1].y0,-4.5f));
    CHECK(near(turn.quads[1].x1,-1.5f) && near(turn.quads[1].y1,-3.5f));
    CHECK(near(turn.quads[2].x1,-.5f) && near(turn.quads[2].u,10.5f/64.f));
    CHECK(near(turn.quads[3].x0,-2.5f) && near(turn.quads[3].x1,-.5f));
    CHECK(near(turn.quads[3].y0,-4.5f) && near(turn.quads[3].y1,-3.5f));
    auto iris=*detect(hood(".WR..RW."));
    auto wide=compose(iris,{0,.95f,0,-.45f},64);
    CHECK(wide.size==4);
    CHECK(near(wide.quads[0].y0,-5.f) && near(wide.quads[0].y1,-3.f));
    CHECK(near(wide.quads[1].u,10.5f/64.f) && near(wide.quads[3].u,13.5f/64.f));
    CHECK(near(wide.quads[1].y0,-4.45f) && near(wide.quads[1].y1,-3.45f));
    auto blank=compose(iris,{0,1,.5f,0,false,true},64);
    CHECK(blank.size==2);
    CHECK(!compose(red,{0,1,.5f,0,false,true},64).size);
    auto squeeze=compose(iris,{0,0,0,0,true,false},64);
    CHECK(squeeze.size==8);
    CHECK(squeeze.quads[1].x0<squeeze.quads[2].x0);
    CHECK(squeeze.quads[5].x0>squeeze.quads[6].x0);
    CHECK(!compose(red,{0,0,std::numeric_limits<float>::quiet_NaN()},64).size);
}
void activities() {
    punchy_moves::Sample s;
    s.usingItem=true;s.group="CONSUMABLE";s.phase="eating";
    CHECK(observe(s,false).pose==Cue::Joy);
    s.phase="drinking";
    CHECK(observe(s,false).pose==Cue::Zen);
    CHECK(observe(s,true).pose==Cue::Happy);
    s.group="SPYGLASS";s.left=true;
    CHECK(observe(s,true).pose==Cue::ScopeLeft);
    s={};s.shield=true;s.underwater=true;
    auto guard=observe(s,false);
    CHECK(guard.pose==Cue::Determined && guard.pace==.5f);
    s.shield=false;
    CHECK(observe(s,false).pose==Cue::Squint);
    s.mining=true;CHECK(observe(s,false).pose==Cue::Focus);
    s={};s.riding="minecraft:minecart";s.vehicleHorizontal=.09f;
    CHECK(observe(s,false).pose==Cue::Happy);
    s.vehicleHorizontal=.1f;
    CHECK(observe(s,false).pose==Cue::Surprised);
    s.riding="minecraft:oak_boat";CHECK(observe(s,false).pose==Cue::Relaxed);
    s.riding="minecraft:zombie_nautilus";CHECK(observe(s,false).pose==Cue::Curious);
    for (auto h:{32,64}) for (auto cue:{Cue::Joy,Cue::Zen}) {
        auto layout=*detect(hood(".RR..RR."));
        auto signal=sample(1,5,55,0,0,12,false,cue,0.f);
        CHECK(signal.arc==(cue==Cue::Joy) && signal.cup==(cue==Cue::Zen));
        auto mesh=compose(layout,signal,h);
        CHECK(mesh.size==8);
        CHECK(near(mesh.quads[1].y0,cue==Cue::Joy?-4.f:-3.5f));
        CHECK(near(mesh.quads[2].y0,cue==Cue::Joy?-3.5f:-4.f));
        auto injury=sample(1,5,55,0,0,5,false,cue,0.f);
        CHECK(injury.press && !injury.arc && !injury.cup);
    }
}

void expressions() {
    CHECK(cue("SPYGLASS",true,false,false,true)==Cue::ScopeRight);
    CHECK(cue("SPYGLASS",true,false,true,false)==Cue::ScopeLeft);
    CHECK(cue("SPYGLASS",false,false,false,false)==Cue::None);
    CHECK(cue("CROSSBOW",false,true,false,true)==Cue::Happy);
    CHECK(cue("CROSSBOW",true,false,false,false)==Cue::Loading);
    CHECK(cue("CROSSBOW",false,true,false,false)==Cue::Aim);
    CHECK(cue("CROSSBOW",false,false,false,false)==Cue::None);
    CHECK(cue("BOW",true,false,true,false)==Cue::Aim);
    CHECK(cue("BOW",false,false,false,false)==Cue::None);
    CHECK(cue("SWORD",false,false,false,true)==Cue::Happy);
    for (auto pattern:{".RR..RR.","..R..R..",".RP..PR.",".WR..RW."}) {
        auto layout=*detect(hood(pattern));
        for (auto height:{32,64}) {
            for (auto which:{Cue::Aim,Cue::ScopeLeft,Cue::ScopeRight}) {
                auto action=sample(72,12,400,0,0,12,false,which);
                auto eye=which==Cue::ScopeLeft?0:1;
                CHECK(action.line==eye);
                CHECK(near(action.wide,which==Cue::Aim?0.f:.35f));
                CHECK(near(action.lid,which==Cue::Aim?.2f:0.f));
                auto mesh=compose(layout,action,height);
                auto e=layout.pair.eyes[eye];
                unsigned lines=0;
                for (unsigned i=0;i<mesh.size;++i) {
                    auto& q=mesh.quads[i];
                    if (!near(q.z,-4.026f)) continue;
                    ++lines;
                    CHECK(near(q.x0,float(e.x-4)) && near(q.x1,float(e.x+e.width-4)));
                    CHECK(near(q.y0,-3.5f) && near(q.y1,-3.f));
                    CHECK(near(q.v,12.5f/float(height)));
                    CHECK(near(q.u,(8.5f+float(layout.solid?e.x:e.pupilX))/64.f));
                }
                CHECK(lines==1);
                auto hurt=sample(72,12,400,0,0,6,false,which);
                CHECK(hurt.line<0 && hurt.press && !hurt.smile);
            }
            auto happy=sample(72,12,0,0,0,12,false,Cue::Happy);
            auto mesh=compose(layout,happy,height);
            CHECK(happy.line<0 && near(happy.smile,1.f) && mesh.size==2);
            for (unsigned i=0;i<mesh.size;++i) {
                CHECK(near(mesh.quads[i].y0,-3.5f) && near(mesh.quads[i].y1,-3.f));
                CHECK(near(mesh.quads[i].v,11.5f/float(height)));
            }
            auto load=sample(72,12,0,0,0,12,false,Cue::Loading);
            CHECK(load.line<0 && near(load.lower,.3f) && near(load.lid,.35f));
            auto narrow=compose(layout,load,height);
            CHECK(narrow.size==2 && near(narrow.quads[0].y1,-3.5f));
        }
    }
    for (int i=0;i<4000;++i) {
        auto aim=sample(72,float(i)/4.f,500,0,0,12,false,Cue::Aim);
        CHECK(near(aim.lid,.2f) && near(aim.x,0.f) && aim.line==1);
    }
}
void movement() {
    auto injury=sample(72,12.f,400,25,0,1,true);
    CHECK(injury.blank && !injury.press && near(injury.wide,1) && near(injury.lid,0));
    CHECK(!sample(72,12,400,25,0,1,false).blank);
    CHECK(sample(72,12,400,25,0,4,true).press);
    CHECK(sample(72,12,400,25,0,10.99f,false).press);
    CHECK(!sample(72,12,400,25,0,11,false).press);
    auto up=sample(72,12,0,-90,80,12,false);
    CHECK(near(up.wide,.9f) && near(up.x,-.55f) && near(up.y,-.45f));
    auto down=sample(72,12,0,90,-80,12,false);
    CHECK(near(down.x,.55f) && near(down.y,.3f) && down.lid>=.45f);
    int closed=0,moved=0;
    auto red=*detect(hood(".RR..RR."));
    for (int j=0;j<4000;++j) {
        float t=.25f*float(j);
        auto idleEyes=sample(72,t,40,0,0,12,false);
        auto active=sample(72,t,39,0,0,12,false);
        auto signal=idle(72,t);
        CHECK(near(active.x,0) && near(active.lid,signal.blink));
        if (signal.blink==1) ++closed;
        if (std::abs(idleEyes.x)>.15f) ++moved;
        auto geo=compose(red,idleEyes,64);
        CHECK(geo.size<=8);
        for (unsigned i=0;i<geo.size;++i) {
            auto& q=geo.quads[i];
            CHECK(q.x0>=-4 && q.x1<=4 && q.x1>q.x0 && q.y0>=-8 && q.y1<=0 &&
                  q.y1>q.y0 && q.z<-4 && q.z>-4.1f && q.u>0 && q.v>0);
        }
    }
    CHECK(closed>10 && moved>50);
}
void transforms() {
    constexpr float scale=.9375f,k=scale/16.f;
    glm::mat4 head(1.f);
    glm::vec3 feet(1,-2,3);
    glm::vec4 center(0,-4,-4.02f,1.f);
    auto m=headTransform(feet,0,scale,head);
    CHECK(m);
    auto p=(*m)*center;
    CHECK(near(p.x,1) && near(p.y,-2+28*k) && near(p.z,3+4.02f*k));
    p=(*headTransform(feet,90,scale,head))*center;
    CHECK(near(p.x,1-4.02f*k) && near(p.y,-2+28*k) && near(p.z,3));
    p=(*headTransform(feet,0,scale,head,-90))*center;
    CHECK(near(p.x,1) && near(p.y,-2-4.02f*k) && near(p.z,3+28*k));
    p=(*headTransform(feet,90,scale,head,-90))*center;
    CHECK(near(p.x,1-28*k) && near(p.y,-2-4.02f*k) && near(p.z,3));
    head[3].y=3;
    p=(*headTransform(feet,0,scale,head))*center;
    CHECK(near(p.y,-2+25*k));
    CHECK(!headTransform({65,0,0},0,scale,head));
    CHECK(!headTransform(feet,0,0,head));
    CHECK(!headTransform(feet,0,scale,head,std::numeric_limits<float>::infinity()));
    head[0].x=-1;
    CHECK(!headTransform(feet,0,scale,head));
    head[0].x=0;
    CHECK(!headTransform(feet,0,scale,head));
    head[0].x=1;head[3].x=96;
    CHECK(!headTransform(feet,0,scale,head));
    head[3].x=std::numeric_limits<float>::quiet_NaN();
    CHECK(!headTransform(feet,0,scale,head));
}
} // namespace
int main() {
    matches();
    overlays();
    expressions();
    activities();
    movement();
    transforms();
    std::cout<<checks<<" face geometry checks over 4000 sampled quarter-ticks passed\n";
}
