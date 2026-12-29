#include "MovesEmotes.h"
#include "MovesActions.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <utility>

#ifndef MOVES_EMOTE_TEST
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

namespace punchy_moves::emotes {
namespace {
struct Entry { std::string id,label,key; };
using Color=std::uint32_t;
struct Rect {
    int x{},y{},w{},h{};
    bool contains(float px,float py) const {
        return px>=x && py>=y && px<x+w && py<y+h;
    }
};
struct Tile { Rect area; int index{}; };
constexpr int closeIndex=-1,backIndex=-2,nextIndex=-3;
constexpr Color outline=0xff1e1e1f, white=0xffffffff;
struct Bevel { Color face,highlight,shine,depth; };
constexpr Bevel light{0xffd0d1d4,0xffecedee,0xfff7f7f9,0xff58585a};
constexpr Bevel gold{0xfff2b01e,0xffffd866,0xffffe8a3,0xff7a5207};
template<class Canvas>
void raised(Canvas& c,Rect a,bool active) {
    auto [x,y,w,h]=a;
    auto b=active?gold:light;
    for (int i:{4,2}) c.fill({x+i,y+i,w,h},0x59000000);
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
#ifndef MOVES_EMOTE_TEST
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

Document const* catalog(Bundle const& b) {
    auto emotes=detail::find(b.compat,"emotes");
    auto entries=emotes?detail::find(*emotes,"entries"):nullptr;
    return entries && entries->is_array()?entries:nullptr;
}
std::optional<Entry> locate(Bundle const& b,std::size_t index,int key) {
    auto entries=catalog(b);
    if (!entries || index>=entries->size()) return {};
    auto const& node=entries->at(index);
    auto id=detail::find(node,"id");
    auto clip=detail::find(node,"animation");
    if (!id || !id->is_string() || !clip || !clip->is_string() ||
        !resolve(b,clip->get_ref<std::string const&>())) return {};
    std::string name=id->get<std::string>();
    if (name.empty()) return {};
    auto label=detail::find(node,"display_name");
    return Entry{name,label && label->is_string()?label->get<std::string>():name,keyName(key)};
}

struct Wheel {
    std::vector<Entry> entries;
    std::array<Tile,7> tiles{};
    int count{},page{},focus{-1},w{},h{};
    float scale{1.f},pixel{1.f},x{-1.f},y{-1.f};
    bool close{},ready{};
    std::string chosen;
    int pages() const { return std::max(1,(int(entries.size())+3)/4); }
    void build(Bundle const& b,Bindings const& bindings) {
        *this=Wheel{};
        auto list=catalog(b);
        if (!list) return;
        for (size_t i=0;i<list->size();++i) {
            auto e=locate(b,i,i<bindings.size()?bindings[i]:0);
            if (e) entries.push_back(std::move(*e));
        }
    }
    void layout(float width,float height,float inverseGui) {
        if (!std::isfinite(width) || !std::isfinite(height) || !std::isfinite(inverseGui) ||
            width<100 || height<80 || width>65536 || height>65536 || inverseGui<=0) {
            cancel(); return;
        }
        // Preserve Java GUI units on a normal viewport. Give compact Bedrock
        // windows enough space for the key plates and page buttons.
        scale=std::min({1.f,width/320.f,height/(pages()>1?264.f:212.f)});
        pixel=inverseGui/scale;
        w=int(width/scale); h=int(height/scale);
        int cx=w/2,cy=h/2+3;
        int tw=std::min(138,(w-36)/3),th=std::clamp((h-100)/3,34,52);
        int dx=tw+8,dy=th+12;
        count=0;
        int starts=page*4;
        for (int i=0;i<4 && starts+i<int(entries.size());++i) {
            int px=cx+(i==1?dx:i==3?-dx:0),py=cy+(i==2?dy:i==0?-dy:0);
            tiles[count++]={{px-tw/2,py-th/2,tw,th},starts+i};
        }
        tiles[count++]={{cx-11,cy-11,22,22},closeIndex};
        if (pages()>1) {
            tiles[count++]={{cx-76,h-32,28,22},backIndex};
            tiles[count++]={{cx+48,h-32,28,22},nextIndex};
        }
        if (focus>=count) focus=-1;
        ready=true;
    }
    void cancel() { close=true; chosen.clear(); }
    void pageBy(int by) {
        if (pages()<2 || close) return;
        page=(page+pages()+by)%pages(); focus=-1; ready=false;
    }
    void activate(int i) {
        if (!ready || close || i<0 || i>=count) return;
        int index=tiles[i].index;
        if (index==backIndex || index==nextIndex) pageBy(index==backIndex?-1:1);
        else {
            if (index>=0) chosen=entries[index].id;
            close=true;
        }
    }
    void click(float px,float py) {
        if (!ready || close) return;
        for (int i=0;i<count;++i) if (tiles[i].area.contains(px,py)) { activate(i); return; }
    }
    void navigate(int code) {
        if (!ready || close) return;
        if (code==13 || code==32) activate(focus);
        else if (code==9) focus=(focus+1)%count;
        else if (code==33 || code==34) pageBy(code==33?-1:1);
        else if (code>=37 && code<=40) {
            // Arrow keys choose the tile in the corresponding direction.
            int direction=(code-38+4)%4;
            for (int i=0;i<count;++i) if (tiles[i].index==page*4+direction) focus=i;
        }
    }
    template<class Canvas>
    void draw(Canvas& c) const {
        if (!ready) return;
        c.fill({0,0,w,h},0x35000000);
        for (int i=0;i<count;++i) {
            auto [a,index]=tiles[i];
            bool hot=i==focus || a.contains(x,y);
            raised(c,a,hot);
            auto ink=hot?0xff1b1405u:outline;
            if (index<0) {
                c.text(a.x,a.y+(a.h-9)/2-1,a.w,index==closeIndex?"X":index==backIndex?"<":">",ink);
                continue;
            }
            auto const& entry=entries[index];
            c.text(a.x,a.y+7,a.w,fit(c,entry.label,a.w-12,true),ink);
            auto shortcut=fit(c,entry.key,a.w-26,false);
            int width=std::max(20,c.width(shortcut)+10);
            int left=a.x+(a.w-width)/2,top=a.y+a.h-21;
            c.fill({left,top,width,13},outline);
            c.fill({left+1,top+1,width-2,11},hot?gold.depth:0xff1f2021);
            c.text(left,top+3,width,shortcut,white);
        }
        if (pages()>1) c.text(w/2-44,h-25,88,std::to_string(page+1)+" / "+std::to_string(pages()),white);
        if (entries.empty()) c.text(0,h/2+28,w,"No emotes in the active pack",white);
    }
};

std::mutex lock;
Wheel wheel;
std::string pending;
std::atomic_bool requested{},wheelDown{},opened{},foreground{};
bool processKey(int code,bool down,int wheelKey) {
    bool toggle=wheelKey>0 && code==wheelKey;
    bool repeated=toggle && wheelDown.exchange(down);
    if (!opened.load() || !foreground.load()) return false;
    if (!down) return true;
    std::lock_guard guard(lock);
    if (code==27 || (toggle && !repeated)) wheel.cancel();
    else if (!toggle) wheel.navigate(code);
    return true;
}
void finish(bool accepted) {
    if (accepted && wheel.close && !wheel.chosen.empty()) pending=std::move(wheel.chosen);
    wheel={};
    opened=false; foreground=false;
}
} // namespace
bool visible() noexcept { return opened.load(); }
void request() noexcept { if (!visible()) requested=true; }
bool key(int code,bool down,int wheelKey) { return processKey(code,down,wheelKey); }
void reset() {
    requested=false; wheelDown=false;
    std::lock_guard guard(lock);
    pending.clear();
    if (opened.load()) wheel.cancel();
}
bool trigger(Bundle const& b,std::size_t index) {
    auto e=locate(b,index,0);
    if (!e) return false;
    std::lock_guard guard(lock);
    if (opened.load() || requested.load()) return false;
    pending=std::move(e->id);
    return true;
}
std::string take() {
    std::lock_guard guard(lock);
    if (opened.load()) return {};
    return std::exchange(pending,{});
}

#ifndef MOVES_EMOTE_TEST
namespace {
struct Canvas {
    MinecraftUIRenderContext& ui;
    float scale;
    static mce::Color rgb(Color c) {
        return {float((c>>16)&255)/255.f,float((c>>8)&255)/255.f,float(c&255)/255.f,1.f};
    }
    int width(std::string const& value) {
        if (value.empty()) return 0;
        auto const& font=ui.mDebugTextFontHandle.get().mDefaultFont.get();
        if (font) {
            int measured=ui.getLineLength(*font,value,1.f,false);
            if (measured>0) return measured;
        }
        return int(value.size())*6;
    }
    void fill(Rect a,Color c) {
        ui.fillRectangle(RectangleArea{a.x*scale,(a.x+a.w)*scale,a.y*scale,(a.y+a.h)*scale},
                         rgb(c),float(c>>24)/255.f);
    }
    void text(int x,int y,int width,std::string value,Color c) {
        constexpr auto center=::ui::TextAlignment::Center;
        ui.drawDebugText(RectangleArea{x*scale,(x+width)*scale,y*scale,(y+11)*scale},
                         std::move(value),rgb(c),1.f,center,
                         TextMeasureData{scale,0.f,false,false,false,center},CaretMeasureData{-1,false});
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
    if (action==0 || action==7 || !e.buttonData() || e.isCancelled()) return;
    e.cancel();
    if (closing.load()) return;
    std::lock_guard hold(lock);
    if (action==1) wheel.click(e.x()*wheel.pixel,e.y()*wheel.pixel);
}
void render(ll::event::BeforeUIRenderEvent& e) {
    Guard guard;
    auto scene=dialog.load();
    if (!scene) return;
    auto& ui=e.uiRenderContext();
    UIScene const& current=ui.mCurrentScene;
    if (static_cast<AbstractScene const*>(&current)!=scene) return;
    foreground=scene==stack(ui.mClient)->getTopScene();
    if (!foreground.load()) return;
    e.cancel();
    bool close=false;
    try {
        std::lock_guard hold(lock);
        auto size=e.screenView().mSize.get();
        auto data=ui.mClient.getGuiData();
        wheel.layout(size.x,size.y,data->mInvGuiScale);
        auto point=e.screenView().mPointerLocationPrevious.get();
        wheel.x=point.x/wheel.scale;
        wheel.y=point.y/wheel.scale;
        Canvas canvas{ui,wheel.scale};
        wheel.draw(canvas);
        ui.flushText(0.f,std::nullopt);
        close=wheel.close;
    } catch (...) {
        std::lock_guard hold(lock);
        wheel.cancel();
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

void tick(LocalPlayer& player,Bundle const& b,bool enabled,Bindings const& bindings) {
    if (unsigned(player.getClientSubId())!=0 || !installed.load()) return;
    if (!enabled || !player.isAlive()) { reset(); return; }
    IClientInstance& client=player.mClient;
    if (auto scene=dialog.load()) {
        foreground=scene==stack(client)->getTopScene();
        return;
    }
    if (!requested.exchange(false) || visible()) return;
    if (!client.getMouseGrabbed() || !client.isInGameInputEnabled()) return;
    auto page=client.getSceneFactory().createCommonDialogInfoScreen("Punchy Emotes","");
    if (!page) return;
    {
        std::lock_guard hold(lock);
        wheel.build(b,bindings);
        pending.clear();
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
} // namespace punchy_moves::emotes
