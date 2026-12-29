#pragma once
#include "MovesSample.h"
#include <atomic>
#include <mutex>

namespace punchy_moves::events {
inline std::string_view group(std::string_view id) {
    if (!id.starts_with("minecraft:")) return {};
    auto k=id.substr(10);
    if (k=="snowball" || k=="egg" || k=="blue_egg" || k=="brown_egg" || k=="ender_pearl" ||
        k=="experience_bottle" || k=="splash_potion" || k=="lingering_potion" || k=="wind_charge") return "THROWABLE";
    if (k=="firework_rocket" || k=="fireworks" || k=="firework_rockets") return "FIREWORK";
    if (k=="shears") return "SHEARS";
    if (k=="flint_and_steel") return "FLINT";
    if (k=="bucket") return "EMPTY_BUCKET";
    if (k!="milk_bucket" && k.ends_with("_bucket")) return "FILLED_BUCKET";
    return {};
}

struct User {
    std::uint64_t actor{};
    std::uintptr_t level{};
    int dimension{},slot{};
    bool operator==(User const&) const=default;
};
struct Edge {
    User user;
    int tick{},aux{};
    std::string id;
    bool left{},occupied{},last{};
    bool matches(User now,int stamp,std::string_view held,int data) const {
        if (left) now.slot=user.slot;
        auto age=std::int64_t(stamp)-tick;
        if (!user.actor || !user.level || user!=now || age<0 || age>3) return false;
        auto kind=group(id);
        if (id==held) return data==aux || kind=="SHEARS" || kind=="FLINT" || id=="minecraft:shield";
        if (id=="minecraft:shield") return held.empty();
        if (kind=="THROWABLE" || kind=="FIREWORK") return last && held.empty();
        if (kind=="EMPTY_BUCKET") return group(held)=="FILLED_BUCKET" || held=="minecraft:milk_bucket";
        if (kind=="FILLED_BUCKET") return group(held)=="EMPTY_BUCKET";
        return false;
    }
};
// The packet path can confirm a locally owned Creative projectile even when
// the native GameMode call reports no stack change. No raw actor is retained.
struct Queue {
    struct Lane { Edge item,shield,shot; };
    std::array<Lane,4> lanes;
    std::mutex mutex;
    std::atomic<unsigned> awaiting{};
    void record(unsigned slot,Edge event,bool accepted,bool creative=false) {
        if (slot>=lanes.size() || !event.user.actor || event.tick<0) return;
        std::lock_guard guard(mutex);
        auto& lane=lanes[slot];
        if (event.id=="minecraft:shield") {
            if (accepted) lane.shield=std::move(event);
            return;
        }
        auto kind=group(event.id);
        if (kind.empty()) return;
        if (accepted) {
            lane.item=std::move(event);
            lane.shot={};awaiting.fetch_and(~(1u<<slot));
        } else if (creative && (kind=="THROWABLE" || kind=="FIREWORK") &&
                   !(event.user==lane.item.user && event.tick==lane.item.tick)) {
            lane.shot=std::move(event);
            awaiting.fetch_or(1u<<slot);
        }
    }
    void confirm(unsigned slot,User user,int tick,std::string_view projectile) {
        if (slot>=lanes.size() || !(awaiting.load()&(1u<<slot))) return;
        std::lock_guard guard(mutex);
        auto& lane=lanes[slot];
        auto& shot=lane.shot;
        if (shot.id!=projectile && !(projectile=="minecraft:egg" &&
             (shot.id=="minecraft:brown_egg" || shot.id=="minecraft:blue_egg")) &&
             !(projectile=="minecraft:firework_rocket" && group(shot.id)=="FIREWORK")) return;
        if (shot.matches(user,tick,shot.id,shot.aux)) lane.item=std::move(shot);
        shot={};awaiting.fetch_and(~(1u<<slot));
    }
    void take(Sample& s,unsigned slot,std::uintptr_t level,int hotbar,std::string_view main,int mainData,
              std::string_view off,int offData,bool muted) {
        if (slot>=lanes.size()) return;
        std::lock_guard guard(mutex);
        auto& lane=lanes[slot];
        User now{s.actor,level,s.dimension,hotbar};
        auto valid=[&](Edge const& e) { return e.matches(now,s.tick,e.left?off:main,e.left?offData:mainData); };
        if (lane.shot.user.actor && !valid(lane.shot)) {
            lane.shot={};awaiting.fetch_and(~(1u<<slot));
        }
        if (!s.spectator && valid(lane.shield)) {
            s.brokenShield=true;
            s.brokenLeft=lane.shield.left;
        }
        if (!s.spectator && !muted && !s.brokenShield && valid(lane.item)) {
            auto kind=group(lane.item.id);
            if (kind!="FIREWORK" || s.gliding)
                s.instant={std::string(kind),lane.item.left,lane.item.occupied};
        }
        lane.shield={};lane.item={};
    }
    void reset() {
        std::lock_guard guard(mutex);
        lanes={};awaiting=0;
    }
};
inline Queue inbox;
bool start();
bool stop();
} // namespace punchy_moves::events
