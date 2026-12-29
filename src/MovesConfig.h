#pragma once
#include "MovesCamera.h"
#include <array>
#include <filesystem>
#include <memory>
#include <string_view>
#include <algorithm>

namespace punchy_moves::settings {
using Text = char const*;
enum Shortcut : std::size_t { Shoulder, Edit, Free, Wheel, Hello, Both, Static, Dance, Count };
inline constexpr std::array<Text,Count> labels{
    "Shoulder camera","Camera editor","Free camera","Emote wheel",
    "Hello","Hello with both arms","Static","Shuuba Dance"
};
inline constexpr std::array<Text,Count> names{
    "shoulderKey","editorKey","freeKey","wheelKey","helloKey","helloBothKey","staticKey","danceKey"
};
struct Config {
    bool enabled{true};
    camera::Settings camera;
    std::array<int,Count> keys{'M','L','0','U',0,0,0,0};

    // Only the four free letter/digit bindings, numpad and additional
    // function keys are offered. Keep F8 and the other mods' defaults free.
    static constexpr bool allowed(int key) {
        return !key || key=='M' || key=='L' || key=='0' || key=='U' ||
               (key>=0x60 && key<=0x69) || (key>=0x7c && key<=0x87);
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
void update(camera::Settings const& value);
} // namespace punchy_moves::settings
