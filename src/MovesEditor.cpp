#include "MovesEditor.h"
#include <cstdio>
#include <cstdint>
#include <string_view>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <utility>

#ifndef MOVES_EDITOR_TEST
#include "ll/api/event/EventBus.h"
#include "ll/api/event/input/MouseInputEvent.h"
#include "ll/api/event/render/UIRenderEvent.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/gui/CaretMeasureData.h"
#include "mc/client/gui/GuiData.h"
#include "mc/client/gui/TextMeasureData.h"
#include "mc/client/gui/screens/SceneFactory.h"
#include "mc/client/gui/screens/UIScene.h"
#include "mc/client/gui/screens/interfaces/ISceneStack.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/input/RectangleArea.h"
#include <Windows.h>
#endif

namespace punchy_moves::editor {
namespace {
using Color=std::uint32_t;
struct Rect {
    int x{},y{},w{},h{};
    bool contains(float px,float py) const {
        return px>=x && py>=y && px<x+w && py<y+h;
    }
};
constexpr Color outline=0xff1e1e1f, white=0xffffffff;
struct Bevel { Color face,highlight,shine,depth; };
constexpr Bevel light{0xffd0d1d4,0xffecedee,0xfff7f7f9,0xff58585a};
constexpr Bevel gold{0xfff2b01e,0xffffd866,0xffffe8a3,0xff7a5207};
template<class Canvas>
void raised(Canvas& c,Rect a,bool active) {
    auto [x,y,w,h]=a;
    auto b=active?gold:light;
    c.fill(a,outline);
    c.fill({x+1,y+1,w-2,h-4},b.highlight);
    c.fill({x+2,y+2,w-4,h-6},b.face);
    c.fill({x+1,y+h-4,w-2,1},b.shine);
    c.fill({x+1,y+h-3,w-2,2},b.depth);
}
template<class Canvas>
std::string fit(Canvas& c,std::string value,int width,bool ellipsis) {
    if (c.width(value)<=width) return value;
    std::string dots=ellipsis?"...":"";
    width-=c.width(dots);
    while (!value.empty() && c.width(value)>width) {
        auto i=value.size()-1;
        while (i && (static_cast<unsigned char>(value[i])&0xc0)==0x80) --i;
        value.resize(i);
    }
    return value+dots;
}

std::string keyName(int key) {
    if (!key) return "Unbound";
    if (key==0x24) return "Home";
    if (key==0x2d) return "Insert";
    if (key>=0x60 && key<=0x69) return "Numpad "+std::to_string(key-0x60);
    if ((key>='A' && key<='Z') || (key>='0' && key<='9')) return std::string(1,char(key));
    if (key>=0x70 && key<=0x87) return "F"+std::to_string(key-0x6f);
#ifndef MOVES_EDITOR_TEST
    auto scan=MapVirtualKeyW(unsigned(key),MAPVK_VK_TO_VSC_EX);
    if (scan) {
        wchar_t buffer[96]{};
        LONG lparam=LONG(((scan&255u)<<16)|((scan&0xff00u)?1u<<24:0u));
        int count=GetKeyNameTextW(lparam,buffer,96);
        char bytes[384]{};
        int n=WideCharToMultiByte(CP_UTF8,0,buffer,count,bytes,384,nullptr,nullptr);
        if (n>0) return {bytes,size_t(n)};
    }
#endif
    return "Key "+std::to_string(key);
}

struct Axis {
    char const* title;
    float Settings::*value;
    float lo,hi,step;
};
constexpr std::array<Axis,6> axes{{
    {"Horizontal",&Settings::horizontal,-2,2,.01f},
    {"Vertical",&Settings::vertical,-1.5f,2,.01f},
    {"Depth",&Settings::depth,1,8,.01f},
    {"Field of View",&Settings::fov,30,110,1},
    {"Horizontal rotation",&Settings::rotationYaw,-30,30,.1f},
    {"Vertical rotation",&Settings::rotationPitch,-30,30,.1f}
}};
struct Feature {
    char const* title;
    char const* description;
    bool Settings::*value;
};
constexpr std::array<Feature,8> features{{
    {"Fence camera","Ease into position while balancing on fences.",&Settings::fenceCamera},
    {"Ladder camera","Ease into position while climbing.",&Settings::ladderCamera},
    {"Nearby-block camera","Adjust the view near a block you aim at.",&Settings::proximityCamera},
    {"Elytra camera","Ease into the flight view while gliding.",&Settings::elytraCamera},
    {"Map third-person camera","Frame the map as you look down.",&Settings::mapCamera},
    {"Bow and crossbow camera","Adjust aim with bows, crossbows and throwables.",&Settings::bowAndCrossbowCameraFix},
    {"Spear and trident camera","Adjust aim with spears and tridents.",&Settings::spearAndTridentCameraFix},
    {"Face the ladder","Keep the body facing the ladder.",&Settings::ladderBodyLock}
}};
constexpr std::array<char const*,3> pages{"Camera","Features","Shortcuts"};
enum class Page { Camera,Features,Shortcuts };
enum class Control {
    None,Close,Navigation,Enabled,Slider,Feature,Reset,Done,Scroll,Replay,Bindings,Step,Follow
};
struct Lesson {
    char const* area;
    char const* title;
    char const* first;
    char const* second;
    char const* link{};
};
constexpr std::array<Lesson,7> guide{{
    {"Quick guide","Welcome to Punchy Moves",
     "Take a tour of the camera, emotes and controls.",
     "Use Next or the arrow keys. Replay the guide from Camera."},
    {"Camera","Your third-person camera",
     "Use the shoulder camera or orbit your character.",
     "Keep moving with WASD. Press the orbit key again to stop."},
    {"Emotes","Emotes at your fingertips",
     "Pick an emote on the wheel or click the centre X to close it.",
     "Your animation pack supplies the emotes. Each shows its shortcut."},
    {"Settings","Your settings panel",
     "Choose Camera, Features or Shortcuts on the left.",
     "Opening settings leaves your camera choice intact.","Open the settings"},
    {"Camera settings","How the camera behaves",
     "Switch on Custom Camera in the Camera tab.",
     "Use Features for fences, ladders, flight, nearby blocks and aim.","Open the Camera tab"},
    {"Camera settings","Find your framing",
     "Adjust horizontal position, height, depth and field of view.",
     "Scroll for rotation. Drag a slider for a clear preview.","Open the Camera tab"},
    {"Shortcuts","Make the keys yours",
     "Check your bindings under Shortcuts. Change them in ModMenuBE.",
     "To see this guide again, choose Replay tutorial in Camera.","Open the Shortcuts tab"}
}};
struct Hit { Control control{}; int number{}; };
struct Shape {
    int w{},h{},l{},t{},r{},b{},split{},cx{},cy{},cw{};
    float scale{1.f},pixel{1.f};
    Rect cross() const { return {r-29,t+5,24,22}; }
    Rect nav(int n) const { return {l+6,t+61+n*34,split-l-12,30}; }
    Rect enabled() const { return {cx,cy,cw,40}; }
    Rect replay() const { return {cx+cw-142,t+36,142,23}; }
    Rect bindings() const { return {cx,cy+154,cw,26}; }
    Rect segment(int n) const {
        int width=r-l-24;
        int start=width*n/7;
        return {l+12+start,t+38,width*(n+1)/7-start-4,14};
    }
    Rect skip() const { return {l+12,b-36,104,26}; }
    Rect back() const { return {r-208,b-36,92,26}; }
    Rect next() const { return {r-104,b-36,92,26}; }
    Rect follow() const { return {(l+r)/2-114,b-74,228,26}; }
    Rect slider(int n) const { return {cx,cy+44+36*n,cw-14,34}; }
    Rect feature(int n) const { return {cx,cy+46*n,cw-14,42}; }
    Rect reset() const { return {l+6,b-32,split-l-12,26}; }
    Rect done() const { return {cx,b-32,cw,26}; }
    Rect track(Page page) const {
        int y=cy+(page==Page::Camera?44:0);
        return {cx+cw-10,y,10,page==Page::Shortcuts?150:b-38-y};
    }
};
struct Panel {
    Shape a;
    Page page{Page::Camera};
    std::array<int,3> offset{};
    Settings settings;
    Shortcuts shortcuts;
    std::vector<std::string> labels;
    float x{-1.f},y{-1.f},anchorX{},anchorValue{},grab{};
    int mouseButton{},drag{-1};
    bool scrolling{},close{},discard{},ready{};
    Hit focus{};
    std::optional<bool> enabledChange;
    int step{-1};
    bool linked{},replaying{},hasControls{};
    ExitAction action;
    bool inGuide() const { return step>=0 && !linked; }
    void showGuide(bool replay) {
        step=0;
        linked=false;
        replaying=replay;
        focus={};
        release();
    }
    void dismiss() {
        release();
        focus={};
        if (linked) { linked=false; return; }
        if (inGuide()) {
            action.tutorialSeen=true;
            step=-1;
            if (replaying) { page=Page::Camera; return; }
        }
        close=true;
    }
    void build(Settings const& input,Shortcuts const& bindings,bool controls=false) {
        *this=Panel{};
        hasControls=controls;
        settings=input;
        for (auto& axis:axes) {
            auto& v=settings.*axis.value;
            v=std::isfinite(v)?std::clamp(v,axis.lo,axis.hi):Settings{}.*axis.value;
        }
        shortcuts=bindings;
        for (auto const& shortcut:shortcuts) labels.push_back(keyName(shortcut.key));
    }
    int start() const { return offset[size_t(page)]; }
    int maximum() const {
        if (page==Page::Camera) return int(axes.size())-4;
        if (page==Page::Features) return int(features.size())-4;
        return std::max(0,int(shortcuts.size())-10);
    }
    void release() { drag=-1; scrolling=false; mouseButton=0; }
    void cancel() { discard=close=true; release(); enabledChange.reset(); }
    void layout(float width,float height,float inverseGui) {
        if (!std::isfinite(width) || !std::isfinite(height) || !std::isfinite(inverseGui) ||
            width<100 || height<80 || width>65536 || height>65536 || inverseGui<=0) {
            cancel(); return;
        }
        // Keep four editable rows clear of the footer at high GUI scales.
        float scale=std::min({1.f,width/404.f,height/306.f});
        int w=int(std::round(width/scale)),h=int(std::round(height/scale));
        int panelWidth=std::min(w-12,560),panelHeight=std::min(h-12,294);
        if (ready && (a.w!=w || a.h!=h || a.scale!=scale || a.pixel!=inverseGui/scale)) release();
        a.w=w; a.h=h; a.scale=scale; a.pixel=inverseGui/scale;
        a.l=(w-panelWidth)/2; a.r=a.l+panelWidth;
        a.t=(h-panelHeight)/2; a.b=a.t+panelHeight;
        a.split=a.l+(panelWidth<420?100:138);
        a.cx=a.split+12; a.cy=a.t+70; a.cw=a.r-a.cx-12;
        ready=true;
    }
    Rect thumb() const {
        auto track=a.track(page);
        int count=page==Page::Shortcuts?10:4;
        int h=std::max(16,track.h*count/(maximum()+count));
        return {track.x,track.y+(track.h-h)*start()/std::max(1,maximum()),track.w,h};
    }
    void scrollBy(int delta) {
        if (!ready || close || inGuide() || drag>=0 || scrolling) return;
        offset[size_t(page)]=std::clamp(start()+delta,0,maximum());
        focus={};
    }
    Hit hit(float px,float py) const {
        if (!ready || close) return {};
        if (a.cross().contains(px,py)) return {Control::Close};
        if (inGuide()) {
            if (a.skip().contains(px,py)) return {Control::Close};
            if (step>0 && a.back().contains(px,py)) return {Control::Step,step-1};
            if (a.next().contains(px,py)) return {Control::Step,step+1};
            if (guide[step].link && a.follow().contains(px,py)) return {Control::Follow};
            for (int i=0;i<int(guide.size());++i)
                if (a.segment(i).contains(px,py)) return {Control::Step,i};
            return {};
        }
        if (page==Page::Shortcuts && hasControls && a.bindings().contains(px,py)) return {Control::Bindings};
        if (a.done().contains(px,py)) return {Control::Done};
        if (a.reset().contains(px,py)) return {Control::Reset};
        for (int i=0;i<3;++i) if (a.nav(i).contains(px,py)) return {Control::Navigation,i};
        if (maximum() && a.track(page).contains(px,py)) return {Control::Scroll};
        if (page==Page::Camera) {
            if (a.enabled().contains(px,py)) return {Control::Enabled};
            if (a.replay().contains(px,py)) return {Control::Replay};
            for (int i=0;i<4;++i) if (a.slider(i).contains(px,py)) return {Control::Slider,start()+i};
        }
        if (page==Page::Features)
            for (int i=0;i<4;++i) if (a.feature(i).contains(px,py)) return {Control::Feature,start()+i};
        return {};
    }
    void move(float px,float py) {
        if (close || !std::isfinite(px) || !std::isfinite(py)) return;
        x=px; y=py;
        if (drag>=0) {
            auto const& axis=axes[drag];
            float span=float(std::max(1,a.slider(0).w-10));
            settings.*axis.value=std::clamp(anchorValue+(x-anchorX)*(axis.hi-axis.lo)/span,axis.lo,axis.hi);
        } else if (scrolling) {
            auto track=a.track(page);
            float normalized=(y-grab-float(track.y))/float(std::max(1,track.h-thumb().h));
            offset[size_t(page)]=int(std::round(std::clamp(normalized,0.f,1.f)*maximum()));
        }
    }
    void activate(Hit target,int button) {
        if (close || !ready || mouseButton) return;
        if (button==2 && target.control!=Control::Slider && target.control!=Control::Scroll) return;
        focus=target;
        int n=target.number;
        switch (target.control) {
        case Control::Close: case Control::Done: dismiss(); break;
        case Control::Step:
            if (n>=int(guide.size())) dismiss();
            else { step=std::max(0,n); focus={}; }
            break;
        case Control::Follow:
            page=step==6?Page::Shortcuts:Page::Camera;
            linked=true;
            focus={};
            break;
        case Control::Replay: showGuide(!linked || replaying); break;
        case Control::Bindings:
            action.openControls=hasControls;
            action.tutorialSeen|=linked;
            close=true;
            break;
        case Control::Navigation: page=Page(n); break;
        case Control::Enabled: settings.enabled=!settings.enabled; enabledChange=settings.enabled; break;
        case Control::Feature: {
            auto& flag=settings.*features[n].value; flag=!flag; break;
        }
        case Control::Slider:
            if (button) {
                drag=n; anchorX=x; anchorValue=settings.*axes[n].value;
                mouseButton=button;
            }
            break;
        case Control::Scroll:
            if (button && maximum()) {
                scrolling=true; mouseButton=button;
                auto t=thumb();
                grab=t.contains(x,y)?y-t.y:float(t.h)/2.f;
                move(x,y);
            }
            break;
        case Control::Reset:
            settings={}; enabledChange=settings.enabled; break;
        case Control::None: break;
        }
    }
    void pointer(float px,float py,int button,bool down) {
        if (!ready || close) return;
        move(px,py);
        if (down) activate(hit(px,py),button);
        else if (button==mouseButton) release();
    }
    void navigate(int code) {
        if (!ready || mouseButton || close) return;
        if (inGuide()) {
            if (code==37) activate({Control::Step,step-1},0);
            if (code==39 || code==13 || code==32) activate({Control::Step,step+1},0);
            if (code==9 && guide[step].link) activate({Control::Follow},0);
            return;
        }
        auto control=focus.control;
        int n=focus.number;
        if (code==13 || code==32) { activate(focus,0); return; }
        if (code==9) {
            page=Page((int(page)+1)%3);
            focus={Control::Navigation,int(page)}; return;
        }
        if (code==33 || code==34) { scrollBy((code==33?-1:1)*(page==Page::Shortcuts?10:4)); return; }
        if (code==37 || code==39) {
            int dir=code==37?-1:1;
            if (control==Control::Slider) {
                auto axis=axes[n]; auto& v=settings.*axis.value;
                v=std::clamp(v+dir*axis.step,axis.lo,axis.hi);
            } else if (control==Control::Feature || control==Control::Enabled) activate(focus,0);
            else {
                page=Page((int(page)+3+dir)%3); focus={Control::Navigation,int(page)};
            }
            return;
        }
        if (code!=38 && code!=40) return;
        int dir=code==38?-1:1;
        if (page==Page::Shortcuts) {
            if (hasControls && dir>0 && start()==maximum()) focus={Control::Bindings};
            else scrollBy(dir);
            return;
        }
        if (page==Page::Camera && dir<0 && control==Control::Enabled) { focus={Control::Replay}; return; }
        bool camera=page==Page::Camera;
        if (camera && control==Control::Enabled) n=dir>0?0:-1;
        else if (control==Control::Slider || control==Control::Feature) n+=dir;
        else n=camera?-1:start();
        n=std::clamp(n,camera?-1:0,maximum()+3);
        if (n<0) focus={Control::Enabled};
        else {
            if (n<start()) offset[size_t(page)]=n;
            else if (n>=start()+4) offset[size_t(page)]=n-3;
            focus={camera?Control::Slider:Control::Feature,n};
        }
    }
    static constexpr Color pane=0xff48494a,rail=0xff313233,rowHover=0xff505152,groove=0xff323334;
    static constexpr Color rim=0xff5a5b5c,muted=0xffd4d4d4,yellow=0xffffc93d;
    template<class Canvas>
    void draw(Canvas& c) const {
        if (!ready) return;
        auto active=[&](Rect r,Control control,int index=0) {
            return r.contains(x,y) || (focus.control==control && focus.number==index);
        };
        auto slider=[&](int index,bool isolated) {
            auto rect=a.slider(index-start());
            auto const& spec=axes[index];
            float value=settings.*spec.value;
            auto [l,t,w,h]=rect;
            bool hot=isolated || active(rect,Control::Slider,index);
            if (isolated) c.fill({l-6,t-3,w+12,h+4},0xb3161718);
            char text[40]{};
            std::snprintf(text,sizeof(text),index==3?"%.0f":"%.2f",double(value));
            int size=c.width(text);
            c.text(l,t+2,w-size-8,fit(c,spec.title,w-size-8,true),hot?white:muted,-1);
            c.text(l+w-size,t+2,size,text,isolated?yellow:hot?white:muted,1);
            auto thumbX=[&](float v) {
                return l+int(std::round((w-10)*(v-spec.lo)/(spec.hi-spec.lo)));
            };
            c.fill({l,t+20,w,6},outline);
            c.fill({l+1,t+21,w-2,4},0xff2b2c2d);
            c.fill({l+1,t+24,w-2,1},0xff3a3b3c);
            if (spec.lo<0 && spec.hi>0) c.fill({thumbX(0)+5,t+18,1,10},rim);
            c.fill({thumbX(Settings{}.*spec.value)+5,t+18,1,10},gold.face);
            raised(c,{thumbX(value),t+17,10,12},hot);
        };
        if (drag>=0) { slider(drag,true); return; }
        auto button=[&](Rect r,char const* text,bool primary,bool hot) {
            raised(c,r,primary || hot);
            c.text(r.x,r.y+(r.h-9)/2-1,r.w,fit(c,text,r.w-6,true),outline);
        };
        auto toggle=[&](Rect r,bool enabled,std::string const& label,std::string const& hint,bool hot) {
            auto [l,t,w,h]=r;
            if (hot) c.fill(r,rowHover);
            int left=l+w-38,top=t+(h-16)/2;
            c.fill({left,top+1,30,14},outline);
            c.fill({left+1,top+2,28,12},enabled?gold.face:0xff2b2c2d);
            raised(c,{left+(enabled?14:0),top,16,16},hot);
            auto captionY=t+(h-9)/2;
            c.text(l+8,captionY-(hint.empty()?0:7),w-54,fit(c,label,w-54,true),white,-1);
            if (!hint.empty()) c.text(l+8,captionY+7,w-54,fit(c,hint,w-54,true),muted,-1);
            c.fill({l,t+h-2,w,1},groove); c.fill({l,t+h-1,w,1},rim);
        };
        int w=a.r-a.l,h=a.b-a.t;
        c.fill({0,0,a.w,a.h},0x8c000000);
        c.fill({a.l+4,a.t+4,w,h},0x59000000);
        c.fill({a.l,a.t,w,h},outline);
        c.fill({a.l+1,a.t+1,w-2,h-2},pane);
        c.fill({a.l+1,a.t+1,w-2,31},0xffe4e6e6);
        c.fill({a.l+1,a.t+32,w-2,1},0xffb1b2b5);
        c.fill({a.l+1,a.t+33,a.split-a.l-1,h-34},rail);
        c.fill({a.split,a.t+33,1,h-34},groove);
        c.fill({a.split+1,a.t+33,1,h-34},rim);
        c.text(a.l,a.t+12,w,"Punchy Moves",outline);
        button(a.cross(),"X",false,active(a.cross(),Control::Close));
        if (inGuide()) {
            auto& lesson=guide[step];
            int left=a.l+16,span=w-32;
            c.fill({a.l+1,a.t+33,w-2,h-34},pane);
            for (int i=0;i<int(guide.size());++i) {
                auto segment=a.segment(i);
                c.fill({segment.x,segment.y+4,segment.w,6},segment.contains(x,y)?white:i<=step?yellow:groove);
            }
            c.text(left,a.t+62,span,lesson.area,yellow,-1);
            c.text(left,a.t+62,span,"Step "+std::to_string(step+1)+" of 7",muted,1);
            c.text(left,a.t+85,span,lesson.title,white,-1);
            int line=a.t+107;
            auto paragraph=[&](std::string value) {
                while (c.width(value)>span) {
                    auto at=fit(c,value,span,false).rfind(' ');
                    if (at==std::string::npos) break;
                    c.text(left,line,span,value.substr(0,at),muted,-1);
                    line+=18;
                    value.erase(0,at+1);
                }
                c.text(left,line,span,fit(c,value,span,true),muted,-1);
                line+=18;
            };
            paragraph(lesson.first);
            paragraph(lesson.second);
            auto binding=[&](int which,char const* label) {
                c.text(left,line,span,label,white,-1);
                c.text(left,line,span,which<int(labels.size())?labels[which]:"Unbound",yellow,1);
                line+=18;
            };
            if (step==1) {
                binding(0,"Camera on or off");
                binding(2,"Orbit around you");
            }
            if (step==2) binding(3,"Emote wheel");
            if (step==3) binding(1,"Settings panel");
            if (lesson.link) button(a.follow(),lesson.link,false,a.follow().contains(x,y));
            button(a.skip(),"Skip guide",false,a.skip().contains(x,y));
            if (step) button(a.back(),"Back",false,a.back().contains(x,y));
            button(a.next(),step==6?"Finish":"Next",true,a.next().contains(x,y));
            return;
        }
        c.text(a.l+10,a.t+45,a.split-a.l-20,"Settings",0xffbdbdbd,-1);
        c.text(a.cx,a.t+46,a.cw,pages[int(page)],white,-1);
        c.fill({a.cx,a.t+61,a.cw,1},groove);
        c.fill({a.cx,a.t+62,a.cw,1},rim);
        for (int i=0;i<3;++i) {
            auto tab=a.nav(i);
            bool selected=int(page)==i,hot=active(tab,Control::Navigation,i);
            if (hot || selected) c.fill(tab,selected?pane:rowHover);
            if (selected) c.fill({tab.x,tab.y,3,tab.h},gold.face);
            c.text(tab.x+8,tab.y+11,tab.w-16,pages[i],selected?yellow:white,-1);
        }
        if (page==Page::Camera) {
            toggle(a.enabled(),settings.enabled,"Custom Camera","",active(a.enabled(),Control::Enabled));
            button(a.replay(),"Replay tutorial",false,active(a.replay(),Control::Replay));
            for (int i=0;i<4;++i) slider(start()+i,false);
        } else if (page==Page::Features) {
            for (int i=0;i<4;++i) {
                int index=start()+i;
                auto const& f=features[index];
                auto r=a.feature(i);
                toggle(r,settings.*f.value,f.title,f.description,active(r,Control::Feature,index));
            }
        } else {
            if (shortcuts.empty()) c.text(a.cx,a.cy+4,a.cw,"No shortcuts available",muted,-1);
            for (int i=0;i<10 && start()+i<int(shortcuts.size());++i) {
                int index=start()+i,y0=a.cy+15*i;
                int cap=std::clamp((a.cw-14)/3,72,104);
                if (i%2==0) c.fill({a.cx,y0,a.cw-14,15},0x1a000000);
                int span=a.cw-14-cap-10;
                c.text(a.cx+4,y0+3,span,fit(c,shortcuts[index].label,span,true),white,-1);
                auto left=a.cx+a.cw-14-cap;
                c.fill({left,y0+1,cap,13},outline);
                c.text(left,y0+4,cap,fit(c,labels[index],cap-6,true),yellow);
            }
            if (hasControls) button(a.bindings(),"Open ModMenuBE controls",false,active(a.bindings(),Control::Bindings));
            else {
                c.text(a.cx,a.cy+157,a.cw,"Change keys in moves.json",yellow,-1);
                c.text(a.cx,a.cy+170,a.cw,"or use ModMenuBE.",white,-1);
            }
        }
        if (maximum()) {
            c.fill(a.track(page),0xff2b2c2d);
            c.fill(thumb(),scrolling || thumb().contains(x,y)?light.face:0x99b9babd);
        }
        button(a.reset(),"Reset",false,active(a.reset(),Control::Reset));
        button(a.done(),"Done",true,active(a.done(),Control::Done));
    }
};

std::mutex lock;
Panel panel;
std::optional<Settings> pending;
std::optional<bool> pendingEnable;
ExitAction pendingAction;
std::atomic_bool requested{},editorDown{},opened{},foreground{};
void finish(bool closed) {
    if (closed && panel.close && !panel.discard) {
        pending=panel.settings;
        pendingEnable=panel.enabledChange;
        pendingAction=panel.action;
    }
    panel={}; opened=false; foreground=false;
}
} // namespace

bool visible() noexcept { return opened.load(); }
void request() noexcept { if (!visible()) requested=true; }
void reset() {
    requested=false; editorDown=false;
    std::lock_guard hold(lock);
    if (visible()) panel.cancel();
    pending.reset(); pendingEnable.reset(); pendingAction={};
}
bool key(int code,bool down,int editorKey) {
    bool toggle=editorKey>0 && code==editorKey && code!='P' && code!=0x77;
    bool repeated=toggle && editorDown.exchange(down);
    if (!opened.load() || !foreground.load()) return false;
    if (!down) return true;
    std::lock_guard hold(lock);
    if (code==27 || (toggle && !repeated)) panel.dismiss();
    else if (!toggle) panel.navigate(code);
    return true;
}
std::optional<Settings> preview() {
    std::lock_guard hold(lock);
    if (visible() && foreground.load() && !panel.discard) return panel.settings;
    return {};
}
std::optional<Settings> take(ExitAction* action) {
    std::optional<Settings> result;
    std::optional<bool> signal;
    {
        std::lock_guard hold(lock);
        result=std::exchange(pending,{});
        if (action) *action=pendingAction;
        pendingAction={};
        signal=std::exchange(pendingEnable,{});
    }
    if (signal) camera::setEnabled(0,*signal);
    return result;
}

#ifndef MOVES_EDITOR_TEST
namespace {
struct Canvas {
    MinecraftUIRenderContext& ui;
    float scale;
    static mce::Color rgb(Color c) {
        return {float((c>>16)&255)/255.f,float((c>>8)&255)/255.f,float(c&255)/255.f,1.f};
    }
    // The window uses virtual coordinates. Keep the debug text pass at
    // the same whole GUI font size as the emote wheel on compact screens.
    int width(std::string const& value) {
        if (value.empty()) return 0;
        auto const& font=ui.mDebugTextFontHandle.get().mDefaultFont.get();
        int pixels=font ? ui.getLineLength(*font,value,1.f,false) : 0;
        if (pixels<=0) pixels=int(value.size())*6;
        return int(std::ceil(float(pixels)/scale));
    }
    void fill(Rect a,Color c) {
        ui.fillRectangle(RectangleArea{a.x*scale,(a.x+a.w)*scale,a.y*scale,(a.y+a.h)*scale},
                         rgb(c),float(c>>24)/255.f);
    }
    void text(int x,int y,int span,std::string value,Color c,int side=0) {
        if (span<=0 || value.empty()) return;
        constexpr auto center=::ui::TextAlignment::Center;
        float label=std::ceil(width(value)*scale);
        float left=x*scale;
        float right=(x+span)*scale;
        float cx=side<0 ? left+label*.5f : side>0 ? right-label*.5f : (left+right)*.5f;
        float top=std::round((y+4.f)*scale-4.f);
        float half=label*.5f+2.f;
        ui.drawDebugText(RectangleArea{std::floor(cx-half),std::ceil(cx+half),top,top+12.f},
                         std::move(value),rgb(c),1.f,center,
                         TextMeasureData{1.f,0.f,false,false,false,center},CaretMeasureData{-1,false});
    }
};
std::mutex lifecycle;
std::atomic<AbstractScene*> dialog{};
std::atomic_bool closing{},installed{};
std::atomic_uint32_t active{};
struct Guard { Guard() { ++active; } ~Guard() { --active; } };
ll::event::ListenerPtr before,mouse;
bool behindHook{},exitHook{};
auto stack(IClientInstance& c) {
    return c.getSceneFactory().mUseClientInstanceStack?c.getClientSceneStack():c.getMainSceneStack();
}
LL_TYPE_INSTANCE_HOOK(Behind,ll::memory::HookPriority::Normal,UIScene,&UIScene::$renderGameBehind,bool) {
    Guard guard;
    return static_cast<AbstractScene*>(this)==dialog.load() || origin();
}
LL_TYPE_INSTANCE_HOOK(Exit,ll::memory::HookPriority::Normal,UIScene,&UIScene::$onScreenExit,
                      void,bool pop,bool transition,std::shared_ptr<AbstractScene> next) {
    Guard guard;
    auto scene=static_cast<AbstractScene*>(this);
    if (pop && dialog.compare_exchange_strong(scene,nullptr)) {
        std::lock_guard hold(lock);
        finish(closing.exchange(false));
    }
    origin(pop,transition,std::move(next));
}
void pointer(ll::event::MouseInputEvent& e) {
    Guard guard;
    if (!visible() || !foreground.load()) return;
    int action=e.actionButtonId();
    if (action==0 || action==7 || e.isCancelled()) return;
    std::lock_guard hold(lock);
    if (!e.buttonData() && action!=panel.mouseButton) return;
    e.cancel();
    if (closing.load()) return;
    auto x=float(e.x())*panel.a.pixel,y=float(e.y())*panel.a.pixel;
    if (action==1 || action==2) panel.pointer(x,y,action,e.buttonData()!=0);
    if (action==4 && e.buttonData() && x>=panel.a.cx && x<panel.a.r &&
        y>=panel.a.cy && y<panel.a.b-38) panel.scrollBy(e.buttonData()>0?-1:1);
}
void render(ll::event::BeforeUIRenderEvent& e) {
    Guard guard;
    auto scene=dialog.load();
    if (!scene) return;
    auto& ui=e.uiRenderContext();
    UIScene const& current=ui.mCurrentScene;
    if (static_cast<AbstractScene const*>(&current)!=scene) return;
    foreground=scene==stack(ui.mClient)->getTopScene();
    if (!foreground.load()) {
        std::lock_guard hold(lock);
        panel.release();
        return;
    }
    e.cancel();
    bool close=false;
    try {
        std::lock_guard hold(lock);
        auto size=e.screenView().mSize.get();
        auto data=ui.mClient.getGuiData();
        panel.layout(size.x,size.y,data->mInvGuiScale);
        auto point=e.screenView().mPointerLocationPrevious.get();
        panel.move(point.x/panel.a.scale,point.y/panel.a.scale);
        struct RestoreTextAlpha {
            MinecraftUIRenderContext& context;
            float previous;
            ~RestoreTextAlpha() { context.setTextAlpha(previous); }
        } restore{ui,ui.getTextAlpha()};
        ui.setTextAlpha(1.f);
        Canvas canvas{ui,panel.a.scale};
        panel.draw(canvas);
        ui.flushText(0.f,std::nullopt);
        close=panel.close;
    } catch (...) {
        std::lock_guard hold(lock);
        panel.cancel();
        close=true;
    }
    if (close && dialog.load()==scene && stack(ui.mClient)->getTopScene()==scene && !closing.exchange(true))
        stack(ui.mClient)->schedulePopScreen(1);
}
bool remove() {
    auto& bus=ll::event::EventBus::getInstance();
    if (before && bus.removeListener(before)) before.reset();
    if (mouse && bus.removeListener(mouse)) mouse.reset();
    if (exitHook && Exit::unhook()) exitHook=false;
    if (behindHook && Behind::unhook()) behindHook=false;
    return !before && !mouse && !exitHook && !behindHook;
}
} // namespace

void tick(LocalPlayer& player,Settings const& settings,bool enabled,Shortcuts const& shortcuts,bool showGuide,bool controls) {
    if (unsigned(player.getClientSubId())!=0 || !installed.load()) return;
    if (!enabled || !player.isAlive()) { reset(); return; }
    IClientInstance& client=player.mClient;
    if (auto scene=dialog.load()) {
        foreground=scene==stack(client)->getTopScene();
        std::optional<bool> signal;
        {
            std::lock_guard hold(lock);
            if (!foreground.load()) panel.release();
            else signal=std::exchange(panel.enabledChange,{});
        }
        if (signal) camera::setEnabled(0,*signal);
        return;
    }
    if ((!requested.exchange(false) && !showGuide) || visible()) return;
    if (!client.getMouseGrabbed() || !client.isInGameInputEnabled()) return;
    auto page=client.getSceneFactory().createCommonDialogInfoScreen("Punchy Moves","");
    if (!page) return;
    {
        std::lock_guard hold(lock);
        panel.build(settings,shortcuts,controls);
        if (showGuide) panel.showGuide(false);
        closing=false; foreground=true;
        dialog=page.get(); opened=true;
    }
    stack(client)->pushScreen(std::move(page),false);
}
bool install() {
    std::lock_guard hold(lifecycle);
    if (installed.load()) return true;
    if (!behindHook) behindHook=Behind::hook()>=0;
    if (behindHook && !exitHook) exitHook=Exit::hook()>=0;
    if (!(behindHook && exitHook)) { remove(); return false; }
    auto& bus=ll::event::EventBus::getInstance();
    if (!before) before=bus.emplaceListener<ll::event::BeforeUIRenderEvent>(render);
    if (!mouse) mouse=bus.emplaceListener<ll::event::MouseInputEvent>(pointer);
    if (!before || !mouse) { remove(); return false; }
    installed=true;
    return true;
}
bool uninstall() {
    std::lock_guard hold(lifecycle);
    installed=false;
    reset();
    if (active.load() || visible()) return false;
    return remove() && !active.load();
}
#endif
} // namespace punchy_moves::editor
