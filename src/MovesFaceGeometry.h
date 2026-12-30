#pragma once
#include "MovesFaceGrid.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace punchy_moves::face {
struct Layout {
    Pair pair;
    bool solid{};
};
// Keep the outer hat layer intact. A matched dark hood may surround the
// eyes, but opaque hat pixels directly over an eye exclude that layout.
inline std::optional<Layout> detect(Grid const& grid) {
    if (auto eyes=classicEyes(grid)) return Layout{*eyes,false};
    using namespace detail;
    auto at=[&](int x,int y) { return grid.at(8+x,8+y); };
    auto visible=[&](int x,int y) {
        return at(x,y)>=0xc0000000u && grid.at(40+x,8+y)<0x80000000u;
    };
    auto red=[](Pixel p) {
        int r=channel(p,16),g=channel(p,8),b=channel(p,0);
        return r>=115 && r>=std::max(g,b)+72 && std::max(g,b)<=115;
    };
    std::optional<Layout> found;
    for (int row=3;row<=5;++row) {
        // In the hooded layout the outer red cell can also surround a
        // distinctly darker pupil. Preserve both original skin colors.
        auto dark=[&](int x) {
            Pixel p=at(x,row);
            return channel(p,16)<=100 && channel(p,8)<55 && channel(p,0)<55 &&
                   visible(x,row) && distance2(p,at(x,row-1))>55*55;
        };
        if (red(at(1,row)) && red(at(6,row)) && dark(2) && dark(5)) {
            if (found || !visible(1,row) || !visible(6,row) || !visible(1,row-1) ||
                !visible(6,row-1) || red(at(1,row-1)) || red(at(6,row-1)) ||
                red(at(0,row)) || red(at(3,row)) || red(at(4,row)) || red(at(7,row)) ||
                red(at(1,row+1)) || red(at(6,row+1)) ||
                distance2(at(1,row),at(6,row))>52*52 || distance2(at(2,row),at(5,row))>52*52 ||
                distance2(at(1,row),at(2,row))<90*90 || distance2(at(5,row),at(6,row))<90*90) return {};
            found=Layout{Pair{{Eye{1,row,2,1,1,row-1,1,row,2,1},
                               Eye{5,row,2,1,6,row-1,6,row,5,1}}},false};
            continue;
        }
        if (!red(at(2,row)) || !red(at(5,row))) continue;
        int edge=red(at(1,row)) && red(at(6,row))?1:2;
        if (red(at(1,row))!=red(at(6,row)) || found) return {};
        bool supported=true,secondRow=true;
        for (int x=0;x<8;++x) {
            bool mark=(x>=edge && x<=2) || (x>=5 && x<=7-edge);
            if (red(at(x,row))!=mark) supported=false;
            if (!mark) continue;
            auto below=at(x,row+1);
            secondRow=secondRow && channel(below,16)>std::max(channel(below,0),channel(below,8))+40;
            if (!visible(x,row) || !visible(x,row-1) || red(at(x,row-1)) || red(at(x,row+1)) ||
                distance2(at(x,row),at(7-x,row))>52*52 ||
                distance2(at(x,row),at(x,row-1))<75*75) supported=false;
        }
        if (!supported || secondRow) continue;
        auto eye=[&](int col,int lid) { return Eye{col,row,3-edge,1,lid,row-1,-1,-1,-1,0}; };
        found=Layout{Pair{{eye(edge,edge),eye(5,7-edge)}},true};
    }
    return found;
}
// The supplied catalog has no named face overrides. Expressions uses
// Happy for an active emote. The spyglass follows the actual use arm,
// whereas the bow and charged crossbow follow the dominant arm.
enum class Cue { None,Happy,Aim,ScopeRight,ScopeLeft,Loading,Joy,Zen,Determined,Focus,Brush,Map,
                 Squint,Relaxed,Curious,Surprised,Sneak };
struct Activity {
    bool scope{},left{},horn{},emote{},charging{},loading{},aim{},blocking{},eating{},drinking{};
    bool map{},brush{},mining{},swimSprint{},underwater{},swimming{},gliding{},fastGlide{},flying{},fastFlight{};
    bool rail{},saddle{},nautilus{},boat{},passenger{},running{},crouch{},moving{},crawling{};
};
struct Reaction {
    Cue pose{};
    float pace{-1.f};
    int priority{};
};
inline Reaction reaction(Activity const& a) {
    Reaction r;
    // First matching pose and first explicit blink rate win independently.
    auto pick=[&](bool active,int rank,Cue pose,float pace=-1.f) {
        if (!active) return;
        if (!r.priority) { r.pose=pose; r.priority=rank; }
        if (r.pace<0.f) r.pace=pace;
    };
    pick(a.scope,950,a.left?Cue::ScopeLeft:Cue::ScopeRight,0.f);
    pick(a.horn,930,Cue::Joy,0.f);
    pick(a.emote,920,Cue::Happy,.8f);
    pick(a.charging,910,Cue::Determined);
    pick(a.loading,900,Cue::Loading);
    pick(a.aim,890,Cue::Aim,0.f);
    pick(a.blocking,870,Cue::Determined);
    pick(a.eating,850,Cue::Joy,0.f);
    pick(a.drinking,840,Cue::Zen,0.f);
    pick(a.map,815,Cue::Map);
    pick(a.brush,805,Cue::Brush);
    pick(a.mining,795,Cue::Focus);
    pick(a.swimSprint,600,Cue::Determined);
    pick(a.underwater,595,Cue::Squint,.5f);
    pick(a.swimming,590,Cue::Focus);
    pick(a.fastGlide,545,Cue::Squint);
    pick(a.gliding,540,Cue::Happy,.8f);
    pick(a.fastFlight,535,Cue::Determined);
    pick(a.flying,530,Cue::Relaxed,.7f);
    pick(a.rail,460,Cue::Surprised,0.f);
    pick(a.saddle,455,Cue::Joy,0.f);
    pick(a.nautilus,450,Cue::Curious);
    pick(a.boat,445,Cue::Relaxed,.7f);
    pick(a.passenger,440,Cue::Happy,.75f);
    pick(a.running,395,Cue::Determined);
    pick(a.crouch && a.moving,385,Cue::Sneak);
    pick(a.crouch,380,Cue::Focus);
    pick(a.crawling,375,Cue::Focus);
    if (r.pace<0.f && a.moving && !a.running) r.pace=1.f;
    return r;
}
inline Activity held(std::string_view group,bool usingItem,bool charged,bool left,bool playing) {
    Activity a;
    a.scope=group=="SPYGLASS" && usingItem;
    a.left=left;
    a.horn=group=="HORNS" && usingItem;
    a.emote=playing;
    a.charging=(group=="TRIDENT" || group=="SPEAR") && usingItem;
    a.loading=group=="CROSSBOW" && usingItem && !charged;
    a.aim=(group=="BOW" && usingItem) || (group=="CROSSBOW" && charged);
    a.map=group=="MAP";
    a.brush=group=="BRUSH" && usingItem;
    return a;
}
inline Cue cue(std::string_view group,bool usingItem,bool charged,bool left,bool playing) {
    return reaction(held(group,usingItem,charged,left,playing)).pose;
}
inline Reaction observe(auto const& s,bool playing) {
    auto a=held(s.group,s.usingItem,s.charged,s.left,playing);
    a.blocking=s.shield;
    a.eating=s.usingItem && s.phase=="eating";
    a.drinking=s.usingItem && s.phase=="drinking";
    a.mining=s.mining;
    a.swimSprint=s.swimming && s.underwater && s.sprint;
    a.underwater=s.underwater;
    a.swimming=s.swimming;
    a.gliding=s.gliding;
    a.fastGlide=s.gliding && std::hypot(s.forward,s.right)>=.5;
    a.flying=s.flying;
    a.fastFlight=s.flying && (s.flightSprint || s.sprint);
    a.passenger=!s.riding.empty();
    if (a.passenger) {
        a.rail=s.riding.ends_with("minecart") && s.vehicleHorizontal>=.1f;
        a.saddle=s.riding=="minecraft:pig" || s.riding=="minecraft:strider";
        a.nautilus=s.riding=="minecraft:nautilus" || s.riding=="minecraft:zombie_nautilus";
        a.boat=s.riding.ends_with("boat") || s.riding.ends_with("raft");
    }
    a.moving=std::hypot(s.forward,s.right)>.0125;
    a.running=s.sprint && a.moving && s.grounded;
    a.crouch=s.crouch;
    a.crawling=s.crawling;
    return reaction(a);
}

struct Signal {
    float lid{},wide{},x{},y{};
    bool press{},blank{};
    float lower{},smile{};
    int line{-1};
    bool arc{},cup{};
};
inline Signal sample(std::uint32_t actor,float age,float still,float pitch,float yaw,float hurt,bool behind,
                     Cue gesture=Cue::None,float blinkRate=-1.f) {
    auto unit=[](float v){return std::clamp(v,0.f,1.f);};
    bool startled=hurt>=0 && hurt<12;
    if (startled) gesture=Cue::None;
    bool scope=gesture==Cue::ScopeRight || gesture==Cue::ScopeLeft;
    bool aim=gesture==Cue::Aim;
    bool happy=gesture==Cue::Happy;
    bool loading=gesture==Cue::Loading;
    float pace=startled || scope || aim?0.f:happy?.8f:1.f;
    if (!startled && blinkRate>=0.f) pace=blinkRate;
    auto natural=idle(actor,age,{},pace);
    float up=unit(-pitch/45.f),down=unit(pitch/35.f);
    float glance=still>=40 && !startled && gesture==Cue::None?natural.strength:0;
    Signal r;
    if (aim || scope) r.line=gesture==Cue::ScopeLeft?0:1;
    r.lower=aim?.15f:loading?.3f:0.f;
    r.smile=happy?1.f:0.f;
    r.lid=std::max({.45f*down,.3f*glance,aim?.2f:loading?.35f:0.f})*(1.f-up);
    r.wide=std::max(.9f*up,scope?.35f:0.f);
    r.x=-.55f*std::clamp(yaw/45.f,-1.f,1.f)+(glance>0?.45f*natural.horizontal:0);
    r.y=-.45f*up+.3f*down+.12f*glance;
    if (gesture==Cue::Determined) r.lid=std::max(r.lid,.15f);
    if (gesture==Cue::Focus || gesture==Cue::Brush) {
        r.lid=std::max(r.lid,.3f);
        r.lower=.2f;
    }
    if (gesture==Cue::Squint) { r.lid=std::max(r.lid,.45f);r.lower=.35f; }
    if (gesture==Cue::Relaxed) r.lid=std::max(r.lid,.25f);
    if (gesture==Cue::Curious) { r.wide=std::max(r.wide,.5f);r.x+=.3f;r.y-=.1f; }
    if (gesture==Cue::Surprised) { r.wide=1.f;r.y-=.15f; }
    if (gesture==Cue::Sneak) { r.lid=std::max(r.lid,.35f);r.x+=.45f; }
    if (gesture==Cue::Map) r.wide=std::max(r.wide,.5f);
    if (gesture==Cue::Map || gesture==Cue::Brush) r.y+=.4f;
    r.arc=gesture==Cue::Joy;
    r.cup=gesture==Cue::Zen;

    if (startled && hurt<4) {
        r.lid*=1.f-unit(hurt);
        r.wide=std::max(r.wide,unit(hurt));
        r.y-=.35f*unit(hurt);
        r.blank=behind;
    } else if (startled && hurt<11) r.press=true;
    r.lid=std::max(r.lid,natural.blink);
    return r;
}
struct Quad {
    // Model pixel coordinates relative to the front face. The UV is a
    // single cell center sampled from the active player's skin.
    float x0{},y0{},x1{},y1{},z{},u{},v{};
};
struct Geometry {
    std::array<Quad,36> quads{};
    unsigned size{};
    void add(float x,float y,float x1,float y1,float depth,int u,int v,int skinHeight) {
        if (x1<=x || y1<=y || size==quads.size() || u<0 || u>=8 || v<0 || v>=8) return;
        quads[size++]={x-4,y-8,x1-4,y1-8,-4-depth,(8.5f+float(u))/64.f,(8.5f+float(v))/float(skinHeight)};
    }
};
inline Geometry compose(Layout const& layout,Signal s,int skinHeight) {
    Geometry mesh{};
    if ((skinHeight!=64 && skinHeight!=32) || !std::isfinite(s.x) || !std::isfinite(s.y) ||
        !std::isfinite(s.lid) || !std::isfinite(s.wide) || !std::isfinite(s.lower) ||
        !std::isfinite(s.smile)) return mesh;
    auto settle=[](float a) { return std::abs(a)<.15f?0.f:a; };
    auto snap=[](float a) { return std::floor(2*a+.5f)*.5f; };
    for (size_t id=0;id<2;++id) {
        auto const& eye=layout.pair.eyes[id];
        float left=float(eye.x),right=left+float(eye.width),bottom=float(eye.y+eye.height);
        float top=float(eye.y);
        auto cover=[&](float y0,float y1,float depth) {
            mesh.add(left,y0,right,y1,depth,eye.lidX,eye.lidY,skinHeight);
        };
        if (s.arc || s.cup) {
            cover(top,bottom,.02f);
            int width=2*eye.width,height=2*eye.height;
            auto mark=[&](int row,int lo,int hi) {
                float y=top+.5f*float(row);
                mesh.add(left+.5f*float(lo),y,left+.5f*float(hi),y+.5f,.026f,
                         layout.solid?eye.x:eye.pupilX,eye.y,skinHeight);
            };
            if (width<4) mark(s.cup?height-1:std::max(0,height/2-1),0,width);
            else {
                int rows=width>=6 && height>=3?3:2;
                for (int j=0;j<rows;++j) {
                    int y=(height-rows)/2+(s.cup?rows-1-j:j);
                    int x=rows-1-j;
                    if (!j) mark(y,x,width-x);
                    else {
                        mark(y,x,x+1);
                        mark(y,width-1-x,width-x);
                    }
                }
            }
            continue;
        }

        if (s.press) {
            // A 3-row inward-pointing half-texel squint on each side.
            float y=std::min(top,bottom-1.5f),mid=.5f*(left+right);
            cover(std::min(top,y),bottom,.02f);
            for (int j=0;j<3;++j) {
                bool outer=(j!=1)==(id==0);
                mesh.add(outer?left:mid,y,outer?mid:right,y+.5f,.026f,
                         layout.solid?eye.x:eye.pupilX,eye.y,skinHeight);
                y+=.5f;
            }
            continue;
        }
        if (s.line==int(id)) {
            // LINE fills one row of the double-resolution eye grid.
            cover(top,bottom,.02f);
            float y=top+.5f*float(eye.height);
            mesh.add(left,y,right,y+.5f,.026f,layout.solid?eye.x:eye.pupilX,eye.y,skinHeight);
            continue;
        }
        float dx=layout.solid?settle(std::clamp(s.x,-.5f,.5f)):
                              layout.pair.offset(id,s.x,.3f);
        float dy=settle(layout.solid?std::clamp(s.y,-.5f,.5f):s.y);
        if (s.blank && layout.solid) dx=dy=0.f;
        if (!layout.solid) top=std::max(0.f,top-snap(std::clamp(s.wide,0.f,1.f)));
        if (dx || dy || top<float(eye.y) || (s.blank && !layout.solid)) {
            if (layout.solid) cover(top,bottom,.01f);
            else mesh.add(left,top,right,bottom,.01f,eye.whiteX,eye.whiteY,skinHeight);
            int u=layout.solid?eye.x:eye.pupilX;
            int w=layout.solid?eye.width:eye.pupilWidth;
            if (!s.blank || layout.solid)
                for (int j=eye.y;j<eye.y+eye.height;++j) for (int i=u;i<u+w;++i) {
                    float x=float(i)+dx,y=float(j)+dy;
                    float x0=layout.solid?std::max(0.f,x):std::max(left,x);
                    float x1=layout.solid?std::min(8.f,x+1):std::min(right,x+1);
                    mesh.add(x0,std::max(y,layout.solid?0.f:top),x1,
                             std::min(y+1,layout.solid?8.f:bottom),.012f,i,j,skinHeight);
                }
            if (layout.solid) { left+=dx;right+=dx;top+=dy;bottom+=dy; }
        }
        float height=bottom-top;
        float amount=std::clamp(s.lid,0.f,1.f)*height;
        float closed=std::min(height,snap(amount));
        float lower=std::max(0.f,s.lower*float(eye.height)+s.smile*.5f);
        float raised=std::clamp(snap(lower),0.f,std::max(0.f,height-closed));
        // Keep a half texel open if only rounding would shut the eye.
        if (closed+raised>height-.01f && amount+lower<height-.01f) {
            if (raised>=.5f) raised-=.5f;
            else closed=std::max(0.f,closed-.5f);
        }
        if (closed>.01f) cover(top,top+closed,.02f);
        if (raised>.01f) cover(bottom-raised,bottom,.02f);
    }
    return mesh;
}
// Bedrock's evaluated player matrices are in model pixels relative to the
// upper body. The outer actor origin is the interpolated feet position.
inline std::optional<glm::mat4> headTransform(glm::vec3 feet,float yaw,float scale,glm::mat4 const& head,
                                              float glide=0.f) {
    if (!(scale>.01f && scale<8.f) || !std::isfinite(yaw) || !std::isfinite(glide) ||
        !(glm::dot(feet,feet)<=4096.f)) return {};
    for (unsigned i=0;i<4;++i) {
        float length=glm::length(glm::vec3(head[i]));
        if (!(length>=0.f && length<96.f) || (i<3 && (length<.02f || length>4)) ||
            head[i].w!=(i==3?1.f:0.f)) return {};
    }
    float y=glm::radians(yaw),c=std::cos(y),s=std::sin(y),k=scale/16.f;
    glm::mat4 root({c*k,0,s*k,0},{0,-k,0,0},{s*k,0,-c*k,0},{feet.x,feet.y+24*k,feet.z,1});
    if (glide!=0.f) {
        // ActorRenderData pitches the entire rig about the player's feet.
        auto rotation=glm::rotate(glm::mat4(1.f),-glm::radians(glide),glm::vec3(c,0,s));
        root[3]-=glm::vec4(feet,0.f);
        root=rotation*root;
        root[3]+=glm::vec4(feet,0.f);
    }
    auto model=root*head;
    if (!(glm::determinant(glm::mat3(model))>0.f)) return {};
    return model;
}
} // namespace punchy_moves::face
