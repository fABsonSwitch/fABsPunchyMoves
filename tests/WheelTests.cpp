#define MOVES_EMOTE_TEST
#include "../src/MovesEmotes.cpp"
#include "MovesController.h"
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
using namespace punchy_moves;
using namespace punchy_moves::emotes;
struct Record {
    struct Box { Rect area; Color color; };
    std::vector<Box> shapes;
    std::vector<std::string> strings;
    int width(std::string const& s) { return int(s.size())*6; }
    void fill(Rect a,Color c) { shapes.push_back({a,c}); }
    void text(int,int,int,std::string const& s,Color) { strings.push_back(s); }
};
static unsigned checks{};
#define CHECK(a) do { ++checks; if (!(a)) { std::cerr<<"failure "<<__LINE__<<" "<<#a<<"\n"; return 1; } } while(false)
static constexpr Bindings settings{'H',0,'K',0x78};
int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
#endif
    std::ios::sync_with_stdio(false);
    std::string bytes((std::istreambuf_iterator<char>(std::cin)),{});
    auto bundle=parse(bytes);
    constexpr char const* ids[]={"hello","hello_b","cool_emote","shuuba_dance"};
    constexpr char const* clips[]={"hello_nleg","hello_nlegB","cool_emote","shuuba_dance"};
    constexpr char const* labels[]={"Hello","Hello Both Arms","Static","Shuuba Dance"};
    constexpr char const* hints[]={"H","Unbound","K","F9"};
    auto open=[&](Bindings const& inputs=settings) {
        requested=false;
        wheel.build(bundle,inputs);
        opened=true; foreground=true;
        wheel.layout(480,288,.5f);
    };
    CHECK(!visible() && take().empty());
    CHECK(!key('C',true,'C'));
    request(); CHECK(requested.load());
    open();
    CHECK(visible() && !trigger(bundle,0));
    foreground=false;
    CHECK(!key(27,true,'C') && !wheel.close);
    foreground=true;
    CHECK(key('C',true,'C') && !wheel.close);
    CHECK(key('C',false,'C') && !wheel.close);
    CHECK(key('C',true,'C') && wheel.close);
    finish(true); CHECK(!visible() && take().empty());
    CHECK(!key('C',false,'C'));
    open(); CHECK(wheel.count==5 && wheel.pages()==1);
    int centers[][2]={{240,83},{386,147},{240,211},{94,147},{240,147}};
    for (int i=0;i<5;++i) {
        auto a=wheel.tiles[i].area;
        CHECK(a.x+a.w/2==centers[i][0] && a.y+a.h/2==centers[i][1]);
        CHECK(a.w==(i<4?138:22) && a.h==(i<4?52:22));
    }
    Record record;
    wheel.x=240;wheel.y=83;
    wheel.draw(record);
    CHECK(record.shapes.front().color==0x35000000);
    CHECK(record.shapes.at(5).color==gold.face && record.shapes.at(14).color==light.face);
    CHECK(record.strings.size()==9 && record.strings.back()=="X");
    for (int i=0;i<4;++i) {
        CHECK(record.strings[i*2]==labels[i] && record.strings[i*2+1]==hints[i]);
        CHECK(wheel.entries[i].id==ids[i]);
    }
    wheel.click(20,20); CHECK(!wheel.close);
    wheel.click(240,147); CHECK(wheel.close && wheel.chosen.empty());
    finish(true); CHECK(take().empty());
    unsigned playbackTicks{};
    for (int i=0;i<4;++i) {
        open();
        wheel.click(centers[i][0]*2*wheel.pixel,centers[i][1]*2*wheel.pixel);
        CHECK(wheel.close && take().empty());
        finish(true);
        auto selection=take();
        CHECK(selection==ids[i] && take().empty());
        auto c=resolve(bundle,clips[i]);
        CHECK(c!=nullptr);
        Controller player;
        Sample s; s.emote=selection;
        auto initial=player.pose(bundle,s,1);
        CHECK(player.state().emote==clips[i] && initial.authored.any());
        s.emote.clear();
        int n=int(std::ceil(length(*c)*20));
        bool varied=false;
        for (int t=1;t<n+5;++t) {
            ++s.tick;
            auto frame=player.pose(bundle,s,1);
            CHECK(frame.authored.any());
            CHECK(frame.value==player.pose(bundle,s,1).value);
            if (t<n-1) CHECK(player.state().emote==clips[i]);
            if (t<n && frame.value!=initial.value) varied=true;
            ++playbackTicks;
        }
        CHECK(varied && player.state().emote.empty());
        CHECK(trigger(bundle,size_t(i)));
        CHECK(take()==ids[i] && take().empty());
        open();
        CHECK(key(37+(i+1)%4,true,'C'));
        CHECK(key(13,true,'C') && wheel.close);
        finish(true); CHECK(take()==ids[i]);
        open();
        wheel.activate(i); finish(false); CHECK(take().empty());
        open(); wheel.activate(i); reset(); finish(true);
        CHECK(take().empty());
        for (int block=0;block<8;++block) {
            s={}; s.emote=selection;
            switch(block) {
            case 0:s.forward=.02;break;
            case 1:s.grounded=false;break;
            case 2:s.usingItem=true;break;
            case 3:s.climbing=true;break;
            case 4:s.swimming=true;break;
            case 5:s.hurt=true;break;
            case 6:s.foreign=true;break;
            case 7:s.attack=true;break;
            }
            player.reset();
            player.pose(bundle,s,1);
            CHECK(player.state().emote.empty());
        }
    }
    CHECK(!trigger(bundle,4) && take().empty());
    open({}); CHECK(wheel.entries.front().key=="Unbound"); key(27,true,'C');
    CHECK(wheel.close); finish(true); CHECK(take().empty());
    // Synthetic copies exercise navigation and sizing without extra source clips.
    auto& entries=bundle.compat.at("emotes").at("entries");
    auto extra=entries[0]; extra["id"]="extra"; entries.push_back(extra);
    open();
    CHECK(wheel.pages()==2 && wheel.count==7);
    unsigned layouts{};
    for (int w:{160,320,480,800,1280}) for (int h:{100,145,212,230,254,320,512}) {
        wheel.layout(float(w),float(h),1.f);
        CHECK(wheel.ready && !wheel.close);
        for (int i=0;i<wheel.count;++i) {
            auto a=wheel.tiles[i].area;
            CHECK(a.x>=0 && a.y>=0 && a.x+a.w<=wheel.w && a.y+a.h<=wheel.h);
            for (int j=0;j<i;++j) {
                auto b=wheel.tiles[j].area;
                CHECK(a.x+a.w<=b.x || b.x+b.w<=a.x || a.y+a.h<=b.y || b.y+b.h<=a.y);
            }
        }
        ++layouts;
    }
    wheel.activate(5); CHECK(wheel.page==1 && !wheel.ready);
    wheel.layout(480,300,1);
    CHECK(wheel.count==4 && wheel.tiles[0].index==4);
    wheel.activate(3); CHECK(wheel.page==0); wheel.layout(480,300,1);
    key(34,true,'C'); wheel.layout(480,300,1);
    wheel.activate(0); finish(true); CHECK(take()=="extra");
    entries.clear(); open();
    CHECK(wheel.count==1);
    Record empty; wheel.draw(empty); CHECK(empty.strings.back()=="No emotes in the active pack");
    wheel.layout(32,40,1); CHECK(wheel.close);
    finish(true);
    std::cout<<"PASS "<<checks<<" assertions, "<<layouts<<" layouts, "
             <<playbackTicks<<" playback ticks, 4 real catalog entries\n";
}
