#include "MovesBundle.h"
#include <iostream>
#include <iterator>
#include <cassert>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using namespace punchy_moves;
int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    std::ios::sync_with_stdio(false);
    std::string input((std::istreambuf_iterator<char>(std::cin)), {});
    try {
        auto bundle = parse(input);
        std::size_t keys{}, channels{}, splines{}, events{}, past{}, held{}, absent{};
        for (auto const& [id, clip] : bundle.clips) {
            assert(!id.empty());
            channels += clip.tracks.size();
            events += clip.events.size();
            held += clip.loop == Loop::Hold;
            absent += !clip.duration;
            bool exceeded = false;
            for (auto const& track : clip.tracks) {
                keys += track.keys.size();
                for (auto const& k : track.keys) {
                    splines += k.curve == Curve::CatmullRom;
                    if (clip.duration && k.seconds > *clip.duration) exceeded = true;
                }
            }
            past += exceeded;
            if (id == "synthetic") {
                assert(clip.events.size() == 3 && clip.events[0].seconds == 0);
                assert(clip.events[1].seconds == .25 && clip.events[2].seconds == .25);
                assert(clip.events[1].payload.is_array() && clip.events[2].payload.at("effect") == "tick");
                assert(clip.tracks[0].keys[1].pre[1] == 2 && clip.tracks[0].keys[1].post[1] == -2);
            }
        }
        Document counts{{"clips", bundle.clips.size()}, {"keys", keys}, {"catmullrom", splines},
            {"events", events}, {"past", past}, {"channels", channels}, {"hold", held}, {"no_duration", absent},
            {"emotes", bundle.compat.at("emotes").at("entries").size()},
            {"groups", bundle.compat.at("item_groups").size()}};
        std::cout << counts.dump() << '\n';
    } catch (std::exception const& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
