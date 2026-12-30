#include "MovesConfig.h"
#include "ll/api/mod/NativeMod.h"
#include <Windows.h>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <vector>

namespace punchy_moves::settings {
namespace {
using Json=nlohmann::ordered_json;
using Camera=camera::Settings;
struct Option { Text id,label; bool Camera::*member; Text hint; };
Option switches[]{
    {"shoulderCamera","Shoulder camera",&Camera::enabled,"Switch between first person and your custom rear camera."},
    {"fenceCamera","Fence camera",&Camera::fenceCamera,"Adjust the framing while balancing on fences."},
    {"ladderCamera","Ladder camera",&Camera::ladderCamera,"Adjust the framing while climbing."},
    {"proximityCamera","Nearby-block camera",&Camera::proximityCamera,"Move closer when aiming at nearby blocks."},
    {"elytraCamera","Elytra camera",&Camera::elytraCamera,"Adjust the framing during elytra flight."},
    {"mapCamera","Map camera",&Camera::mapCamera,"Frame the held map when looking down."},
    {"bowAndCrossbowCameraFix","Bow and crossbow camera",&Camera::bowAndCrossbowCameraFix,
     "Adjust the framing for bows, crossbows and throwables."},
    {"spearAndTridentCameraFix","Spear and trident camera",&Camera::spearAndTridentCameraFix,
     "Adjust the framing when using spears and tridents."},
    {"ladderBodyLock","Face the ladder",&Camera::ladderBodyLock,"Keep the body facing the wall while climbing."}
};
struct Range { Text id; float Camera::*member; float lo,hi; Text label,hint; double step; Text format; };
Range sliders[]{
    {"horizontal",&Camera::horizontal,-2,2,"Horizontal","Move the camera left or right in blocks.",.01,"%.2f"},
    {"vertical",&Camera::vertical,-1.5f,2,"Vertical","Move the camera up or down in blocks.",.01,"%.2f"},
    {"depth",&Camera::depth,1,8,"Depth","Set the distance behind the player in blocks.",.01,"%.2f"},
    {"fov",&Camera::fov,30,110,"Field of view","Set the camera's field of view in degrees.",1,"%.0f"},
    {"rotationYaw",&Camera::rotationYaw,-30,30,"Horizontal rotation","Turn the view left or right in degrees.",.1,"%.1f"},
    {"rotationPitch",&Camera::rotationPitch,-30,30,"Vertical rotation","Tilt the view up or down in degrees.",.1,"%.1f"}
};
std::mutex lock;
std::filesystem::path path;
std::atomic<std::shared_ptr<Config const>> current{std::make_shared<Config>()};
Json document=Json::object();
void clamp(Camera& value) {
    for (auto const& r:sliders) {
        float& f=value.*r.member;
        f=std::isfinite(f)?std::clamp(f,r.lo,r.hi):Camera{}.*r.member;
    }
}
Config decode(Json const& doc) {
    if (!doc.is_object()) throw std::invalid_argument("Invalid settings");
    Config c;
    c.enabled=doc.value("enabled",true);
    c.tutorialSeenV1=doc.value("tutorialSeenV1",false);
    for (auto const& s:switches) c.camera.*s.member=doc.value(s.id,c.camera.*s.member);
    for (auto const& r:sliders) c.camera.*r.member=doc.value(r.id,c.camera.*r.member);
    clamp(c.camera);
    for (std::size_t i=0;i<Count;++i) if (doc.contains(names[i])) {
        auto key=Config::migrate(doc.at(names[i]).get<int>());
        if (Config::allowed(key)) c.assign(i,key);
    }
    return c;
}
void write() {
    auto c=current.load();
    auto next=document;
    next["enabled"]=c->enabled;
    next["tutorialSeenV1"]=c->tutorialSeenV1;
    for (auto const& s:switches) next[s.id]=c->camera.*s.member;
    for (auto const& r:sliders) next[r.id]=c->camera.*r.member;
    for (std::size_t i=0;i<Count;++i) next[names[i]]=c->keys[i];
    auto temp=path;
    temp+=".tmp";
    std::ofstream f;
    f.exceptions(std::ios::badbit|std::ios::failbit);
    f.open(temp,std::ios::binary|std::ios::trunc);
    f<<next.dump(2)<<'\n';
    f.close();
    if (!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        throw std::runtime_error("Cannot replace Moves settings");
    document=std::move(next);
}
void warn() noexcept {
    try { ll::mod::NativeMod::current()->getLogger().warn("Unable to save Moves settings. Check the mod configuration folder."); }
    catch (...) {}
}
void save(void*) noexcept {
    try { std::lock_guard guard(lock); write(); }
    catch (...) { warn(); }
}
template<class F> void change(F&& edit,bool persist=false) noexcept {
    try {
        std::lock_guard guard(lock);
        auto copy=std::make_shared<Config>(*read());
        edit(*copy);
        current.store(std::move(copy));
        if (persist) write();
    } catch (...) { warn(); }
}

struct Api {
    using Action=void(*)(void*);
    template<class T> using Get=T(*)(void*);
    template<class T> using Set=void(*)(void*,T);
    uint32_t version,size;
    int (*beginScreen)(Text,Text);
    int (*addCategory)(Text,Text,Text);
    int (*addHeader)(Text,Text);
    int (*addBool)(Text,Text,Text,Text,Get<int>,Set<int>,void*);
    int (*addInt)(Text,Text,Text,Text,int64_t,int64_t,Get<int64_t>,Set<int64_t>,void*);
    int (*addFloat)(Text,Text,Text,Text,double,double,double,Text,Get<double>,Set<double>,void*);
    int (*addString)(Text,Text,Text,Text,uint32_t,void(*)(void*,char*,uint32_t),Set<Text>,void*);
    int (*addEnum)(Text,Text,Text,Text,Text,Get<int64_t>,Set<int64_t>,void*);
    int (*addButton)(Text,Text,Text,Text,Action,void*);
    int (*setOnSave)(Text,Action,void*);
    int (*setExternalScreen)(Text,Action,void*);
    int (*setMetadata)(Text,Text);
    int (*unregister)(Text);
    int (*openMenu)(Text,int);
};
struct Menu {
    HMODULE dll{};
    Api const* get() {
        if (!GetModuleHandleExW(0,L"ModMenuBE.dll",&dll)) return nullptr;
        auto query=reinterpret_cast<Api const*(*)(uint32_t)>(GetProcAddress(dll,"ModMenu_GetApi"));
        auto api=query?query(1):nullptr;
        return api && api->version && api->size>=offsetof(Api,openMenu) && api->unregister ? api : nullptr;
    }
    ~Menu() { if (dll) FreeLibrary(dll); }
};
constexpr Text id="fABsPunchyMoves";
std::atomic_bool registered{};
bool controls(Api const* api,bool open) {
    return registered && api && api->size>=sizeof(Api) && api->openMenu &&
        (!open || api->openMenu(id,1)!=0);
}
struct Options {
    std::array<std::size_t,Count> indexes{};
    std::vector<int> codes;
    std::string choices;
    Options() {
        auto add=[&](int key,std::string const& label) { codes.push_back(key);choices+=label;choices+='\0'; };
        add(0,"Unbound");
        add(Config::shoulderDefault,"Home");
        add(Config::editorDefault,"Insert");
        for (auto k:{'0','U'}) add(k,std::string(1,k));
        for (int i=0;i<10;++i) add(VK_NUMPAD0+i,"Numpad "+std::to_string(i));
        for (int i=0;i<12;++i) add(VK_F13+i,"F"+std::to_string(13+i));
        for (std::size_t i=0;i<Count;++i) indexes[i]=i;
    }
} options;
int64_t getKey(void* p) {
    auto key=read()->keys[*static_cast<std::size_t*>(p)];
    auto const& c=options.codes;
    auto it=std::find(c.begin(),c.end(),key);
    return it==c.end()?0:it-c.begin();
}
void setKey(void* p,int64_t index) {
    if (index<0 || std::size_t(index)>=options.codes.size()) return;
    change([&](Config& cfg){ cfg.assign(*static_cast<std::size_t*>(p),options.codes[std::size_t(index)]); });
}
int getFeature(void* p) {
    auto const& field=*static_cast<Option const*>(p);
    return read()->camera.*field.member;
}
void setFeature(void* p,int value) {
    auto const& field=*static_cast<Option const*>(p);
    bool switchView=false;
    change([&](Config& c) {
        bool& saved=c.camera.*field.member;
        switchView=field.member==&Camera::enabled && saved!=(value!=0);
        saved=value!=0;
    });
    // Only explicit toggles change perspective. Reapplying an unchanged
    // preference must not override the player's manual F5 selection.
    if (switchView) camera::setEnabled(0,value!=0);
}
double getAxis(void* p) {
    return read()->camera.*static_cast<Range const*>(p)->member;
}
void setAxis(void* p,double value) {
    if (!std::isfinite(value)) return;
    auto const& axis=*static_cast<Range const*>(p);
    change([&](Config& c) {
        c.camera.*axis.member=float(std::clamp(value,double(axis.lo),double(axis.hi)));
    });
}
bool cameraOptions(Api const& api) {
    auto toggle=[&](Option& feature) {
        return api.addBool(id,feature.id,feature.label,feature.hint,getFeature,setFeature,&feature)!=0;
    };
    if (!api.addCategory(id,"camera","Camera") || !toggle(switches[0])) return false;
    if (api.addFloat) for (auto& a:sliders)
        if (!api.addFloat(id,a.id,a.label,a.hint,a.lo,a.hi,a.step,a.format,getAxis,setAxis,&a)) return false;
    if (!api.addCategory(id,"cameraFeatures","Camera features")) return false;
    for (auto& feature:switches)
        if (feature.member!=&Camera::enabled && !toggle(feature)) return false;
    return true;
}
bool configure(Api const& api) {
    if (!api.beginScreen || !api.addCategory || !api.addBool || !api.addEnum || !api.setOnSave ||
        !api.beginScreen(id,"fABs Punchy! Moves")) return false;
    registered=true;
    // ModMenuBE opens the first category when the tutorial links to controls.
    if (!api.addCategory(id,"shortcuts","Controls")) return false;
    for (std::size_t i=0;i<Count;++i) if (!api.addEnum(id,names[i],labels[i],
        "Choose Unbound to clear or a used key to swap. Full Keyboard Gameplay reserves Numpad 1-9 for looking around.",
        options.choices.c_str(),getKey,setKey,&options.indexes[i])) return false;
    if (!api.addCategory(id,"general","Animations") ||
        !api.addBool(id,"enabled","Enable Punchy! Moves","Play third-person animations outside Epic Fight combat.",
            [](void*)->int{return read()->enabled;},
            [](void*,int v){change([=](Config& c){c.enabled=v!=0;});},nullptr)) return false;
    return cameraOptions(api) && api.setOnSave(id,save,nullptr)!=0;
}
} // namespace

std::shared_ptr<Config const> read() { return current.load(); }
void update(camera::Settings const& value,bool tutorialSeen) {
    change([&](Config& c) {
        c.camera=value;
        clamp(c.camera);
        c.tutorialSeenV1|=tutorialSeen;
    },true);
}
bool controlsAvailable() {
    Menu menu;
    return controls(menu.get(),false);
}
bool openControls() {
    Menu menu;
    return controls(menu.get(),true);
}
bool start(std::filesystem::path const& dir) {
    try {
        std::filesystem::create_directories(dir);
        path=dir/"moves.json";
        bool existing=std::filesystem::exists(path);
        document=Json::object();
        if (existing) {
            if (std::filesystem::file_size(path)>65536) return false;
            std::ifstream f(path);
            f>>document;
        }
        current.store(std::make_shared<Config>(decode(document)));
        bool migrated=false;
        for (auto name:names) if (document.contains(name)) {
            int key=document.at(name).get<int>();
            migrated|=Config::migrate(key)!=key;
        }
        if (!existing) write();
        else if (migrated) save(nullptr);
        Menu menu;
        if (auto api=menu.get(); api && !configure(*api)) {
            if (registered && api->unregister(id)) registered=false;
            if (registered) return false;
            ll::mod::NativeMod::current()->getLogger().warn("ModMenuBE controls unavailable. Use moves.json.");
        }
        return true;
    } catch (...) { return false; }
}
bool stop() {
    if (!registered) return true;
    Menu menu;
    auto api=menu.get();
    if (menu.dll && (!api || !api->unregister(id))) return false;
    registered=false;
    return true;
}
} // namespace punchy_moves::settings
