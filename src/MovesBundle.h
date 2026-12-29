#pragma once
#include <array>
#include <cmath>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace punchy_moves {
using Document = nlohmann::ordered_json;
using Vector = std::array<double, 3>;
enum class Curve { Linear, CatmullRom, InOutSine, OutBack };
enum class Loop { Once, Repeat, Hold };
struct Key { double seconds{}; Vector pre{}, post{}; Curve curve{}; };
struct Track { std::string bone, channel; std::vector<Key> keys; };
struct Event { double seconds{}; std::string kind; Document payload; };
struct Clip {
    std::string file, id;
    std::optional<double> duration;
    Loop loop{};
    Document blend;
    std::vector<Track> tracks;
    std::vector<Event> events;
};
struct Bundle {
    Document source, compat;
    std::map<std::string, Clip, std::less<>> clips;
};
namespace detail {
inline void require(bool ok) {
    if (!ok) throw std::invalid_argument("Invalid Moves import");
}
inline double number(Document const& d) {
    require(d.is_number());
    auto n = d.get<double>();
    require(std::isfinite(n));
    return n;
}
inline double time(Document const& d) {
    auto seconds = number(d);
    require(seconds >= 0);
    return seconds;
}
inline Vector vector(Document const& v) {
    require(v.is_array() && v.size() == 3);
    return {number(v.at(0)), number(v.at(1)), number(v.at(2))};
}
inline Curve curve(Document const& value) {
    if (value == "linear") return Curve::Linear;
    if (value == "catmullrom") return Curve::CatmullRom;
    if (value == "easeInOutSine") return Curve::InOutSine;
    if (value == "easeOutBack") return Curve::OutBack;
    throw std::invalid_argument("Unknown curve");
}
inline Loop loop(Document const& value) {
    if (value.is_boolean()) return value.get<bool>() ? Loop::Repeat : Loop::Once;
    require(value == "hold_on_last_frame");
    return Loop::Hold;
}
inline Clip readClip(Document const& c, std::set<std::string> const& rig) {
    Clip clip;
    clip.id = c.at("id").get<std::string>();
    clip.file = c.at("file").get<std::string>();
    if (!c.at("duration").is_null()) clip.duration = time(c.at("duration"));
    clip.loop = loop(c.at("loop"));
    clip.blend = c.at("blend");
    if (!clip.blend.is_string() && !clip.blend.is_null()) number(clip.blend);
    require(c.at("tracks").is_object() && c.at("cues").is_array());
    for (auto const& [bone, channels] : c.at("tracks").items()) {
        require(rig.contains(bone) && channels.is_object() && !channels.empty());
        for (auto const& [channel, keys] : channels.items()) {
            require(channel == "rotation" || channel == "position" || channel == "scale");
            require(keys.is_array() && !keys.empty());
            Track track{bone, channel, {}};
            track.keys.reserve(keys.size());
            for (auto const& k : keys) {
                require(k.is_array() && k.size() == 4);
                double stamp = time(k.at(0));
                require(track.keys.empty() || stamp > track.keys.back().seconds);
                track.keys.push_back({stamp, vector(k.at(1)), vector(k.at(2)), curve(k.at(3))});
            }
            clip.tracks.push_back(std::move(track));
        }
    }
    for (auto const& e : c.at("cues")) {
        require(e.is_array() && e.size() == 3);
        auto stamp = time(e.at(0));
        require(clip.events.empty() || stamp >= clip.events.back().seconds);
        auto name = e.at(1).get<std::string>();
        require(name == "timeline" || name == "sound_effects" || name == "particle_effects" || name == "oar");
        clip.events.push_back({stamp, name, e.at(2)});
    }
    return clip;
}
} // namespace detail

// Accept the output of moves_import.encode. This reader builds immutable input
// for a pose controller. It neither evaluates expressions nor executes cues.
inline Bundle parse(std::string_view bytes) {
    using detail::require;
    require(bytes.size() <= (64u << 20));
    auto data = Document::parse(bytes.begin(), bytes.end());
    require(data.at("schema") == "fabs-punchy-moves/1");
    Bundle result;
    result.source = data.at("source");
    require(result.source.at("mod") == "punchy_moves");
    require(data.at("rig").is_array());
    std::set<std::string> rig{"root", "waist", "body", "head", "right_arm", "left_arm",
                              "right_leg", "left_leg", "right_item", "left_item"};
    require(data.at("rig").size() == rig.size() && data.at("rig").get<std::set<std::string>>() == rig);
    require(data.at("clips").is_array() && !data.at("clips").empty());
    for (auto const& c : data.at("clips")) {
        auto id = c.at("id").get<std::string>();
        require(!id.empty() && result.clips.emplace(id, detail::readClip(c, rig)).second);
    }
    result.compat = std::move(data.at("compat"));
    auto const& rules = result.compat;
    require(rules.at("format_version") == 2);
    for (auto field : {"item_groups", "defaults", "cameras", "empty_hand", "emotes"})
        require(rules.at(field).is_object());
    auto const& entries = rules.at("emotes").at("entries");
    require(entries.is_array());
    std::set<std::string> ids;
    for (auto const& e : entries) {
        auto id = e.at("id").get<std::string>();
        require(!id.empty() && ids.insert(id).second);
        require(result.clips.contains(e.at("animation").get<std::string>()));
    }
    return result;
}
} // namespace punchy_moves
