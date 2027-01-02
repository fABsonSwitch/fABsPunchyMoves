#include "MovesCapture.h"
#include "MovesController.h"
#include <cassert>
#include <iostream>
#include <array>
#include <bitset>
#include <mutex>
#include <set>
namespace SharedTypes::Legacy {enum class ArmorSlot:int{};enum class UseAnimation{None,Eat,Drink};}
using Anim=SharedTypes::Legacy::UseAnimation;
class LocalPlayer;
struct ItemStack;
struct Item {
    Anim mUseAnim{}; bool edible{},cast{};
    bool isFood()const{return edible;}
    int getAnimationFrameFor(LocalPlayer*,bool,ItemStack const*,bool)const{return cast;}
};
struct ItemStack {
    std::string id;
    Item* mItem{};
    int token{},aux{},user{};
    ItemStack const* mChargedItem{};
    bool isNull()const{return id.empty();}
    int getId()const{return token;}
    int getAuxValue()const{return aux;}
    bool sameItemAndAuxAndBlockData(ItemStack const& s)const{return id==s.id;}
    bool hasSameUserData(ItemStack const& s)const{return user==s.user;}
    auto const& getTypeName()const{return id;}
};
enum class ContainerID {Inventory,Offhand};
struct Slot {ContainerID mContainerId{};};
struct Use {Slot* mSlot{}; ItemStack* mItem{};};
enum class ActorFlags {BlockedUsingShield,BlockedUsingDamagedShield};
enum class ActorSwingSource {None,Build,Mine,Interact,Attack,UseItem,ThrowItem,DropItem,Event};
enum class HandSlot {Mainhand,Offhand};
struct Vec3 {float x{},y{},z{};};
struct MoveInputState {
    enum class Flag {JumpDown,JumpInputCurrentlyDown,SneakDown,SneakInputCurrentlyDown,SprintDown};
    std::bitset<5> buttons{};
    std::bitset<5>* mFlagValues{&buttons};
};
struct MoveInputComponent {
    Vec3 axes{};
    Vec3* mMove{&axes};
    MoveInputState raw{};
    MoveInputState* mRawInputState{&raw};
};
// A bounded test world with a source pool at y=3 and a movable obstruction.
namespace SharedTypes::v1_26_20 {enum class MaterialType {Air,Water,Lava,Solid};}
using Mat=SharedTypes::v1_26_20::MaterialType;
enum class ShapeType {Collision};
enum class HitResultType {Tile,NoHit};
struct BlockPos {int x{},y{},z{};};
struct AABB {
    Vec3 min,max;
    Vec3 center() const { return {(min.x+max.x)*.5f,(min.y+max.y)*.5f,(min.z+max.z)*.5f}; }
};
struct Block {
    struct Material { Mat mType{}; bool mLiquid{},mBlocksMotion{}; };
    Material mat{};
    std::string id;
    unsigned depth{};
    Material const& getMaterial()const{return mat;}
    auto const& getTypeName()const{return id;}
    unsigned getData()const{return depth;}
};
struct BlockSource {
    Block water{{Mat::Water,true,false},"minecraft:water"};
    Block floor{{Mat::Solid,false,true},"minecraft:stone"};
    Block air{{Mat::Air,false,false},"minecraft:air"};
    struct Hit {
        HitResultType mType=HitResultType::NoHit;
        Vec3 mPos{};
        bool mIsHitLiquid{};
        Vec3 mLiquidPos{0.f,3.f+8.f/9.f,0.f};
        BlockPos mLiquid{0,3,0};
    };
    bool loaded=true,blocked=false,pool=false;
    float projectedY=2.f;
    mutable unsigned rays{};
    int getMinHeight()const{return -64;}
    int getMaxHeight()const{return 320;}
    bool hasChunksAt(BlockPos,int,bool)const{return loaded;}
    bool hasChunksAt(AABB,bool)const{return loaded;}
    void fetchAABBs(std::vector<AABB>& shapes,AABB swept,bool)const{
        if (blocked) shapes.push_back(swept);
    }
    template<class Test>
    Hit clip(Vec3 from,Vec3 to,bool liquid,ShapeType,int limit,bool,bool,LocalPlayer*,Test,bool stopLiquid)const{
        Hit hit;
        if (!liquid) {
            ++rays;
            assert(!stopLiquid && loaded && limit>=64 && from.x==to.x && from.z==to.z);
            assert(std::abs((from.y-to.y)-64.f)<1.e-5f);
            if (projectedY>=to.y && projectedY<=from.y) {
                hit.mType=HitResultType::Tile;
                hit.mPos.y=projectedY;
            }
            return hit;
        }
        hit.mIsHitLiquid=to.y<=hit.mLiquidPos.y;
        return hit;
    }
    Block const& getBlock(BlockPos p)const{return p.y==1?floor:p.y<=(pool?2:3)?water:air;}
    Block const& getLiquidBlock(BlockPos p)const{return getBlock(p).mat.mLiquid?water:air;}
    BlockSource& getBlockSourceFromMainChunkSource(){return *this;}
};
struct MobHurtTimeComponent {int mValue{};};
struct Context:MoveInputComponent,MobHurtTimeComponent {
    template<typename T> T* tryGetComponent(){return this;}
};
struct Ride {
    std::string id;
    std::string const& getTypeName(){return id;}
    Vec3 getPosDelta() const{return {.18f,.24f,0.f};}
    struct Identity { std::uint64_t rawID; };
    bool hasRuntimeID() const { return true; }
    Identity getRuntimeID() const { return {731}; }
    Vec3 getRotation() const { return {0,34,0}; }
};
class LocalPlayer {
public:
    struct ID {std::uint64_t rawID{0xB10CFFFF80000031ULL};} id;
    int slot{},dim{},hotbar{},mTickCount{},usingTicks{},scene1{},scene2{};
    int* mLevel{&scene1}; Vec3 pos{},angle{};
    ItemStack primary{},other{},active{};
    std::array<ItemStack,4> armor;
    ItemStack const& getArmor(SharedTypes::Legacy::ArmorSlot slotIndex) const {return armor[unsigned(slotIndex)];}
    Slot handInfo;
    Use use{&handInfo,&active};
    Use* mItemInUse{&use};
    bool alive=true,block{},spectator{},mDestroyingBlock{},ground=true,sprint{},crouch{},swim{},immersed{},climb{},crawl{},glide{},fly{},shieldHit{};
    float fall{},mHurtDir{};
    Context context;
    Ride* rider{};
    BlockSource world;
    Vec3 velocity{0,-.62f,0};
    float floorY=10.f,mScale=1.f;
    Vec3 getEyePos()const {return {0,floorY+1.62f,0};}
    auto& getDimension(){return world;}
    bool shallow{};
    bool isInWater()const{return immersed || shallow;}
    BlockPos getBlockPosCurrentlyStandingOn(LocalPlayer*)const{return {0,1,0};}
    Vec3 getPosDelta()const{return velocity;}
    float boxZ{};
    AABB getAABB()const{return {{-.3f,floorY,boxZ-.3f},{.3f,floorY+1.8f,boxZ+.3f}};}
    bool hasRuntimeID()const{return id.rawID!=0;}
    auto getRuntimeID()const{return id;}
    auto getClientSubId()const{return slot;}
    auto getDimensionId()const{return dim;}
    auto& getLevel(){return *mLevel;}
    auto const& getCarriedItem()const{return primary;}
    auto const& getOffhandSlot()const{return other;}
    int getSelectedItemSlot()const{return hotbar;}
    int getItemUseDuration()const{return usingTicks;}
    bool isBlocking()const{return block;}
    bool isAlive()const{return alive;}
    bool isSpectator()const{return spectator;}
    Vec3 getPosition()const{return pos;}
    Vec3 getRotation()const{return angle;}
    float getInterpolatedBodyRot(float t)const{return angle.y*t;}
    float getFallDistance()const{return fall;}
    bool isOnGround()const{return ground;}
    bool isSprinting()const{return sprint;}
    bool isSneaking()const{return crouch;}
    bool isSwimming()const{return swim;}
    bool isImmersedInWater()const{return immersed;}
    bool onClimbableBlock()const{return climb;}
    bool isCrawling()const{return crawl;}
    bool isGliding()const{return glide;}
    bool isFlying()const{return fly;}
    auto* getVehicle()const{return rider;}
    auto& getEntityContext(){return context;}
    bool getStatusFlag(ActorFlags)const{return shieldHit;}
};
class Player : public LocalPlayer {
public:
    bool local{};
    int mSwingTime{};
    bool isLocalPlayer() const { return local; }
};
#define LL_TYPE_INSTANCE_HOOK(Name,Priority,Class,Ptr,Result,...) \
    struct Name : Class {bool simAccepted=true; static int hook(){return 0;} static bool unhook(){return true;} \
    bool origin(ActorSwingSource,HandSlot){return simAccepted;} Result run(__VA_ARGS__);}; \
    Result Name::run(__VA_ARGS__)
#include "Capture.inl"
namespace punchy_moves::ambient {
void observe(::LocalPlayer&,Sample&,Bundle const&,Scan&){}
}
namespace punchy_moves::events {
bool start(){ return true; }
bool stop(){ return true; }
}
int main(){
    using namespace punchy_moves;
    std::string line;
    std::getline(std::cin,line);
    auto pack=parse(line);
    assert(hookCapture());
    {
        // Reproduce data/minecraft/tags/item/swords.json from both Epic Fight
        // references. The integration does not infer tags from arbitrary suffixes.
        ::Player other;
        ReplicatedMotion memory;
        auto family=[&](std::string id,bool epic) {
            other.primary={id,nullptr,42};
            ++other.mTickCount;
            return captureReplicated(other,pack,memory,-1,epic);
        };
        for (std::string material:{"wooden","stone","iron","golden","diamond","netherite"}) {
            for (auto type:{"dagger","greatsword","longsword","spear","tachi"}) {
                auto id="epicfight:"+material+"_"+type;
                assert(family(id,false).group.empty());
                auto s=family(id,true);
                assert(s.group=="SWORD" && s.equipment.mainGroup==s.group);
                auto a=action(pack,movement::ItemDriver::request(s,"attack"));
                assert(a && a->clip->id=="sword_attack_1_right");
            }
        }
        for (auto id:{"epicfight:glove","epicfight:uchigatana"}) assert(family(id,true).group=="SWORD");
        for (auto id:{"epicfight:bokken","epicfight:copper_spear","other:iron_greatsword",
                      "epicfight:iron_tachi_alt","epicfight:iron_sword"}) assert(family(id,true).group.empty());
        assert(family("minecraft:iron_spear",true).group=="SPEAR");
        assert(family("tacz:modern_kinetic_gun",false).foreign);
        assert(family("tacz:modern_kinetic_gun",true).foreign);
        for (auto id:{"tacz:attachment","tacz:ammo","other:modern_kinetic_gun","minecraft:bow"})
            assert(!family(id,true).foreign);
        LocalPlayer avatar;
        avatar.primary={"tacz:modern_kinetic_gun",nullptr,44};
        assert(capture(avatar,pack,true).foreign);
        avatar.primary={"parcool:grappling_hook",nullptr,46};
        ++avatar.mTickCount;
        assert(!capture(avatar,pack,true).foreign);
        avatar.primary={"epicfight:diamond_dagger",nullptr,45};
        assert(!capture(avatar,pack,true).foreign);
        assert(capture(avatar,pack,true).group=="SWORD");
        assert(capture(avatar,pack).group.empty());
        auto id="epicfight:iron_greatsword";
        other.other={"epicfight:glove",nullptr,48};
        pack.compat["items"][id]["animations"]["attack"]["clip"]="trident_attack_1";
        auto sample=family(id,true);
        assert(sample.equipment.mainItem==id && sample.equipment.offItem=="epicfight:glove");
        assert(sample.equipment.offGroup=="SWORD");
        auto a=action(pack,movement::ItemDriver::request(sample,"attack"));
        assert(a && a->clip->id=="trident_attack_1_right");
        auto mining=action(pack,movement::ItemDriver::request(sample,"mining"));
        assert(mining && mining->clip==action(pack,{"SWORD","mining"})->clip);
        auto unrelated=family("epicfight:stone_greatsword",true);
        auto regular=action(pack,movement::ItemDriver::request(unrelated,"attack"));
        assert(regular && regular->clip->id=="sword_attack_1_right");
        pack.compat["items"]["custom:tool"]["animations"]["attack"]["clip"]="sword_attack_2";
        auto custom=action(pack,movement::ItemDriver::request(family("custom:tool",false),"attack"));
        assert(custom && custom->clip->id=="sword_attack_2_right");
        pack.compat.erase("items");
        auto groups=pack.compat.at("item_groups");
        pack.compat["item_groups"].erase("SWORD");
        auto noGroup=family(id,true);
        assert(noGroup.group.empty());
        assert(action(pack,movement::ItemDriver::request(noGroup,"attack"))->clip==action(pack,{"DEFAULT","attack"})->clip);
        pack.compat["item_groups"]=std::move(groups);
    }

    {
        ::Player other;
        ReplicatedMotion memory;
        other.mTickCount=1;
        other.primary={"minecraft:iron_sword",nullptr,2};
        auto first=captureReplicated(other,pack,memory);
        assert(first.actor && !first.attack && !first.hasAxes);
        other.mTickCount=2;
        other.floorY-=.3f;
        other.mSwingTime=1;
        auto hit=captureReplicated(other,pack,memory);
        assert(hit.attack && std::abs(hit.vertical+.3)<1.e-6);
        other.mTickCount=3;
        other.mSwingTime=2;
        other.swim=other.immersed=true;
        other.floorY+=.12f;
        auto stroke=captureReplicated(other,pack,memory);
        assert(stroke.swimming && stroke.underwater && !stroke.attack && !stroke.hasAxes);
        assert(stroke.replicated && std::abs(stroke.vertical-.12)<1.e-6 &&
               !stroke.dive.jump && !stroke.dive.sneak);
        other.mTickCount=1;
        other.mSwingTime=1;
        auto seek=captureReplicated(other,pack,memory);
        assert(!seek.attack && seek.vertical==0.);
        other.local=true;
        assert(!captureReplicated(other,pack,memory).actor);
    }

    {
        ::Player actor;
        ReplicatedMotion memory;
        actor.swim=actor.immersed=true;
        for (int delta:{1,2,3,4,5,-1}) {
            actor.boxZ=0.f;actor.floorY=2.f;actor.mSwingTime=0;
            captureReplicated(actor,pack,memory,100);
            actor.boxZ=.2f*delta;actor.floorY+=.05f*delta;actor.mSwingTime=1;
            auto s=captureReplicated(actor,pack,memory,100+delta);
            if (delta>=1 && delta<=4) {
                assert(s.replicated && std::abs(s.forward-.2)<1.e-6 && std::abs(s.vertical-.05)<1.e-6);
            } else assert(!s.replicated && s.forward==0. && s.vertical==0.);
            assert(s.attack==(delta==1));
        }
        actor.boxZ+=12.f;
        auto warp=captureReplicated(actor,pack,memory,101);
        assert(warp.forward==0. && warp.vertical==0.);
        actor.mTickCount=103;actor.boxZ+=.4f;
        auto live=captureReplicated(actor,pack,memory);
        assert(!live.replicated && live.forward==0.);
    }
    MovesSwing p;
    Item plain{},food{Anim::Eat,true},drink{Anim::Drink};
    unsigned steps=0;
    auto next=[&](){++steps;++p.mTickCount;return capture(p,pack);};
    auto press=[&](ActorSwingSource src=ActorSwingSource::Attack,HandSlot h=HandSlot::Mainhand){assert(p.run(src,h)==p.simAccepted);};
    auto first=next();
    assert(first.actor==0xB10CFFFF80000031ULL && first.dimension==0 && first.tick==1);
    p.pos={-.25f,.4f,.15f};p.context.axes={.6f,.8f};
    p.context.raw.buttons.set(unsigned(MoveInputState::Flag::SprintDown));
    auto move=next();
    assert(move.flightSprint && !move.sprint);
    p.context.raw.buttons.reset();
    assert(move.hasAxes && std::abs(move.inputForward-.8)<1.e-5 && std::abs(move.inputRight+.6)<1.e-5);
    assert(std::abs(move.right-.25)<1.e-5&&std::abs(move.forward-.15)<1.e-5&&std::abs(move.vertical-.4)<1.e-5&&move.directionMagnitude>.999);
    p.angle.y=90;p.pos.x-=.3f;p.pos.z+=.2f;
    move=next();assert(move.bodyYaw==90.f && !move.flightSprint && std::abs(move.forward-.3)<1.e-5&&std::abs(move.right+.2)<1.e-5);
    p.pos.x+=16;assert(next().forward==0);
    p.ground=false;p.swim=p.immersed=true;p.floorY=2.8f;p.mScale=.8f;
    auto atDepth=next();
    assert(atDepth.swimming && !atDepth.wading && std::abs(atDepth.line.feet-2.8)<1.e-6 &&
           std::abs(atDepth.line.eye-1.62)<1.e-6 && std::abs(atDepth.line.scale-.8)<1.e-6 &&
           std::abs(atDepth.line.level-3.-8./9.)<1.e-6);
    p.world.loaded=false;
    assert(!std::isfinite(next().line.level));
    p.world.loaded=true;p.swim=p.immersed=false;p.ground=true;p.floorY=10.f;p.mScale=1.f;
    p.ground=false;p.fly=true;p.sprint=true;p.swim=p.climb=p.crawl=p.immersed=true;p.glide=true;p.fall=4.5f;p.angle.x=37;
    move=next();assert(!move.grounded&&move.gliding&&!move.flying&&move.sprint&&move.swimming&&!move.crawling&&!move.climbing&&move.underwater&&move.fallDistance==4.5&&move.pitch==37.);
    p.fly=p.swim=p.immersed=p.glide=p.climb=p.crawl=p.sprint=false;p.ground=true;
    {
        p.world.floor.id="minecraft:oak_fence";
        auto fence=next();assert(fence.fence && fence.dive.traversal);
        Controller feet;
        fence.emote="hello";feet.pose(pack,fence,1);
        assert(feet.state().balance=="fence_position" && feet.state().emote.empty());
        p.world.floor.id="minecraft:stone";p.immersed=true;p.floorY=2;
        p.world.pool=true;
        auto water=next();assert(!water.wading);
        p.immersed=false;p.shallow=true;
        water=next();assert(water.wading);
        feet.pose(pack,water,1);assert(feet.state().balance=="walk_on_water_position");
        p.floorY=3.8f;p.shallow=false;p.ground=false;
        auto hop=next();assert(!hop.wading && hop.nearShallow);
        feet.pose(pack,hop,1);assert(feet.state().balance=="walk_on_water_position");
        p.floorY=4.7f;auto away=next();feet.pose(pack,away,1);
        assert(!away.nearShallow && feet.state().balance.empty());
        p.ground=true;p.world.pool=false;p.floorY=10;
    }
    p.world.floor.id="minecraft:oak_stairs";
    assert(next().dive.traversal);
    p.ground=false;
    p.context.raw.buttons.set(0).set(3);
    move=next();
    assert(move.dive.jump && move.dive.sneak && move.dive.clear && move.dive.water>6.);
    p.context.raw.buttons.reset();
    assert(move.projectedFall==8.);
    p.world.projectedY=4.375f; assert(next().projectedFall==5.625);
    p.world.projectedY=-100.f; assert(next().projectedFall==64.);
    p.world.projectedY=2.f;
    auto rays=p.world.rays;
    p.velocity.y=.2f; assert(next().projectedFall==0.);
    p.velocity.y=-.62f; p.world.loaded=false; assert(next().projectedFall==0.);
    p.world.loaded=true; p.ground=true; assert(next().projectedFall==0.);
    p.ground=false; p.glide=true; assert(next().projectedFall==0.);
    p.glide=false; assert(p.world.rays==rays);
    p.world.blocked=true;assert(!next().dive.clear);
    p.world.blocked=false;p.world.loaded=false;assert(!next().dive.clear);
    p.world.loaded=true;p.world.water.depth=1;assert(!next().dive.clear);
    p.world.water.depth=0;p.world.water.mat.mType=Mat::Lava;
    move=next();assert(!move.dive.clear && move.dive.lava>6.);
    p.world.water.mat.mType=Mat::Water;p.world.floor.id="minecraft:stone";p.ground=true;
    p.crawl=true;p.shallow=true;assert(!next().crawling);
    p.shallow=false;assert(next().crawling);p.crawl=false;
    Ride boat{"minecraft:oak_boat"};p.rider=&boat;auto passenger=next();p.rider=nullptr;
    assert(passenger.riding==boat.id && std::abs(passenger.vehicleSpeed-.3)<1.e-5);
    assert(passenger.vehicleActor==731 && passenger.vehicleYaw==34.f &&
           passenger.vehicleVertical==.24f && passenger.vehicleHorizontal==.18f);
    std::array pairs{
        "SWORD iron_sword","PICKAXE golden_pickaxe","AXE wooden_axe","HOE copper_hoe","SHOVEL diamond_shovel",
        "SHIELD shield","MACE mace","FLINT flint_and_steel","SHEARS shears","CROSSBOW crossbow","MAP filled_map",
        "THROWABLE wind_charge","SPEAR iron_spear","TRIDENT trident","LANTERN soul_lantern","TORCH redstone_torch",
        "SPYGLASS spyglass","BRUSH brush","HORNS goat_horn","BUNDLE cyan_bundle","CONSUMABLE milk_bucket","BOW bow",
        "FISHING_ROD fishing_rod","EMPTY_BUCKET bucket","FILLED_BUCKET pufferfish_bucket"};
    std::set<std::string> groups;
    for(auto pair:pairs){
        std::string token=pair;auto k=token.find(' ');
        p.primary={"minecraft:"+token.substr(k+1),&plain,42};
        auto observed=next();assert(observed.group==token.substr(0,k));
        groups.insert(observed.group);
    }
    assert(groups.size()==pack.compat.at("item_groups").size());
    p.primary={"other:iron_sword",&plain,6};assert(next().group.empty());
    p.primary={"minecraft:iron_sword",&plain,5};
    for(auto src:{ActorSwingSource::None,ActorSwingSource::Event,ActorSwingSource::Build,ActorSwingSource::Interact,ActorSwingSource::DropItem,ActorSwingSource::ThrowItem,ActorSwingSource::UseItem}){
        press(src);auto muted=next();assert(!muted.attack&&!muted.mining);
    }
    p.simAccepted=false;press();assert(!next().attack);p.simAccepted=true;
    press(ActorSwingSource::Attack,HandSlot::Offhand);assert(!next().attack);
    p.ground=false;p.fall=2.5f;
    press();p.ground=true;p.fall=0.f;
    move=next();assert(move.attack && move.attackStart && !move.attackStart->grounded &&
                       move.attackStart->fall==2.5 && move.grounded && move.fallDistance==0.);
    move=next();assert(!move.attack && !move.attackStart);
    press(ActorSwingSource::Mine);move=next();assert(!move.attack&&move.mining);
    p.mDestroyingBlock=true;press();move=next();assert(move.mining&&!move.attack);p.mDestroyingBlock=false;
    p.usingTicks=3;p.active=p.primary;press();assert(!next().attack);p.usingTicks=0;
    press();p.usingTicks=1;assert(!next().attack);p.usingTicks=0;
    p.other={"minecraft:apple",&food,7};p.handInfo.mContainerId=ContainerID::Offhand;p.active=p.other;p.usingTicks=4;
    move=next();assert(move.occupied&&move.left&&move.usingItem&&move.phase=="eating"&&move.group=="CONSUMABLE");
    p.active.user=23;assert(!next().usingItem);p.other={"minecraft:potion",&drink,9};p.active=p.other;assert(next().phase=="drinking");p.usingTicks=0;
    p.other={"minecraft:shield",&plain,15};p.block=true;press();move=next();assert(move.shield&&move.left&&move.occupied&&!move.attack);
    p.shieldHit=true;assert(next().hurt);assert(!next().hurt);p.block=p.shieldHit=false;
    p.context.mValue=9;assert(next().hurt);p.context.mValue=8;assert(!next().hurt);p.context.mValue=0;
    for(int mutate=0;mutate<8;++mutate){
        press();switch(mutate){
        case 0:++p.hotbar;break;case 1:++p.primary.token;break;case 2:++p.id.rawID;break;case 3:++p.dim;break;
        case 4:p.mLevel=&p.scene2;break;case 5:p.mTickCount-=4;break;case 6:p.mTickCount+=2;break;case 7:resetCapture();break;}
        assert(!next().attack);
    }
    p.primary={"minecraft:iron_spear",&plain,21};
    auto start=std::chrono::steady_clock::now();
    press();auto hit=next();
    assert(hit.attack && hit.spearStart && *hit.spearStart>=start && *hit.spearStart<=std::chrono::steady_clock::now());
    assert(!next().spearStart);
    press(ActorSwingSource::Mine);assert(next().spearStart);
    press(ActorSwingSource::Mine);assert(!next().spearStart);
    press(ActorSwingSource::Attack,HandSlot::Offhand);assert(!next().spearStart);
    p.simAccepted=false;press();assert(!next().spearStart);p.simAccepted=true;
    p.primary={"minecraft:trident",&plain,23};press();assert(!next().spearStart);
    p.other={"minecraft:crossbow",&plain,22};
    p.other.mChargedItem=&p.primary;
    move=next();assert(!move.charged && move.chargedCrossbow);
    p.other={"minecraft:arrow",&plain,24};
    p.primary={"minecraft:crossbow",&plain,22};assert(!next().charged);p.primary.mChargedItem=&p.other;assert(next().charged);
    p.primary={"minecraft:fishing_rod",&plain,25};assert(next().phase.empty());plain.cast=true;
    assert(next().phase=="cast");assert(next().phase.empty());plain.cast=false;assert(next().phase=="reel");
    p.primary={"minecraft:snowball",&plain,36};p.other={};
    auto who=punchy_moves::events::User{p.id.rawID,reinterpret_cast<std::uintptr_t>(p.mLevel),p.dim,p.hotbar};
    auto fire=[&]() { events::inbox.record(0,{who,p.mTickCount,0,p.primary.id,false,false,true},true); };
    fire();
    p.primary={};
    auto last=next();
    assert(last.instant.group=="THROWABLE" && last.item.empty() && !last.usingItem && !last.attack);
    Controller shots;
    shots.pose(pack,last,1);
    assert(shots.state().item=="throw_throwable_right");
    assert(next().instant.group.empty());
    p.primary={"minecraft:bucket",&plain,37};
    fire();p.primary={"minecraft:water_bucket",&plain,38};
    auto fill=next();assert(fill.instant.group=="EMPTY_BUCKET" && fill.group=="FILLED_BUCKET");
    shots.pose(pack,fill,1);
    assert(shots.state().item=="bucket_empty_filling_up_two_handed_right");
    fire();++p.hotbar;assert(next().instant.group.empty());
    p.other={"minecraft:shield",&plain,15};p.block=true;
    auto block=next();shots.pose(pack,block,1);assert(block.shield && block.left);
    events::inbox.record(0,{who,p.mTickCount,0,p.other.id,true,true,true},true);
    p.other={};p.block=false;
    auto broken=next();shots.pose(pack,broken,1);
    assert(broken.brokenShield && broken.brokenLeft && shots.state().reaction=="shield_break_left");
    assert(!next().brokenShield);
    p.primary={"minecraft:iron_sword",&plain,5};p.other={};
    {
        Controller dress;
        auto show=[&](){dress.pose(pack,next(),1);return dress.state().equipment;};
        p.armor[0]={"minecraft:iron_helmet",&plain,102};
        assert(show().empty());
        p.armor[0].aux=12;assert(show().empty());
        p.armor[0]={};assert(show().empty());
        p.armor[0]={"minecraft:diamond_helmet",&plain,103};
        assert(show()=="armor_in_helmet");
        for(int i=0;i<18;++i)show();
        assert(show().empty());
        for(int j=1;j<4;++j) {
            p.armor[j]={"minecraft:armor",&plain,105+j};
            assert(show()=="armor_in");
            for(int i=0;i<18;++i)show();
            p.armor[j]={};assert(show().empty());
        }
        p.other={"minecraft:diamond_pickaxe",&plain,212};assert(show().empty());
        std::swap(p.primary,p.other);
        assert(show()=="tool_item_in_right");
        p.primary={"minecraft:stick",&plain,35};assert(show().empty());
        p.fly=true;std::swap(p.primary,p.other);p.armor[2]={"minecraft:armor",&plain,111};
        assert(show().empty());p.fly=false;assert(show().empty());
        auto fallback=pack;
        fallback.compat["defaults"]["animations"].erase("item_change");
        Controller swap;
        swap.pose(fallback,next(),1);std::swap(p.primary,p.other);
        swap.pose(fallback,next(),1);assert(swap.state().equipment=="item_switch");
        p.primary={"minecraft:iron_sword",&plain,5};p.other={};
    }
    Controller controller;auto step=[&](){controller.pose(pack,next(),1);};
    for(int i=0;i<25;++i)step();
    press();step();
    assert(!controller.state().item.empty());
    std::cout<<"PASS "<<steps<<" tick samples, 64-bit identity, "<<groups.size()<<" groups, muted swings, stale events, hand/scene transitions and "<<controller.state().item<<"\n";
    assert(unhookCapture());
}
