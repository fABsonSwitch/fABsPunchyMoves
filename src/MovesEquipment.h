#pragma once
#include "MovesMotion.h"

namespace punchy_moves::movement {
// The two item-change layers and two armor layers have independent clocks.
// An armor change is an equip edge, never a damage, removal or login edge.
struct EquipmentDriver {
    Player left,right,helmet,armor;
    bool swap{};
    static void play(Player& player,Action a) {
        if (!a.fade) a.fade=.10;
        player.play(a,Priority::Item,true);
    }
    static bool changeHand(Bundle const& b,Player& player,std::string const& group,Hand side,
                           std::string const& item) {
        auto a=action(b,{group,"item_change",side,false,0,{},item});
        if (!a) return false;
        play(player,*a);
        return true;
    }
    void begin(Bundle const& b,Sample const& s,Sample const& previous,bool first,ControllerState const& state) {
        swap=false;
        if (first || s.gliding || s.flying || s.climbing || s.crawling || state.fall>0.) {
            left.reset();right.reset();helmet.reset();armor.reset();return;
        }
        auto& now=s.equipment;
        auto& old=previous.equipment;
        bool mainChanged=now.main!=old.main,offChanged=now.off!=old.off;
        if (mainChanged || offChanged || s.attack || s.mining || s.usingItem) {
            right.reset();left.reset();
        }
        if (mainChanged && offChanged && now.main==old.off && now.off==old.main) {
            swap=true;
            bool changed=changeHand(b,right,now.mainGroup,Hand::Right,now.mainItem);
            changed=changeHand(b,left,now.offGroup,Hand::Left,now.offItem) || changed;
            if (!changed) if (auto a=action(b,{now.mainGroup,"item_switch",Hand::Right,false,0,{},now.mainItem})) play(right,*a);
        }
        bool head=false,suit=false;
        for (std::size_t i=0;i<now.worn.size();++i)
            if (now.worn[i]>=0 && now.worn[i]!=old.worn[i]) (i?suit:head)=true;
        if (head) if (auto a=action(b,{"","armor_helmet"})) play(helmet,*a);
        if (suit) if (auto a=action(b,{"","armor"})) play(armor,*a);
    }
    static Pose advance(Player& p,Pose const& base,Motion motion) {
        if (auto c=p.current();c && c->loop!=Loop::Once && p.time()+dt>=length(*c))
            p.stop(Priority::Item,.1);
        return p.update(base,dt,motion);
    }
    Pose hands(Pose const& base,Motion motion) { return advance(left,advance(right,base,motion),motion); }
    Pose worn(Pose const& base,Motion motion) { return advance(armor,advance(helmet,base,motion),motion); }
    std::string_view active() const {
        for (auto p:{&helmet,&armor,&right,&left}) if (p->current()) return name(p->current());
        return {};
    }
};
} // namespace punchy_moves::movement
