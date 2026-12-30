#define MOVES_EDITOR_TEST
#include "../src/MovesEditor.cpp"
#include <cmath>
#include <iostream>
#include <cassert>

void punchy_moves::camera::setEnabled(unsigned,bool) {}
namespace mce { struct Color {float r,g,b,a;}; }
namespace ui { enum class TextAlignment { Left,Right,Center }; }
struct RectangleArea {float left,right,top,bottom;};
struct TextMeasureData {float fontSize,linePadding; bool shadow,symbol,hyphen; ui::TextAlignment align;};
struct CaretMeasureData {int offset;bool active;};
struct FakeFont {
    int f{};
    bool fallback{};
    int* get() { return fallback?nullptr:&f; }
};
struct FakeHandle {
    FakeFont mDefaultFont;
    FakeHandle& get() { return *this; }
};
struct MinecraftUIRenderContext {
    float w{},h{},textAlpha{};
    size_t count{};
    bool replay{},controls{};
    FakeHandle mDebugTextFontHandle;
    float getTextAlpha() const {return textAlpha;}
    void setTextAlpha(float value) {textAlpha=value;}
    void flushText(float,std::optional<float>) const { assert(count>0 && textAlpha==1); }
    int getLineLength(int&,std::string const& s,float size,bool) const { return int(s.size()*6*size); }
    void fillRectangle(RectangleArea,mce::Color,float) const {}
    void drawDebugText(RectangleArea r,std::string label,mce::Color c,float alpha,ui::TextAlignment align,
                       TextMeasureData d,CaretMeasureData) {
        assert(d.fontSize==1 && align==ui::TextAlignment::Center && align==d.align);
        assert(c.a==1 && alpha==1 && textAlpha==1 && !label.empty());
        assert(r.bottom-r.top==12 && r.left==std::round(r.left) && r.top==std::round(r.top));
        assert(r.right-r.left>=float(label.size()*6));
        if (r.left<0 || r.top<0 || r.bottom>h || r.right>w) {
            std::cerr<<"Overflow "<<label<<" "<<r.left<<"/"<<r.right<<" y="<<r.top<<"/"<<r.bottom<<" window "<<w<<"/"<<h<<"\n";
            std::exit(1);
        }
        replay|=label=="Replay tutorial";
        controls|=label=="Open ModMenuBE controls";
        ++count;
    }
};
namespace punchy_moves::editor {
namespace {
#include "ActualCanvas.inl"
}
}
int main() {
    using namespace punchy_moves::editor;
    size_t cases{},labels{};
    Shortcuts keys{{"Shoulder camera",0x24},{"Camera editor",0x2d},{"Free camera",'0'},{"Emote wheel",'U'},
        {"Hello",0},{"Hello with both arms",0},{"Static",0},{"Shuuba Dance",0}};
    panel.build({},keys);
    for (auto width:{404,480,640,720,900})
    for (auto height:{208,216,232,244,265,288,306,350})
    for (bool fallback:{false,true})
    for (auto page:{Page::Camera,Page::Features,Page::Shortcuts})
    for (auto inherited:{0.f,.25f,1.f}) {
        panel.layout(float(width),float(height),1);
        panel.page=page;
        MinecraftUIRenderContext context{};
        context.w=float(width); context.h=float(height);
        context.mDebugTextFontHandle.mDefaultFont.fallback=fallback;
        context.setTextAlpha(inherited);
        drawActual(context);
        assert(context.getTextAlpha()==inherited);
        assert(context.count>10);
        labels+=context.count;
        ++cases;
        if (page==Page::Camera) {
            assert(context.replay);
            panel.showGuide(true);
            for (int n=0;n<7;++n) {
                context.count=0;
                panel.step=n;
                drawActual(context);
                assert(context.getTextAlpha()==inherited && context.count>=9);
                labels+=context.count;
                ++cases;
            }
            panel.dismiss();
        }
        if (page==Page::Shortcuts) {
            panel.hasControls=true;
            context.count=0;
            drawActual(context);
            assert(context.getTextAlpha()==inherited && context.count>10 && context.controls);
            labels+=context.count;
            ++cases;
            panel.hasControls=false;
        }
    }
    finish(false);
    std::cout<<"PASS "<<cases<<" simulated canvas calls, "<<labels<<" text rectangles including measured and fallback widths\n";
}
