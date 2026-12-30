#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>

namespace punchy_moves::face {
using Pixel=std::uint32_t; // ARGB
struct Image {
    unsigned width{},height{};
    std::span<std::uint8_t const> rgba;
};
struct Grid {
    unsigned scale{},height{};
    std::array<Pixel,64*64> texels{};
    Pixel at(unsigned u,unsigned v) const { return u<64 && v<height?texels[v*64+u]:0; }
};
inline bool classic(std::string_view geometry,bool persona,bool animated,bool customAppearance) {
    // A static skin on the standard UV layout can also be a Marketplace skin.
    if (persona || animated || customAppearance) return false;
    return geometry=="geometry.humanoid.custom" || geometry=="geometry.humanoid.customSlim" ||
           geometry=="geometry.humanoid" || geometry=="geometry.humanoid.slim";
}
namespace detail {
inline int channel(Pixel p,int shift) { return int((p>>shift)&255); }
inline int distance2(Pixel a,Pixel b) {
    int d=0;
    for (int shift:{0,8,16}) { auto diff=channel(a,shift)-channel(b,shift);d+=diff*diff; }
    return d;
}
// Collapse a single center sample. Exact ties go to the first color to
// reach the winning count. Otherwise group nearby shades by RGB distance.
inline Pixel representative(std::span<Pixel const> pixels) {
    if (pixels.empty() || pixels.size()>64) return 0;
    if (pixels.size()==1) return pixels.front();
    unsigned best=0,opaque=0;
    Pixel winner=0;
    for (size_t i=0;i<pixels.size();++i) {
        auto color=pixels[i];
        opaque+=color>=0x80000000u;
        unsigned n=1;
        for (size_t j=0;j<i;++j) n+=color==pixels[j];
        if (n>best) { best=n;winner=color; }
    }
    if (2*best>=pixels.size()) return winner;
    struct Group { Pixel seed{};unsigned count{},a{},r{},g{},b{}; };
    std::array<Group,64> groups{};
    unsigned count=0;
    bool solid=2*opaque>=pixels.size();
    for (auto color:pixels) {
        if ((color>=0x80000000u)!=solid) continue;
        unsigned i=0;
        while (i<count && distance2(color,groups[i].seed)>=25*25) ++i;
        if (i==count) groups[count++].seed=color;
        auto& g=groups[i];
        ++g.count;
        g.a+=color>>24; g.r+=(color>>16)&255; g.g+=(color>>8)&255; g.b+=color&255;
    }
    auto const& g=*std::max_element(groups.begin(),groups.begin()+count,[](auto& a,auto& b) {
        return a.count<b.count;
    });
    auto mean=[n=g.count](unsigned value) { return (value+n/2)/n; };
    return ((g.a/g.count)<<24)|(mean(g.r)<<16)|(mean(g.g)<<8)|mean(g.b);
}
} // namespace detail

inline std::optional<Grid> normalize(Image image) {
    unsigned scale=image.width/64;
    if (!scale || scale>16 || image.width!=64*scale ||
        (image.height!=32*scale && image.height!=64*scale) ||
        image.rgba.size()!=size_t(image.width)*image.height*4) return {};
    Grid result;
    result.scale=scale;result.height=image.height/scale;
    unsigned side=scale<=2?scale:scale/2;
    unsigned pad=(scale-side)/2;
    std::array<Pixel,64> samples{};
    for (unsigned y=0;y<result.height;++y) for (unsigned x=0;x<64;++x) {
        unsigned n=0;
        for (unsigned dy=0;dy<side;++dy) for (unsigned dx=0;dx<side;++dx) {
            auto i=((scale*y+pad+dy)*image.width+(scale*x+pad+dx))*4;
            auto bytes=image.rgba.data()+i;
            samples[n++]=(Pixel(bytes[3])<<24)|(Pixel(bytes[0])<<16)|(Pixel(bytes[1])<<8)|Pixel(bytes[2]);
        }
        result.texels[y*64+x]=detail::representative({samples.data(),n});
    }
    return result;
}

struct Eye {
    int x{},y{},width{},height{},lidX{},lidY{},whiteX{},whiteY{},pupilX{},pupilWidth{};
    int side() const { return x<=3 && x+width>4?2:2*x+width<=8?0:1; }
    float shift(float requested,float margin) const {
        if (!pupilWidth) return 0;
        float lo=float(x-pupilX)-(side()==1?0:margin);
        float hi=float(x+width-pupilX-pupilWidth)+(side()==0?0:margin);
        return std::clamp(requested,lo,hi);
    }
};
struct Pair {
    std::array<Eye,2> eyes;
    float offset(size_t eye,float requested,float margin) const {
        if (eye>1 || !std::isfinite(requested) || !std::isfinite(margin) || margin<0) return 0;
        if (std::abs(requested)<.15f) return 0;
        float d=eyes[eye].shift(requested,margin);
        if ((eyes[eye].side()==0 && d>0) || (eyes[eye].side()==1 && d<0)) {
            auto opposite=eyes[1-eye].shift(requested,margin);
            return std::copysign(std::min(std::abs(d),std::abs(opposite)),d);
        }
        return d;
    }
};

namespace detail {
// Expressions' FaceFinder weights the central face more strongly than the
// hairline, then searches above each eye for a valid skin-coloured lid.
// Keep this step separate from eye detection. Hair over a recognised eye
// must not become a dark/orange eyelid as the player blinks.
inline void lids(Pair& pair, Grid const& grid,bool hat) {
    constexpr int prior[8][4]{{1,1,1,1},{1,2,2,3},{2,5,6,8},{3,7,9,16},
                              {4,7,8,20},{5,9,9,14},{5,9,8,8},{3,6,5,5}};
    auto distance=[](Pixel a,Pixel b) { return int(std::sqrt(double(distance2(a,b)))); };
    auto light=[](Pixel c) { return (channel(c,16)*299+channel(c,8)*587+channel(c,0)*114)/1000; };
    auto chroma=[](Pixel c) {
        auto r=channel(c,16),g=channel(c,8),b=channel(c,0);
        return std::max({r,g,b})-std::min({r,g,b});
    };
    auto shade=[&](Pixel a,Pixel b) {
        auto d=distance(a,b),delta=chroma(a)-chroma(b);
        return int(std::sqrt(double(d*d+2*delta*delta)));
    };
    std::array<Pixel,64> base{};
    std::array<bool,64> covered{},top{};
    std::array<int,64> wave{},weight{};
    for (int i=0;i<64;++i) {
        base[i]=grid.at(8+i%8,8+i/8);
        covered[i]=hat && grid.at(40+i%8,8+i/8)>=0x80000000u;
    }
    int tail=0;
    for (int i=0;i<8;++i) { top[i]=true;wave[tail++]=i; }
    for (int read=0;read<tail;++read) {
        int i=wave[read];
        for (int j:{i-8,i-1,i+1,i+8}) {
            if (j<0 || j>63 || top[j] || std::abs(i%8-j%8)>1 || distance(base[i],base[j])>30) continue;
            top[j]=true;
            wave[tail++]=j;
        }
    }
    for (int i=0;i<64;++i) {
        int x=i%8;
        if (base[i]>=0x80000000u)
            weight[i]=prior[i/8][std::min(x,7-x)]*(top[i]?3:5)*(covered[i]?1:4);
    }
    Pixel tone{};
    std::int64_t best=-1;
    for (Pixel c:base) {
        if (c<0x80000000u) continue;
        std::int64_t score=0;
        for (int i=0;i<64;++i) score+=weight[i]*std::max(0,40-shade(c,base[i]));
        score=score*(light(c)<32?3:5)*(chroma(c)>=20?512+light(c):512)/512;
        if (score>best || (score==best && (light(c)>light(tone) ||
            (light(c)==light(tone) && c>tone)))) {tone=c;best=score;}
    }
    int sum=0,r=0,g=0,b=0;
    for (int i=0;i<64;++i) {
        auto w=weight[i]*std::max(0,36-shade(base[i],tone));
        sum+=w;
        r+=w*channel(base[i],16);
        g+=w*channel(base[i],8);
        b+=w*channel(base[i],0);
    }
    if (!sum) return;
    tone=0xff000000u|(Pixel((r+sum/2)/sum)<<16)|(Pixel((g+sum/2)/sum)<<8)|Pixel((b+sum/2)/sum);
    auto usable=[&](int x,int y) {
        for (auto& eye:pair.eyes)
            if (x>=eye.x && x<eye.x+eye.width && y>=eye.y && y<eye.y+eye.height) return false;
        auto i=y*8+x;
        return !covered[i] && weight[i]>0 && distance(tone,base[i])<=40;
    };
    for (auto& eye:pair.eyes) {
        int center=2*eye.x+eye.width-1;
        auto inner=[&](int x){ return (eye.side()==0?2*x<center:2*x>center)?0:1; };
        int rank=999;
        for (int y=eye.y-1;y>=0 && rank==999;--y) {
            for (int x=eye.x;x<eye.x+eye.width;++x) if (usable(x,y)) {
                int cost=2*std::abs(2*x-center)+inner(x);
                if (cost<rank) { rank=cost;eye.lidX=x;eye.lidY=y; }
            }
        }
        if (rank<999) continue;
        for (int y=0;y<8;++y) for (int x=0;x<8;++x) if (usable(x,y)) {
            int cost=4*(2*std::abs(y-eye.y)+std::abs(2*x-center))+(y<eye.y?0:2)+inner(x);
            if (cost<rank) { rank=cost;eye.lidX=x;eye.lidY=y; }
        }
    }
}
} // namespace detail


// Accept just the classic symmetric front-face patterns. A front-layer
// obstruction, competing row, single eye or unconventional UV is a pass.
inline std::optional<Pair> classicEyes(Grid const& grid,bool hat=true) {
    using namespace detail;
    auto front=[&](int x,int y) { return grid.at(8+x,8+y); };
    auto covered=[&](int x,int y) { return hat && grid.at(40+x,8+y)>=0x80000000u; };
    auto white=[](Pixel p) {
        return channel(p,0)>=195 && channel(p,8)>=195 && channel(p,16)>=195;
    };
    auto valid=[&](int x,int y) { return !covered(x,y) && front(x,y)>=0x80000000u; };
    std::optional<Pair> result;
    for (int row=3;row<=5;++row) {
        int edge=white(front(0,row)) && white(front(7,row))?0:1;
        int cols=3-edge;
        if (!white(front(edge,row)) || !white(front(7-edge,row))) continue;
        bool ok=true;
        for (int x=edge;x<=2;++x) {
            if (!valid(x,row) || !valid(7-x,row) || distance2(front(x,row),front(7-x,row))>64*64)
                ok=false;
            if (x>edge && (white(front(x,row)) || white(front(7-x,row)) ||
                distance2(front(x,row),front(edge,row))<90*90 ||
                distance2(front(7-x,row),front(7-edge,row))<90*90)) ok=false;
        }
        if (!ok || white(front(3,row)) || white(front(4,row))) continue;
        if (result) {
            auto& e=result->eyes;
            if (e[0].y+1!=row || e[0].height!=1 || e[0].width!=cols) return {};
            for (auto& eye:e) { ++eye.height;eye.whiteY=row; }
            continue;
        }
        if (!valid(1,row-1) || !valid(6,row-1) ||
            distance2(front(1,row-1),front(2,row))<28*28 ||
            distance2(front(6,row-1),front(5,row))<28*28) return {};
        result=Pair{{Eye{edge,row,cols,1,1,row-1,edge,row,edge+1,cols-1},
                     Eye{5,row,cols,1,6,row-1,7-edge,row,5,cols-1}}};
    }
    if (result) detail::lids(*result,grid,hat);
    return result;
}

struct Defaults {
    bool enabled{true}, brows{true}, blinking{true}, glancing{true}, blush{true};
    bool aboveHat{}, overrideOthers{}, tiredEyes{}, sparkles{}, independentlyLit{};
    unsigned glow{},effects{};
    bool pulse{},nightOnly{};
    float glowStrength{1};
    float blinkSeconds{3.6f},daydreamSeconds{30.f},intensity{1.f};
};
enum Glow : unsigned { Whites=1,Pupils=2,Brows=4,Sparkles=8 };
enum Effect : unsigned { Bloom=1,Glare=2,Trail=4,Tracer=8 };
inline float darkness(std::int64_t worldTicks) {
    auto t=worldTicks%24000;
    if (t<0) t+=24000;
    auto fade=[](float u) { u=std::clamp(u,0.f,1.f);return u*u*(3.f-2.f*u); };
    return t>=22500?1.f-fade((float(t)-22500.f)/1500.f):fade((float(t)-12000.f)/1500.f);
}
inline float emission(Defaults const& config,float ticks,std::int64_t worldTicks,bool fixedTime) {
    if (!config.enabled || !(config.glow&15) || !std::isfinite(config.glowStrength) ||
        !std::isfinite(ticks)) return 0;
    float power=std::clamp(config.glowStrength,.1f,2.f);
    if (config.pulse) {
        double angle=double(ticks/44.f)*2.*std::numbers::pi;
        power*=.45f+.55f*float(.5+.5*std::sin(angle));
    }
    return config.nightOnly && !fixedTime?power*darkness(worldTicks):power;
}
struct Visibility {
    bool enabled{true}, spectator{}, invisibleToPlayer{}, headVisible{true}, own{true}, sure{};
    float distanceSquared{};
    bool eligible() const {
        return enabled && headVisible && !spectator && !invisibleToPlayer && (own || sure) &&
               distanceSquared>=0 && distanceSquared<=4096;
    }
    bool effects(bool invisible) const { return eligible() && !invisible && distanceSquared<=256; }
};
struct Look { float blink{},drift{},strength{},horizontal{}; };
namespace detail {
inline std::uint32_t variation(std::uint32_t actor,int cycle) {
    auto x=actor*std::uint32_t(-1640531535)+std::uint32_t(cycle)*std::uint32_t(-2048144789);
    x=(x^(x>>15))*739982445u;
    x=(x^(x>>12))*695872825u;
    return x^(x>>15);
}
inline float phase(std::uint32_t code,int period) {
    int offset=std::bit_cast<std::int32_t>(code)%period;
    return float(offset<0?period+offset:offset);
}
inline float blink(float t) {
    return t<=0 || t>=5?0:t<1.8f?t/1.8f:t<3?1:(5-t)*.5f;
}
inline float event(std::uint32_t actor,float ticks,float period) {
    period=std::max(period,12.5f);
    float time=ticks+phase(variation(actor,0),int(period));
    int cycle=int(std::floor(time/period));
    float weight=0;
    for (int i=cycle-1;i<=cycle+1;++i) {
        auto v=variation(actor,i);
        float t=time-(float(i)+.4f*(float(v&65535)/65535.f-.5f))*period;
        weight=std::max(weight,blink(t));
        if (((v>>16)&7)==0) weight=std::max(weight,blink(t-5.f-2.5f));
    }
    return weight;
}
} // namespace detail
// Age is the actor tick plus its render partial. These are raw eyelid and
// idle gaze signals, before expression priority and head rotation are applied.
inline Look idle(std::uint32_t actor,float ticks,Defaults const& config={},float pace=1) {
    using namespace detail;
    Look out{};
    if (!config.enabled || !std::isfinite(ticks) || ticks<0 || ticks>2147483648.f) return out;
    if (config.blinking && pace>0) {
        float period=config.blinkSeconds*20.f/pace;
        if (std::isfinite(period) && period<2147483648.f) out.blink=event(actor,ticks,period);
    }
    if (!config.glancing) return out;
    float drift=(ticks+phase(variation(actor,7),920))/920.f;
    out.drift=.125f*(1.f-float(std::cos(2.*std::numbers::pi*double(drift))));
    float time=ticks+phase(variation(actor^1540483477u,1),800);
    int cycle=int(std::floor(time/800.f));
    for (int i=cycle;i>=cycle-1;--i) {
        auto code=variation(actor^668265263u,i);
        float start=float(i)*800.f+200.f*(float(code&65535)/65535.f-.5f)*2.f;
        float duration=40.f+40.f*(float(code>>16)/65535.f);
        float age=time-start;
        if (age<0 || age>=duration) continue;
        out.strength=std::min({1.f,age/6.f,(duration-age)/6.f});
        float pos=std::fmod(age,62.f);
        float target=pos<26?-1.f:pos<31?-1.f+2.f*(pos-26.f)/5.f:
                     pos<57?1.f:1.f-2.f*(pos-52.f-5.f)/5.f;
        out.horizontal=target*out.strength;
        break;
    }
    return out;
}
} // namespace punchy_moves::face
