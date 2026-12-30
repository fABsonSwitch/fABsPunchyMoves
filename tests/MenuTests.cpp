#include "MovesConfig.h"
#include <atomic>
#include <cassert>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <vector>

namespace punchy_moves::camera {
unsigned switches{};
bool last{};
void setEnabled(unsigned slot,bool enabled) {
    assert(slot==0);
    ++switches;
    last=enabled;
}
}
namespace punchy_moves::settings {
namespace {
// The suite runs from an isolated temporary directory. Keep menu callbacks,
// serialization and duplicate-key handling identical to the client.
constexpr int VK_NUMPAD0=0x60,VK_F13=0x7c;
constexpr int MOVEFILE_REPLACE_EXISTING=1,MOVEFILE_WRITE_THROUGH=8;
bool MoveFileExW(std::filesystem::path const& source,std::filesystem::path const& dest,int flags) {
    assert(flags==9);
    std::filesystem::rename(source,dest);
    return true;
}
unsigned warnings{};
void warn() noexcept { ++warnings; }
#include "menu.inl"

template<class T> struct Control {
    Api::Get<T> read;
    Api::Set<T> write;
    void* data;
    T get()const{return read(data);}
    void set(T value)const{write(data,value);}
};
std::set<std::string> categories;
std::vector<std::string> order;
std::map<std::string,Control<int>> toggles;
std::map<std::string,Control<std::int64_t>> keys;
std::map<std::string,Control<double>> axes;
Api::Action persist{};
void* saveData{};
Api callbacks() {
    Api api{};
    api.beginScreen=[](Text name,Text)->int { return std::string_view(name)=="fABsPunchyMoves"; };
    api.addCategory=[](Text,Text code,Text)->int {
        order.emplace_back(code);
        return categories.emplace(code).second;
    };
    api.addBool=[](Text,Text code,Text,Text hint,Api::Get<int> get,Api::Set<int> set,void* arg)->int {
        assert(hint && *hint);
        return toggles.emplace(code,Control<int>{get,set,arg}).second;
    };
    api.addEnum=[](Text,Text code,Text,Text,Text choices,Api::Get<int64_t> get,
                   Api::Set<int64_t> set,void* arg)->int {
        assert(order.size()==1 && order.front()=="shortcuts");
        std::size_t n{};
        for (auto p=choices;*p;p+=std::char_traits<char>::length(p)+1) ++n;
        assert(n==options.codes.size());
        return keys.emplace(code,Control<int64_t>{get,set,arg}).second;
    };
    api.addFloat=[](Text,Text code,Text,Text,double low,double high,double step,Text format,
                    Api::Get<double> get,Api::Set<double> set,void* arg)->int {
        assert(low<high && step>0 && format && *format);
        assert(get(arg)>=low && get(arg)<=high);
        return axes.emplace(code,Control<double>{get,set,arg}).second;
    };
    api.setOnSave=[](Text,Api::Action fn,void* arg)->int { persist=fn;saveData=arg;return 1; };
    return api;
}
} // namespace
std::shared_ptr<Config const> read() { return current.load(); }

void testMenu() {
    path="menu-test.json";
    document=Json{{"future",{{"preserve","yes"}}},{"helloKey",0x7c},{"shoulderKey",77},{"editorKey",76}};
    auto old=decode(document);
    assert(old.keys[Shoulder]==0x24 && old.keys[Edit]==0x2d && old.keys[Hello]==0x7c);
    auto custom=decode(Json{{"shoulderKey",0x61},{"editorKey",0},{"staticKey",77},{"helloKey",76},
                            {"horizontal",.56},{"shoulderCamera",false}});
    assert(custom.keys[Shoulder]==0x61 && !custom.keys[Edit] && custom.keys[Static]==0x24 &&
           custom.keys[Hello]==0x2d && custom.camera.horizontal==.56f && !custom.camera.enabled);
    current.store(std::make_shared<Config>(decode(document)));
    assert(configure(callbacks()) && persist && registered);
    assert((order==std::vector<std::string>{"shortcuts","general","camera","cameraFeatures"}));
    assert(!old.tutorialSeenV1 && !read()->tutorialSeenV1 && !controls(nullptr,true));
    auto provider=callbacks();
    provider.openMenu=[](Text mod,int config)->int {
        return std::string_view(mod)=="fABsPunchyMoves" && config==1;
    };
    provider.size=offsetof(Api,openMenu);
    assert(!controls(&provider,true));
    provider.size=sizeof(Api);
    assert(controls(&provider,false) && controls(&provider,true));
    provider.openMenu=[](Text,int)->int{return 0;};
    assert(controls(&provider,false) && !controls(&provider,true));
    provider.openMenu=nullptr;
    assert(!controls(&provider,false));
    change([](Config& c){c.tutorialSeenV1=true;});
    assert(categories.size()==4 && toggles.size()==10 && axes.size()==6 && keys.size()==8);
    assert(keys.at("helloKey").get()>0 && keys.at("danceKey").get()==0);
    keys.at("danceKey").set(keys.at("helloKey").get());
    assert(read()->keys[Dance]==0x7c && !read()->keys[Hello]);
    auto prior=read()->keys;
    keys.at("danceKey").set(-1);
    keys.at("danceKey").set(999);
    assert(read()->keys==prior);
    for (int key:options.codes) {
        assert(Config::allowed(key));
        assert(key!=0x77 && key!=0x78 && key!=0x76 && key!='I' && key!='J' && key!='P' && key!='L' && key!='M');
    }
    for (auto const& [name,toggle]:toggles) {
        assert(toggle.get());
        toggle.set(1); // Reapplying defaults must not change the active view.
        assert(!camera::switches);
        if (name!="shoulderCamera") { toggle.set(0);assert(!toggle.get()); }
    }
    auto& shoulder=toggles.at("shoulderCamera");
    shoulder.set(0);
    assert(camera::switches==1 && !camera::last);
    shoulder.set(0);
    assert(camera::switches==1);
    shoulder.set(1);
    assert(camera::switches==2 && camera::last);
    for (auto const& field:sliders) {
        auto& axis=axes.at(field.id);
        auto value=axis.get();
        axis.set(std::numeric_limits<double>::quiet_NaN());
        axis.set(std::numeric_limits<double>::infinity());
        assert(axis.get()==value);
        axis.set(-1.e6); assert(axis.get()==field.lo);
        axis.set(1.e6); assert(axis.get()==field.hi);
        axis.set((field.hi+field.lo)*.5);
    }
    persist(saveData);
    assert(!warnings && std::filesystem::is_regular_file(path));
    std::ifstream in(path);
    Json saved;
    in>>saved;
    auto restored=decode(saved);
    assert(saved.at("shoulderKey")==0x24 && saved.at("editorKey")==0x2d);
    assert(restored.tutorialSeenV1);
    assert(saved.at("future").at("preserve")=="yes" && restored.keys==prior);
    for (auto const& option:switches) assert(restored.camera.*option.member==read()->camera.*option.member);
    for (auto const& axis:sliders) assert(restored.camera.*axis.member==read()->camera.*axis.member);
    assert(!restored.enabled && restored.camera.enabled && !restored.camera.ladderBodyLock);
    std::cout<<"PASS 10 toggles, 8 bindings, 6 sliders and menu save/reload\n";
}
} // namespace punchy_moves::settings
int main() { punchy_moves::settings::testMenu(); }
