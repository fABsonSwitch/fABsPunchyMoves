#include "MovesConfig.h"
#include <cassert>
#include <iostream>

using namespace punchy_moves::settings;
int main() {
    Config base;
    assert(base.enabled && base.camera.enabled);
    assert(base.action('M')==Shoulder && base.action('L')==Edit);
    assert(base.action('0')==Free && base.action('U')==Wheel);
    assert(base.action(0)==Count && base.action(0x77)==Count);
    for (int key:{'I','J','P','W','A','S','D','E','Q','F'}) assert(!base.allowed(key));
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
