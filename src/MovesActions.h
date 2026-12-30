#pragma once
#include "MovesSampler.h"

namespace punchy_moves {
enum class Hand { None, Right, Left };
enum class Mode { Additive, Override, Exclusive };
enum class Motion { Standing, Walking, Sprinting, Jumping };

inline Clip const* resolve(Bundle const& bundle, std::string const& id, Hand hand = Hand::None) {
    auto lookup = [&](std::string const& key) -> Clip const* {
        auto i = bundle.clips.find(key);
        return i == bundle.clips.end() ? nullptr : &i->second;
    };
    if (hand != Hand::None) {
        std::string_view side = hand == Hand::Left ? "_left" : "_right";
        if (auto c = lookup(id + std::string(side))) return c;
        if (id.ends_with("_alt"))
            if (auto c = lookup(id.substr(0, id.size()-4) + std::string(side) + "_alt")) return c;
    }
    return lookup(id);
}
inline Bone mirror(Bone b) {
    size_t i = size_t(b);
    return i < 4 ? b : Bone(i ^ 1u);
}
struct Overlay {
    Clip const* clip{};
    Mode mode{};
    Mask mask{};
};
inline void overlay(Pose& base, Pose const& extra, Mode mode, Mask mask) {
    for (size_t i = 0; i < slots; ++i) {
        if (!mask[i/3]) continue;
        if (mode == Mode::Exclusive && !extra.authored[i]) {
            base.set(i, neutral(i));
            continue;
        }
        if (!extra.authored[i]) continue;
        if (mode != Mode::Additive) base.set(i, extra.value[i]);
        else {
            Vector result = base.value[i];
            for (size_t j = 0; j < 3; ++j) {
                if (i%3 == 2) result[j] += extra.value[i][j]-1.;
                else result[j] += extra.value[i][j];
            }
            base.set(i, result);
        }
    }
}

// Keep the source Bundle alive and immutable for the lifetime of an Action.
struct Action {
    Clip const* clip{};
    double fade{}, retrigger{}, retain{}, movingLegs{1.};
    bool holdLast{}, reverse{}, additive{}, handOnly{}, greeting{};
    std::string family;
    std::array<double, 4> influence{-1., -1., -1., -1.};
    std::array<std::optional<double>, bones> perBone{};
    std::vector<Overlay> overlays;
    Clip const* underlay{};
    bool finished(double elapsed) const {
        return clip && !holdLast && (greeting || clip->loop == Loop::Once) && elapsed >= length(*clip);
    }
    bool ready(double elapsed) const {
        return clip && (holdLast || elapsed >= retrigger * length(*clip));
    }
    Pose compose(Pose const& base, double elapsed, Motion motion = Motion::Standing,
                 Pose const* seat=nullptr) const {
        if (!clip) return base;
        auto top = sample(*clip, elapsed, holdLast, reverse, greeting);
        // Overrides replace complete bone tracks before inheriting the waist.
        for (auto const& o : overlays) if (o.mode != Mode::Additive) {
            auto extra = sample(*o.clip, elapsed, holdLast, reverse);
            Mask used;
            for (size_t i=0; i<slots; ++i) if (extra.authored[i]) used.set(i/3);
            overlay(top, extra, Mode::Exclusive, o.mask & used);
        }
        modelSpace(top, clip->id=="idle");
        for (auto const& o : overlays) if (o.mode == Mode::Additive) {
            auto extra = sample(*o.clip, elapsed);
            modelSpace(extra, o.clip->id=="idle");
            overlay(top, extra, Mode::Additive, o.mask);
        }
        if (underlay) {
            // over_idle adds the final frame once, in model space, even
            // for an airborne strike where the standing pose is disabled.
            auto idle=sample(*underlay,length(*underlay),false,false,true);
            modelSpace(idle,underlay->id=="idle");
            Mask all;
            overlay(top,idle,Mode::Additive,all.set());
        }
        Pose target = base;
        if (seat) {
            // The action layer runs on the captured seated pose. Rotations
            // on arms are absolute. A waist track alone may not take the
            // opposite hand off a vehicle, nor move the root or legs.
            auto direct=[&](size_t index) {
                auto written=[&](Clip const* source) {
                    if (source) for (auto const& track:source->tracks)
                        if (track.bone==boneNames[index]) return true;
                    return false;
                };
                if (written(clip) || written(underlay)) return true;
                for (auto const& part:overlays) if (part.mask[index] && written(part.clip)) return true;
                return false;
            };
            for (Bone bone:{Bone::Body,Bone::Head,Bone::LeftArm,Bone::RightArm,Bone::LeftItem,Bone::RightItem}) {
                bool arm=bone==Bone::LeftArm || bone==Bone::RightArm;
                if (arm && !direct(size_t(bone))) continue;
                auto i=slot(bone,Component::Position);
                if (!(top.authored[i] || top.authored[i+1] || top.authored[i+2])) continue;
                if (bone==Bone::LeftItem || bone==Bone::RightItem) {
                    for (unsigned k=0;k<3;++k) if (top.authored[i+k]) target.set(i+k,top.value[i+k]);
                    continue;
                }
                auto position=seat->value[i],scale=seat->value[i+2];
                for (unsigned j=0;j<3;++j) {
                    position[j]+=top.value[i][j];
                    scale[j]*=top.value[i+2][j];
                }
                auto angles=top.value[i+1];
                if (!arm) angles=rotation::angles(rotation::multiply(rotation::quat(seat->value[i+1]),
                                                                       rotation::quat(angles)));
                target.set(i,position);
                target.set(i+1,angles);
                target.set(i+2,scale);
            }
            return target;
        }
        for (size_t i = 0; i < slots; ++i) {
            if (!top.authored[i]) continue;
            auto bone = Bone(i/3);
            bool leg = bone == Bone::RightLeg || bone == Bone::LeftLeg;
            bool hand = bone == Bone::RightArm || bone == Bone::LeftArm ||
                        bone == Bone::RightItem || bone == Bone::LeftItem;
            double fallback = retain;
            if (motion != Motion::Standing && (!handOnly || hand) && influence[size_t(motion)] >= 0.)
                fallback = influence[size_t(motion)];
            double keep = additive ? 1. : perBone[i/3].value_or(fallback);
            double amount = (leg && motion != Motion::Standing) ? movingLegs : 1.;
            Vector result{};
            if (i%3 == 1) {
                auto part = top.value[i];
                if (keep > 0. && base.value[i] != Vector{}) {
                    auto inherited = base.value[i];
                    for (auto& value : inherited) value *= keep;
                    part = rotation::angles(rotation::multiply(rotation::quat(inherited),rotation::quat(part)));
                }
                target.set(i, rotation::mix(base.value[i],part,amount));
                continue;
            }
            for (size_t j=0; j<3; ++j) {
                auto original = base.value[i][j], delta = top.value[i][j];
                double val = i%3 == 2 ? delta + (original-1.) * keep : original * keep + delta;
                result[j] = std::lerp(original, val, amount);
            }
            target.set(i, result);
        }
        return target;
    }
};

struct Request {
    std::string group;
    std::string action;
    Hand hand{Hand::Right};
    bool occupied{};
    size_t variant{};
    std::string phase{};
    std::string item{};
};
namespace detail {
inline Document const* find(Document const& table, std::string const& key) {
    auto i = table.find(key);
    return i == table.end() ? nullptr : &*i;
}
// CompatFormat v2 items are keyed by registry ID. A pack can override
// just one verb. All other verbs still fall through to the family and defaults.
inline Document const* animation(Document const* node,std::string const& verb) {
    auto list=node?find(*node,"animations"):nullptr;
    return list?find(*list,verb):nullptr;
}
inline Document const* specific(Document const& rules,std::string const& id) {
    auto items=id.empty()?nullptr:find(rules,"items");
    return items?find(*items,id):nullptr;
}
inline void merge(Document& target, Document const& node) {
    if (node.is_string()) target["clip"] = node;
    else {
        require(node.is_object());
        target.update(node);
    }
}
inline double setting(Document const& data, std::string const& key, double fallback) {
    auto v = find(data, key);
    return v ? number(*v) : fallback;
}
inline double fraction(double value) { return std::clamp(value, 0., 1.); }
inline double influence(double value) { return fraction(value > 1. ? value/100. : value); }
inline std::optional<Action> bind(Bundle const& bundle, Document spec, Request const& request, bool& overIdle) {
    if (auto choices = find(spec, "variants")) {
        if (!choices->is_array() || choices->empty()) return {};
        Document selected = choices->at(request.variant % choices->size());
        merge(spec, selected);
    }
    if (!request.phase.empty()) {
        auto phase = find(spec, request.phase);
        if (!phase) return {};
        Document selected = *phase;
        merge(spec, selected);
    } else if (!spec.contains("clip") && spec.contains("looping")) {
        spec["clip"] = Document(spec.at("looping"));
    }
    bool one = request.occupied && spec.contains("one_handed");
    if (one) {
        auto selected = spec.at("one_handed");
        merge(spec, selected);
    }
    if (!spec.contains("clip")) return {};
    if (auto flag=find(spec,"over_idle"))
        overIdle=flag->is_boolean()?flag->get<bool>():flag->is_number() && number(*flag)>.5;
    Action action;
    action.family = request.group + "/" + request.action + "/" + request.phase;
    action.clip = resolve(bundle, spec.at("clip").get<std::string>(), request.hand);
    if (!action.clip) return {};
    action.holdLast = spec.value("hold_last_frame", false);
    action.reverse = spec.value("reverse", false);
    action.additive = spec.value("additive", false);
    action.fade = std::max(0., setting(spec,"transition_seconds",0.));
    action.retrigger = fraction(setting(spec, "retrigger_progress", 0.) / 100.);
    action.retain = fraction(setting(spec,"locomotion_retain",0.));
    action.movingLegs = fraction(setting(spec,"moving_legs_influence",1.));
    if (auto legs = find(spec, "legs_locomotion_retain")) {
        action.perBone[size_t(Bone::LeftLeg)] = action.perBone[size_t(Bone::RightLeg)] = fraction(number(*legs));
    }
    if (auto values = find(spec,"locomotion_influence")) {
        action.handOnly = values->value("hand_only", false);
        for (auto const& [name, motion] : {std::pair{"walk", Motion::Walking},
                                         {"sprint", Motion::Sprinting}, {"jump", Motion::Jumping}})
            if (auto v = find(*values, name)) action.influence[size_t(motion)] = influence(number(*v));
    }
    if (auto retain = find(spec, "base_pose_retain")) {
        if (auto waist = find(*retain, "waist")) for (auto b :
            {Bone::Body, Bone::Head, Bone::RightArm, Bone::LeftArm}) action.perBone[size_t(b)] = fraction(number(*waist));
        for (auto const& [name, val] : retain->items()) {
            auto b = boneId(name);
            action.perBone[size_t(request.hand == Hand::Left ? mirror(b) : b)] = fraction(number(val));
        }
    }
    auto extra = find(spec, one && spec.contains("one_handed_overlays") ? "one_handed_overlays" : "overlays");
    if (extra) for (auto const& item : *extra) {
        auto id = item.at("clip").get<std::string>();
        auto c = resolve(bundle, id, request.hand);
        if (!c) return {};
        auto mode = item.value("mode", std::string{"additive"});
        require(mode == "additive" || mode == "override" || mode == "exclusive");
        Mask mask;
        if (auto names = find(item, "bones")) for (auto const& key : *names)
            mask.set(size_t(boneId(key.get<std::string>())));
        if (!mask.any()) for (auto const& t : c->tracks) mask.set(size_t(boneId(t.bone)));
        action.overlays.push_back({c, mode == "exclusive" ? Mode::Exclusive :
                                      mode == "override" ? Mode::Override : Mode::Additive, mask});
    }
    return action;
}
} // namespace detail

inline std::optional<Action> action(Bundle const& bundle, Request const& request) {
    using detail::find;
    auto const& rules = bundle.compat;
    auto group = request.group.empty() ? find(rules,"empty_hand") : find(rules.at("item_groups"), request.group);
    auto item = detail::specific(rules,request.item);
    auto entry = detail::animation(item,request.action);
    if (!entry) entry=detail::animation(group,request.action);
    Document spec = Document::object();
    if (entry) {
        auto seq=item?find(*item,"sequence"):nullptr;
        if (!seq && group) seq=find(*group,"sequence");
        if (seq) {
            if (auto defaults = find(*seq, "defaults")) detail::merge(spec, *defaults);
            if (auto legs = find(*seq,"legs_locomotion_retain")) spec["legs_locomotion_retain"] = *legs;
        }
    } else entry = find(rules.at("defaults").at("animations"), request.action);
    if (!entry) return {};
    detail::merge(spec, *entry);
    bool overIdle=false;
    auto bound=detail::bind(bundle,std::move(spec),request,overIdle);
    if (bound && overIdle && !request.action.starts_with("idle") && !request.action.starts_with("equip") &&
        (detail::animation(item,"idle") || detail::animation(group,"idle"))) {
        if (auto idle=action(bundle,{request.group,"idle",request.hand,request.occupied,0,{},request.item})) bound->underlay=idle->clip;
    }
    return bound;
}
inline std::optional<Action> emote(Bundle const& bundle, std::string_view id, double fade = 0) {
    auto const& emotes = bundle.compat.at("emotes");
    for (auto const& entry : emotes.at("entries")) if (entry.at("id").get<std::string>() == id) {
        Action a;
        a.clip = resolve(bundle, entry.at("animation").get<std::string>());
        if (!a.clip) return {};
        a.fade = std::max(0., fade);
        a.greeting = true;
        a.additive = true;
        a.family = "emote";
        a.retrigger = detail::fraction(detail::setting(emotes,"retrigger_progress",0.) / 100.);
        return a;
    }
    return {};
}
} // namespace punchy_moves
