#pragma once
#include "MovesCamera.h"
#include <array>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string_view>
#include <algorithm>

namespace punchy_moves::settings {
// Bedrock can deliver a complete chord after Windows already reports
// its modifier released. Keep the event order alongside the live poll.
using KeyState = std::array<std::atomic_bool,256>;
inline constexpr int modifiers[]{0x10,0x11,0x12,0x5b,0x5c,0xa0,0xa1,0xa2,0xa3,0xa4,0xa5};
inline bool updateKey(KeyState& held,int code,bool down) {
    bool previous=held[code].exchange(down);
    // A generic release clears both sides. A sided release retains the
    // other side even if a generic key-down was reported too.
    if (!down && code>=0x10 && code<=0x12) {
        int left=0xa0+2*(code-0x10);
        held[left]=false;
        held[left+1]=false;
    } else if (!down && code>=0xa0 && code<=0xa5) held[0x10+(code-0xa0)/2]=false;
    return previous;
}
inline bool modified(KeyState const& held) {
    for (int code:modifiers) if (held[code]) return true;
    return false;
}
inline void clearModifiers(KeyState& held) {
    for (int code:modifiers) held[code]=false;
}
using Text = char const*;
enum Shortcut : std::size_t { Shoulder, Edit, Free, Wheel, Hello, Both, Static, Dance, Count };
inline constexpr std::array<Text,Count> labels{
    "Shoulder camera","Camera editor","Free camera","Emote wheel",
    "Hello","Hello with both arms","Static","Shuuba Dance"
};
inline constexpr std::array<Text,Count> names{
    "shoulderKey","editorKey","freeKey","wheelKey","helloKey","helloBothKey","staticKey","danceKey"
};
// A manual perspective press supersedes earlier camera toggles queued
// for this tick. Repeats must not erase shortcuts pressed after F5.
inline bool manualPerspective(std::atomic_uint& pending,bool repeated) {
    if (repeated) return false;
    pending.fetch_and(~((1u<<Shoulder)|(1u<<Free)));
    return true;
}
struct Config {
    bool enabled{true},tutorialSeenV1{};
    camera::Settings camera;
    static constexpr int shoulderDefault=0x24, editorDefault=0x2d; // Home, Insert
    std::array<int,Count> keys{shoulderDefault,editorDefault,'0','U',0,0,0,0};

    // Leave M to maps, L to Lamium and F8 to ModMenuBE.
    static constexpr bool allowed(int key) {
        return !key || key==shoulderDefault || key==editorDefault || key=='0' || key=='U' ||
               (key>=0x60 && key<=0x69) || (key>=0x7c && key<=0x87);
    }
    static constexpr int migrate(int key) {
        return key=='M' ? shoulderDefault : key=='L' ? editorDefault : key;
    }
    bool assign(std::size_t index,int key) {
        if (index>=Count || !allowed(key)) return false;
        if (key) {
            auto old=std::find(keys.begin(),keys.end(),key);
            if (old!=keys.end()) *old=keys[index];
        }
        keys[index]=key;
        return true;
    }
    static constexpr bool lookKey(int code) { return code>=0x61 && code<=0x69; }
    bool hasLookKey() const { return std::any_of(keys.begin(),keys.end(),lookKey); }
    std::size_t action(int code,bool fullKeyboard=false) const {
        // Bedrock uses Numpad 1-9 to look around in Full Keyboard Gameplay.
        // Suppress only dispatch and retain the saved assignment.
        if (fullKeyboard && lookKey(code)) return Count;
        return !code ? Count : std::size_t(std::find(keys.begin(),keys.end(),code)-keys.begin());
    }
};
bool start(std::filesystem::path const& dir);
bool stop();
std::shared_ptr<Config const> read();
void update(camera::Settings const& value,bool tutorialSeen=false);
bool controlsAvailable();
bool openControls();
} // namespace punchy_moves::settings
