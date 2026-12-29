#define MOVES_EDITOR_TEST
#define MOVES_EMOTE_TEST
#include "../src/MovesEditor.cpp"
#include "../src/MovesEmotes.cpp"
#include "MovesController.h"
#include "MovesConfig.h"
#include <iostream>
#include <fstream>
using namespace punchy_moves;
static unsigned tests{},saves{};
#define CHECK(a) do {++tests;if (!(a)) {std::cerr<<"Failed "<<__LINE__<<" "<<#a<<"\n";return 1;}} while(false)
void punchy_moves::camera::setEnabled(unsigned,bool) {++saves;}
struct SampleEvent {
    int code{};
    bool down{},cancelled{};
    int px{},py{};
    bool textbox{};
    struct State { bool mTextboxIsFocused; };
    bool isCancelled() const {return cancelled;}
    bool isDown() const {return down;}
    int keyCode() const {return code;}
    State controller() const {return {textbox};}
    void cancel() {cancelled=true;}
    int x() const {return px;}
    int y() const {return py;}
    int actionButtonId() const {return code;}
    int buttonData() const {return down?1:0;}
};
namespace punchy_moves::settings {
std::shared_ptr<Config const> read() {
    static auto config=std::make_shared<Config const>();
    return config;
}
}
static std::array<std::atomic_bool,256> held;
static void keys(SampleEvent& e) {
#include "keys.inl"
    (void)repeated;
}
namespace punchy_moves::editor {
std::atomic_bool closing{};
void mouseTest(SampleEvent& e) {
#include "mouseEditor.inl"
}
}
namespace punchy_moves::emotes {
std::atomic_bool closing{};
void mouseTest(SampleEvent& e) {
#include "mouseEmotes.inl"
}
}
int main(int argc,char** argv) {
    if (argc!=2) return 2;
    std::ifstream input(argv[1],std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(input)),{});
    auto bank=parse(bytes);
    Bundle const* pack=&bank;
    constexpr unsigned slot=0;
    Controller controllers[1];
    auto dispatch=[&](Sample s,bool usable=true) {
#include "dispatch.inl"
        auto& c=controllers[slot];
        c.pose(*pack,s,0.f);
        c.pose(*pack,s,1.f);
        return s.emote;
    };
    Sample s;
    s.tick=5; s.actor=22;
    auto& ctl=controllers[0];
    auto openWheel=[&] {
        emotes::wheel.build(*pack,{});
        emotes::wheel.layout(480,288,.5f);
        emotes::foreground=emotes::opened=true;
    };
    auto openEditor=[] {
        editor::panel.build({},{});
        editor::panel.layout(640,350,.5f);
        editor::foreground=editor::opened=true;
    };
    CHECK(dispatch(s).empty());
    for (int i=0;i<4;++i) {
        openWheel();
        SampleEvent confirm{1,true,false};
        auto tile=emotes::wheel.tiles[i].area;
        confirm.px=2*tile.x+tile.w; confirm.py=2*tile.y+tile.h;
        auto taken=confirm; taken.cancelled=true;
        emotes::mouseTest(taken);
        CHECK(!emotes::wheel.close);
        emotes::mouseTest(confirm);
        CHECK(confirm.isCancelled() && emotes::wheel.close);
        auto target=emotes::wheel.chosen;
        CHECK(!target.empty() && dispatch(s).empty());
        emotes::finish(true);
        for (int repeated=0;repeated<4;++repeated) CHECK(dispatch(s).empty());
        ++s.tick;
        CHECK(dispatch(s)==target);
        CHECK(ctl.state().emote==emote(*pack,target)->clip->id);
        CHECK(dispatch(s).empty());
        s.forward=.03;
        ++s.tick; CHECK(dispatch(s).empty() && ctl.state().emote.empty());
        s.forward=0.;
        ++s.tick; dispatch(s);
    }
    for (bool wheel:{false,true}) {
        SampleEvent w{'W',true}; keys(w); CHECK(!w.cancelled && held['W']);
        if (wheel) openWheel(); else openEditor();
        SampleEvent release{'W',false}; keys(release); CHECK(!release.cancelled && !held['W']);
        SampleEvent mouseRelease{1,false};
        if (wheel) emotes::mouseTest(mouseRelease); else editor::mouseTest(mouseRelease);
        CHECK(!mouseRelease.cancelled);
        SampleEvent other{27,true,true}; keys(other); CHECK(!emotes::wheel.close && !editor::panel.close);
        SampleEvent inputText{27,true,false,0,0,true}; keys(inputText); CHECK(!emotes::wheel.close && !editor::panel.close);
        if (wheel) emotes::foreground=false; else editor::foreground=false;
        SampleEvent escape{27,true}; keys(escape); CHECK(!escape.cancelled && !emotes::wheel.close && !editor::panel.close);
        if (wheel) emotes::foreground=true; else editor::foreground=true;
        keys(escape); CHECK(escape.cancelled);
        if (wheel) { CHECK(emotes::wheel.close); emotes::finish(true); }
        else { CHECK(editor::panel.close); editor::finish(true); CHECK(editor::take() && !editor::take()); }
    }
    openEditor();
    auto row=editor::panel.a.slider(0);
    SampleEvent gesture{1,true,false,(row.x+10)*2,(row.y+10)*2};
    editor::mouseTest(gesture); CHECK(gesture.cancelled && editor::panel.drag==0);
    gesture.down=false;gesture.cancelled=false;gesture.px+=54;
    editor::mouseTest(gesture);
    CHECK(gesture.cancelled && editor::panel.drag==-1 && editor::preview()->horizontal>1.17);
    SampleEvent done{27,true}; keys(done); editor::finish(true);
    CHECK(editor::take()->horizontal>1.17 && !editor::take());
    openEditor(); editor::reset(); editor::finish(true); CHECK(!editor::take());
    CHECK(emotes::trigger(*pack,2));
    CHECK(dispatch(s).empty());
    emotes::reset(); ++s.tick; CHECK(dispatch(s).empty() && ctl.state().emote.empty());
    // Combat suspends outgoing poses and queued emotes together. Build
    // mode resumes with a fresh stance and needs a new emote request.
    for (int i=0;i<4;++i) {
        ctl.reset(); s={}; s.tick=20;
        CHECK(emotes::trigger(*pack,i));
        CHECK(!dispatch(s).empty() && ctl.emotePlaying());
        CHECK(emotes::trigger(*pack,(i+1)%4));
        ++s.tick; s.foreign=true;
        emotes::reset();
        CHECK(dispatch(s,false).empty() && !ctl.emotePlaying());
        CHECK(ctl.state().steps==0 && ctl.state().emote.empty());
        ++s.tick; s.foreign=false;
        CHECK(dispatch(s).empty() && !ctl.emotePlaying());
        CHECK(ctl.state().locomotion=="idle" && ctl.state().steps==1);
        ++s.tick;
        CHECK(emotes::trigger(*pack,i) && !dispatch(s).empty() && ctl.emotePlaying());
    }
    for (int gate=0;gate<10;++gate) {
        ctl.reset(); s={}; s.tick=10;
        switch (gate) {
        case 0:s.spectator=true; break;
        case 1:s.grounded=false; break;
        case 2:s.flying=true; break;
        case 3:s.usingItem=true; break;
        case 4:s.climbing=true; break;
        case 5:s.swimming=true; break;
        case 6:s.attack=true; break;
        case 7:s.hurt=true; break;
        case 8:s.mining=true; break;
        case 9:s.directionMagnitude=.055; break;
        }
        CHECK(emotes::trigger(*pack,0));
        CHECK(dispatch(s)=="hello" && ctl.state().emote.empty());
    }
    std::cout<<"PASS "<<tests<<" modal ownership, close, save and emote events using host dispatch and the supplied bundle\n";
}
