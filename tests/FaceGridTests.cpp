#include "MovesFaceGrid.h"
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace punchy_moves::face;
#define CHECK(v) do { if (!(v)) { std::cerr<<"failed line "<<__LINE__<<" "<<#v<<"\n";std::exit(1); } } while (false)
static void trials() {
    CHECK(!normalize({0,0,{}}));
    CHECK(!normalize({0xfffffff0u,123,{}}));
    CHECK(!classic("geometry.humanoid.custom",true,false,false));
    CHECK(!classic("geometry.humanoid.custom",false,true,false));
    CHECK(!classic("geometry.humanoid.custom",false,false,true));
    CHECK(!classic("geometry.custom.creature",false,false,false));
    CHECK(classic("geometry.humanoid.customSlim",false,false,false));
    CHECK(classic("geometry.humanoid.custom",false,false,false));
    Defaults d;
    CHECK(d.enabled && d.brows && d.blinking && d.glancing && d.blush && !d.tiredEyes);
    CHECK(d.intensity==1.f && d.blinkSeconds==3.6f && d.daydreamSeconds==30.f && !d.sparkles);
    CHECK(!d.effects && !d.glow && !d.overrideOthers && !d.aboveHat);
    CHECK(emission(d,11,16000,false)==0);
    d.glow=Pupils;d.nightOnly=true;
    CHECK(emission(d,0,12000,false)==0 && emission(d,0,12000,true)==1);
    CHECK(emission(d,0,12750,false)==.5f && emission(d,0,13500,false)==1);
    CHECK(emission(d,0,23250,false)==.5f && emission(d,0,-750,false)==.5f);
    d.pulse=true;
    CHECK(emission(d,11,18000,false)==1);
    CHECK(std::abs(emission(d,33,18000,false)-.45f)<1.e-6f);
    CHECK(idle(4,5,d,0).blink==0);
    d.enabled=false;
    CHECK(idle(9,250,d).drift==0);
    CHECK(detail::blink(1.8f)==1 && detail::blink(3)==1 && detail::blink(4)==.5f && detail::blink(5)==0);
    Visibility v;
    CHECK(v.eligible() && v.effects(false));
    v.own=false;
    CHECK(!v.eligible());
    v.sure=true;
    CHECK(v.eligible());
    v.distanceSquared=256;
    CHECK(v.effects(false) && !v.effects(true));
    v.distanceSquared=4096;
    CHECK(v.eligible() && !v.effects(false));
    v.distanceSquared=4097;
    CHECK(!v.eligible());
    v.distanceSquared=0;
    v.spectator=true;
    CHECK(!v.eligible());
    v.spectator=false;
    v.invisibleToPlayer=true;
    CHECK(!v.eligible());
    Grid g;
    g.height=64;g.scale=1;
    for (int y=8;y<16;++y) for (int x=8;x<16;++x) g.texels[y*64+x]=0xffc69367u;
    for (int x:{1,6}) g.texels[12*64+x+8]=0xffffffffu;
    for (int x:{2,5}) g.texels[12*64+x+8]=0xff353986u;
    auto pair=classicEyes(g);
    CHECK(pair && pair->eyes[1].pupilX==5 && pair->eyes[0].pupilX==2);
    CHECK(pair->offset(1,.1f,.2f)==0 && pair->offset(0,1.f,.2f)==0);
    CHECK(pair->offset(0,-1.f,.2f)==-1.f && pair->offset(1,1.f,.2f)==1.f);
    // A dark fringe covers the entire forehead. Pick a cheek cell from
    // below each eye instead of sampling the hair for the close animation.
    auto fringe=g;
    for (int y=8;y<12;++y) for (int x=8;x<16;++x) fringe.texels[y*64+x]=0xff292929u;
    for (int x:{0,3,4,7}) fringe.texels[12*64+8+x]=0xff994925u;
    auto lower=classicEyes(fringe);
    CHECK(lower && lower->eyes[0].lidY==5 && lower->eyes[1].lidY==5 &&
          lower->eyes[0].lidX==1 && lower->eyes[1].lidX==6);
    // A side part leaves suitable skin beside just one eye.
    auto side=g;
    for (int y=8;y<12;++y) for (int x=8;x<11;++x) side.texels[y*64+x]=0xffce7f37u;
    auto mixed=classicEyes(side);
    CHECK(mixed && mixed->eyes[0].lidX==0 && mixed->eyes[0].lidY==4 &&
          mixed->eyes[1].lidX==6 && mixed->eyes[1].lidY==3);

    g.texels[12*64+42]=0xff000000u;
    CHECK(!classicEyes(g) && classicEyes(g,false));
}
static void frames() {
    // Aggregate signals measured over 7200 quarter-ticks per synthetic actor
    // with the supplied Expressions timing classes.
    struct Trial { int actor,closed,glances; double blink,drift,strength,horizontal; };
    constexpr Trial cases[]{
        {0,500,635,310.018046,915.216007,562.882736,-53.948664},
        {1,520,253,322.408430,919.848421,229.119095,14.210240},
        {42,540,0,334.761745,907.424999,0,0},
        {-2,540,0,334.770237,909.398646,0,0},
        {169503,600,208,371.959505,898.656373,183.573975,-20.426025},
        {123456789,600,221,372.011130,880.065973,196.464783,-7.535217},
    };
    for (auto row:cases) {
        int closed{},glances{};
        double blink{},drift{},strength{},horizontal{};
        for (int k=0;k<7200;++k) {
            auto v=idle(std::uint32_t(row.actor),float(k)*.25f);
            blink+=v.blink;drift+=v.drift;strength+=v.strength;horizontal+=v.horizontal;
            closed+=v.blink>0;
            glances+=v.strength>0;
            CHECK(v.blink>=0 && v.blink<=1 && v.drift>=0 && v.drift<=.25f);
            CHECK(v.strength>=0 && v.strength<=1 && std::abs(v.horizontal)<=1);
        }
        CHECK(closed==row.closed && glances==row.glances);
        CHECK(std::abs(blink-row.blink)<.001 && std::abs(drift-row.drift)<.001);
        CHECK(std::abs(strength-row.strength)<.001 && std::abs(horizontal-row.horizontal)<.001);
    }
}

static void grids() {
    for (unsigned scale:{1u,2u,3u,4u,7u,8u,12u,16u}) for (unsigned height:{32u,64u}) {
        auto w=64*scale,h=height*scale;
        std::vector<std::uint8_t> pixels(w*h*4);
        for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
            auto i=(y*w+x)*4;
            pixels[i]=std::uint8_t(x/scale);
            pixels[i+1]=std::uint8_t(y/scale);
            pixels[i+2]=0x91;
            pixels[i+3]=0xff;
        }
        auto image=normalize({w,h,pixels});
        CHECK(image && image->scale==scale && image->height==height);
        for (unsigned y=0;y<height;++y) for (unsigned x=0;x<64;++x)
            CHECK(image->at(x,y)==(0xff000091u|(x<<16)|(y<<8)));
        CHECK(!image->at(64,0) && !image->at(0,height));
        pixels.pop_back();
        CHECK(!normalize({w,h,pixels}));
    }
    std::array<Pixel,4> ties{0xff000000u,0xffaaffffu,0xffaaffffu,0xff000000u};
    CHECK(detail::representative(ties)==0xffaaffffu);
    std::array<Pixel,4> similar{0xff112233u,0xff122333u,0xff132433u,0xffaaaaaau};
    CHECK(detail::representative(similar)==0xff122333u);
}
int main() {
    trials();
    grids();
    frames();
    std::cout<<"PASS 16 face grids and aggregate timing over 43200 samples\n";
}
