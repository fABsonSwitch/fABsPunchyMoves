#include "MovesConfig.h"
#include <cassert>
#include <iostream>

using namespace punchy_moves::settings;
static void orderedKeys() {
    unsigned checks{};
    for (int mod:modifiers) for (int key=1;key<256;++key) {
        if (!Config::allowed(key)) continue;
        KeyState held{};
        assert(!updateKey(held,mod,true));
        assert(!updateKey(held,key,true));
        assert(modified(held));
        updateKey(held,mod,false);
        assert(!modified(held));
        assert(updateKey(held,key,true)); // rejected repeat
        assert(updateKey(held,key,false));
        assert(!updateKey(held,key,true));
        ++checks;
    }
    KeyState held{};
    updateKey(held,0x11,true);
    updateKey(held,0xa2,true);
    updateKey(held,0xa3,true);
    updateKey(held,0xa2,false);
    assert(modified(held));
    updateKey(held,0x11,false);
    assert(!modified(held));
    updateKey(held,0x12,true);
    updateKey(held,'L',true);
    clearModifiers(held);
    assert(!modified(held) && held['L']);
    std::cout<<"PASS "<<checks<<" modifier chords, sided releases and focus changes\n";
}
static void perspectiveOrder() {
    for (unsigned bits=0;bits<(1u<<Count);++bits) {
        std::atomic_uint queued{bits};
        assert(manualPerspective(queued,false));
        unsigned preserved=bits&~((1u<<Shoulder)|(1u<<Free));
        assert(queued.load()==preserved);
        for (auto action:{Shoulder,Free}) {
            queued=preserved;
            queued.fetch_or(1u<<action);
            assert(!manualPerspective(queued,true));
            assert(queued.load()==(preserved|(1u<<action)));
        }
    }
    std::cout<<"PASS F5 precedence across "<<(1u<<Count)<<" shortcut combinations\n";
}
int main() {
    perspectiveOrder();
    orderedKeys();
    Config base;
    assert(base.enabled && base.camera.enabled);
    assert(base.action(0x24)==Shoulder && base.action(0x2d)==Edit);
    assert(base.action('M')==Count && base.action('L')==Count);
    assert(base.action('0')==Free && base.action('U')==Wheel);
    assert(base.action(0)==Count && base.action(0x77)==Count);
    for (int key:{'I','J','P','W','A','S','D','E','Q','F','L','M'}) assert(!base.allowed(key));
    for (int key:{0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x7b}) assert(!base.allowed(key));
    unsigned cases{};
    for (std::size_t i=0;i<=Count;++i) for (int key=-1;key<=256;++key) {
        Config test=base;
        auto prev=test.action(key);
        bool ok=test.assign(i,key);
        assert(ok==(i<Count && Config::allowed(key)));
        if (!ok) assert(test.keys==base.keys);
        else {
            assert(test.keys[i]==key);
            if (prev!=Count && prev!=i) assert(test.keys[prev]==base.keys[i]);
            auto before=test.keys;
            bool reserved=key>=0x61 && key<=0x69;
            assert(test.hasLookKey()==reserved);
            assert(test.action(key,true)==(reserved || !key?std::size_t(Count):i));
            assert(test.action(key,false)==(!key?std::size_t(Count):i));
            assert(before==test.keys);
            for (std::size_t slot=0;slot<Count;++slot)
                if (int code=test.keys[slot]) assert(test.action(code)==slot);
        }
        ++cases;
    }
    std::cout<<"PASS "<<cases<<" shortcut assignments and reserved keys\n";
}
