#define MOVES_EDITOR_TEST
#include "../src/MovesEditor.cpp"
#include <iostream>
#include <limits>

using namespace punchy_moves::editor;
static unsigned commands{};
static bool commanded{};
void punchy_moves::camera::setEnabled(unsigned slot,bool on) {
    if(slot!=0) std::exit(1);
    ++commands; commanded=on;
}
struct Record {
    std::vector<Rect> rectangles;
    std::vector<std::string> labels;
    int width(std::string const& text) { return int(text.size())*6; }
    void text(int,int,int,std::string const& value,Color,int=0) { labels.push_back(value); }
    void fill(Rect r,Color) { rectangles.push_back(r); }
    bool has(std::string const& label) const { return std::find(labels.begin(),labels.end(),label)!=labels.end(); }
};
static unsigned checks{};
#define CHECK(a) do { ++checks; if (!(a)) { std::cerr<<"failure "<<__LINE__<<" "<<#a<<"\n"; return 1; } } while(false)
int main() {
    Shortcuts bindings{{"Shoulder camera",0x24},{"Camera editor",0x2d},{"Free camera",'0'},{"Emote wheel",'U'},
                       {"Hello",0},{"Hello with both arms",0},{"Static",0},{"Shuuba Dance",0}};
    auto open=[&](Settings const& settings=Settings{}) {
        panel.build(settings,bindings); panel.layout(640,350,.5f);
        opened=true; foreground=true; requested=false;
    };
    auto click=[&](Rect r,int button=1) {
        panel.pointer(float(r.x+5),float(r.y+5),button,true);
        panel.pointer(float(r.x+5),float(r.y+5),button,false);
    };
    CHECK(!visible() && !preview() && !take());
    CHECK(!key('P',true,0x2d) && !key(0x77,true,0x2d));
    CHECK(!key(0x2d,true,0x2d));
    request(); CHECK(requested.load());
    open();
    auto const& a=panel.a;
    CHECK(a.l==40 && a.t==28 && a.r==600 && a.b==322 && a.split==178 && a.cx==190 && a.cw==398);
    CHECK(visible() && preview()->enabled && preview()->horizontal==1.17f);
    CHECK(key(0x2d,true,0x2d) && !panel.close);
    CHECK(key(0x2d,false,0x2d) && !panel.close);
    CHECK(key(0x77,true,0x77) && !panel.close);
    CHECK(key('P',true,'P') && !panel.close);
    foreground=false;
    CHECK(!preview() && !key(27,true,0x2d) && !panel.close);
    foreground=true;
    CHECK(key(0x2d,true,0x2d) && panel.close);
    finish(true); CHECK(!visible() && take().has_value() && !take());
    CHECK(!key(0x2d,false,0x2d));
    open();
    Record initial; panel.draw(initial);
    CHECK(initial.has("Custom Camera") && initial.has("1.17") && initial.has("-0.11") && initial.has("2.50") && initial.has("70"));
    CHECK(initial.has("Horizontal") && initial.has("Reset") && initial.has("Done") && initial.has("Replay tutorial"));
    click(a.enabled());
    CHECK(!preview()->enabled && panel.enabledChange.has_value() && !take());
    click(a.done()); finish(true);
    CHECK(!take()->enabled && commands==1 && !commanded && !take());
    open();
    for (int i=0;i<6;++i) {
        panel.scrollBy(i>=4?1:0);
        auto const& axis=axes[i];
        auto row=a.slider(i-panel.start());
        float old=panel.settings.*axis.value;
        int button=(i%2)+1;
        panel.pointer(float(row.x+6),float(row.y+10),button,true);
        CHECK(panel.drag==i && panel.settings.*axis.value==old);
        Record isolated; panel.draw(isolated);
        CHECK(isolated.labels.size()==2 && isolated.has(axis.title) && !isolated.has("Done"));
        panel.move(float(row.x+6)+float(row.w-10)*.05f,float(row.y));
        CHECK(std::abs(panel.settings.*axis.value-std::clamp(old+.05f*(axis.hi-axis.lo),axis.lo,axis.hi))<.0001f);
        panel.move(-2000,float(row.y)); CHECK(preview().value().*axis.value==axis.lo);
        panel.move(2000,float(row.y)); CHECK(preview().value().*axis.value==axis.hi);
        panel.pointer(2000,float(row.y),button,false);
        CHECK(panel.drag<0 && !panel.mouseButton);
    }
    CHECK(panel.start()==2);
    click(a.reset()); CHECK(preview()->horizontal==1.17f && preview()->fov==70 && preview()->rotationPitch==0);
    click(a.nav(1)); CHECK(panel.page==Page::Features && panel.start()==0);
    for (int i=0;i<8;++i) {
        if (i>=4) panel.scrollBy(1);
        auto r=a.feature(i-panel.start());
        CHECK(panel.hit(float(r.x+8),float(r.y+8)).number==i);
        click(r); CHECK(!(preview().value().*features[i].value));
    }
    CHECK(panel.start()==4);
    auto bar=panel.thumb();
    panel.pointer(float(bar.x+1),float(bar.y+3),1,true);
    CHECK(panel.scrolling); panel.move(float(bar.x),0);
    CHECK(panel.start()==0); panel.pointer(float(bar.x),0,1,false); CHECK(!panel.scrolling);
    click(a.nav(2)); CHECK(panel.page==Page::Shortcuts && panel.maximum()==0);
    Record keys; panel.draw(keys);
    CHECK(keys.has("Unbound") && keys.has("Insert") && keys.has("0") && keys.has("Home") && keys.has("U"));
    CHECK(keys.has("Change keys in moves.json") && !keys.has("Open ModMenuBE controls"));
    CHECK(panel.hit(float(a.bindings().x+1),float(a.bindings().y+1)).control==Control::None);
    click(a.reset()); for (auto& f:features) CHECK(preview().value().*f.value);
    click(a.cross()); finish(true); CHECK(take()->enabled && commands==2 && commanded);
    open(); click(a.enabled()); reset(); CHECK(!preview() && panel.discard); finish(true); CHECK(!take() && commands==2);
    open(); click(a.enabled()); finish(false); CHECK(!take() && !visible());
    open();
    CHECK(key(40,true,0x2d) && panel.focus.control==Control::Enabled);
    CHECK(key(40,true,0x2d) && panel.focus.control==Control::Slider);
    CHECK(key(39,true,0x2d) && std::abs(preview()->horizontal-1.18f)<.0001f);
    for (int i=0;i<7;++i) key(40,true,0x2d);
    CHECK(panel.focus.number==5 && panel.start()==2);
    key(37,true,0x2d); CHECK(preview()->rotationPitch<0);
    key(9,true,0x2d); CHECK(panel.page==Page::Features);
    key(34,true,0x2d); CHECK(panel.start()==4);
    key(40,true,0x2d); key(13,true,0x2d); CHECK(!preview()->mapCamera);
    key(27,true,0x2d); CHECK(panel.close); finish(true);
    CHECK(!take()->mapCamera && !take());
    GuideTimer gate;
    for (int i=0;i<39;++i) CHECK(!gate.due(true,1,i));
    CHECK(!gate.due(true,1,38) && gate.ready==39);
    CHECK(!gate.due(false,1,39) && !gate.ready);
    CHECK(!gate.due(true,1,40) && !gate.due(true,2,41) && gate.ready==1);
    CHECK(!gate.due(true,2,45) && gate.ready==1);
    for (int i=46;i<84;++i) CHECK(!gate.due(true,2,i));
    CHECK(gate.due(true,2,84));
    gate.shown=true;
    for (int i=85;i<145;++i) CHECK(!gate.due(true,2,i));
    ExitAction action;
    open();
    panel.showGuide(false);
    CHECK(panel.inGuide() && panel.step==0 && !panel.close);
    CHECK(key(37,true,0x2d) && panel.step==0);
    for (int step=0;step<7;++step) {
        CHECK(panel.step==step);
        Record rec; panel.draw(rec);
        CHECK(rec.has(guide[step].title) && rec.has(step==6?"Finish":"Next") && rec.has("Skip guide"));
        if (step==1) CHECK(rec.has("Home") && rec.has("0"));
        if (step==2) CHECK(rec.has("U"));
        if (step==3) CHECK(rec.has("Insert"));
        if (step>=3) {
            CHECK(rec.has(guide[step].link));
            click(a.follow());
            CHECK(!panel.inGuide() && panel.page==(step==6?Page::Shortcuts:Page::Camera));
            click(a.done());
            CHECK(panel.inGuide() && panel.step==step && !panel.close);
        }
        if (step%2) click(a.next());
        else CHECK(key(13,true,0x2d));
    }
    CHECK(panel.close);
    finish(true);
    CHECK(take(&action) && action.tutorialSeen && !action.openControls);
    CHECK(!take(&action) && !action.tutorialSeen);
    open();
    click(a.replay()); CHECK(panel.inGuide());
    click(a.segment(5)); CHECK(panel.step==5);
    click(a.back()); CHECK(panel.step==4);
    click(a.skip()); CHECK(!panel.close && !panel.inGuide() && panel.page==Page::Camera);
    click(a.replay()); CHECK(key(27,true,0x2d) && !panel.close && !panel.inGuide());
    click(a.cross()); finish(true);
    CHECK(take(&action) && action.tutorialSeen);
    open(); panel.showGuide(false); click(a.skip()); finish(false);
    CHECK(!take(&action) && !action.tutorialSeen && !action.openControls);
    auto custom=bindings; custom[0].key=0x7c;custom[2].key=0;
    panel.build({},custom,true);panel.layout(640,350,1);
    opened=true; foreground=true;
    panel.showGuide(false);
    click(a.segment(1)); Record first;panel.draw(first);
    CHECK(first.has("F13") && first.has("Unbound") && !first.has("Home"));
    click(a.segment(6));click(a.follow());
    Record shortcut;panel.draw(shortcut);
    CHECK(shortcut.has("Open ModMenuBE controls"));
    click(a.bindings()); CHECK(panel.close);finish(true);
    CHECK(take(&action) && action.openControls && action.tutorialSeen);
    CHECK(!take(&action) && !action.openControls);
    Settings invalid;
    invalid.horizontal=std::numeric_limits<float>::quiet_NaN();
    invalid.rotationPitch=90; invalid.depth=.4f; invalid.fov=140;
    open(invalid); CHECK(preview()->horizontal==1.17f && preview()->rotationPitch==30 && preview()->depth==1 && preview()->fov==110);
    panel.layout(10,20,1); CHECK(panel.discard && panel.close); finish(true); CHECK(!take());
    bindings.push_back({"One",0}); bindings.push_back({"Two",0}); bindings.push_back({"Three",0x77});
    open(); click(a.nav(2)); CHECK(panel.maximum()==1); panel.scrollBy(1);
    Record more; panel.draw(more); CHECK(more.has("Three") && more.has("F8"));
    unsigned layouts{};
    for (int w:{160,360,412,480,600,800,1280}) for (int h:{100,160,230,260,305,400,720}) {
        panel.layout(float(w),float(h),.5f);
        CHECK(!panel.discard && panel.ready && a.h>=306 && a.w>=404);
        CHECK(a.b-a.t==294 && a.cw>=260);
        CHECK(a.replay().y+a.replay().h<a.enabled().y);
        CHECK(a.replay().x>a.cx+82);
        CHECK(a.slider(3).y+a.slider(3).h<=a.done().y-6);
        CHECK(a.feature(3).y+a.feature(3).h<=a.done().y-6);
        CHECK(a.cross().x+a.cross().w<a.r && a.reset().x+a.reset().w<a.cx);
        for (int i=0;i<3;++i) {
            click(a.nav(i)); CHECK(int(panel.page)==i);
            Record c; panel.draw(c);
            for (auto r:c.rectangles)
                CHECK(r.x>=0 && r.y>=0 && r.w>0 && r.h>0 && r.x+r.w<=a.w && r.y+r.h<=a.h);
            ++layouts;
        }
    }
    std::cout<<"PASS "<<checks<<" assertions, "<<layouts<<" page layouts, 6 adjustable axes, 8 features\n";
}
