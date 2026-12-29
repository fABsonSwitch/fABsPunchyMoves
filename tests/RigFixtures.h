#pragma once
#include "MovesRig.h"
#include <algorithm>
#include <vector>

// Independent rest signatures. Unused clothing and attachment nodes occupy
// their slots so the tests do not need a player pack or an Epic Fight install.
namespace fixtures {
namespace rig=punchy_moves::body::rig;
using Input=std::vector<rig::Node>;
inline constexpr int hierarchy=23;

inline Input skeleton(int count,bool narrow=false,bool reverse=false) {
    Input nodes;
    auto add=[&](std::string_view name,int parent,float x=0,float y=0,float z=0) {
        rig::Raw rest{x,y,z,0,0,0,1,1,1};
        nodes.push_back({name,parent,hierarchy,rest,rest});
    };
    add("root",-1,0,-24);
    if (count==75) {
        add("waist",0,0,13.02355f,-.01514f);
        add("body",1,0,10.97645f,.01514f);
        add("head",2);
        add("rightArm",2,-6,-1.70317f,-.01514f);
        add("leftArm",2,6,-1.70317f,-.01514f);
        add("rightLeg",0,-1.9f,12.17826f,-.01533f);
        add("leftLeg",0,1.9f,12.17826f,-.01533f);
        add("rightForearm",4,0,-4.8f);
        add("leftForearm",5,0,-4.8f);
        add("rightItem",8,0,-4.33925f,.48f);
        add("leftItem",9,0,-4.33925f,.48f);
        add("rightShin",6,0,-5.99552f);
        add("leftShin",7,0,-5.99552f);
    } else {
        add("waist",0,0,12);
        add("body",1,0,12);
        add("head",2);
        float shoulder=narrow?-2.5f:-2.f;
        add("rightArm",2,-5,shoulder);
        add("leftArm",2,5,shoulder);
        add("rightLeg",0,-1.9f,12);
        add("leftLeg",0,1.9f,12);
        add("rightItem",4,-1,-7,count==17?1.f:0.f);
        add("leftItem",5,1,-7,count==17?1.f:0.f);
    }
    while (int(nodes.size())<count) add("cosmetic",2);
    if (reverse) {
        std::reverse(nodes.begin(),nodes.end());
        for (auto& node:nodes) if (node.parent>=0) node.parent=count-1-node.parent;
    }
    return nodes;
}
inline std::vector<Input> skeletons() {
    std::vector<Input> rows;
    for (int n:{17,22,26}) for (bool narrow:{false,true}) rows.push_back(skeleton(n,narrow,narrow));
    for (bool reverse:{false,true}) rows.push_back(skeleton(75,false,reverse));
    return rows;
}
} // namespace fixtures
