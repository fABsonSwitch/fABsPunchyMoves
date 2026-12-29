#include "MovesEvents.h"
#include "ll/api/memory/Hook.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/network/LegacyClientNetworkHandler.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/network/packet/AddActorPacket.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/gamemode/GameMode.h"
#include "mc/world/gamemode/SurvivalMode.h"
#include "mc/world/gamemode/InteractionResult.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/ItemUseMethod.h"
#include "mc/world/level/Level.h"

namespace punchy_moves::events {
namespace {
using NativePlayer=::Player;
bool usable(NativePlayer& p) {
    return p.isLocalPlayer() && !p.mRemoved && p.mLevel && p.hasRuntimeID() && p.isAlive() && !p.isSpectator();
}
User user(LocalPlayer& p) {
    return {std::uint64_t(p.getRuntimeID().rawID),reinterpret_cast<std::uintptr_t>(&p.getLevel()),
            int(p.getDimensionId()),p.getSelectedItemSlot()};
}
ItemStack const& hand(LocalPlayer& p,bool left) { return left?p.getOffhandSlot():p.getCarriedItem(); }
Edge edge(LocalPlayer& p,bool left) {
    auto const& item=hand(p,left);
    if (item.isNull()) return {};
    return {user(p),int(p.mTickCount),int(item.getAuxValue()),item.getTypeName(),
            left,!hand(p,!left).isNull(),item.mCount==1};
}
bool agrees(ItemStack const& held,ItemStackBase const& used) {
    return !held.isNull() && !used.isNull() && held.getId()==used.getId() &&
        held.getAuxValue()==used.getAuxValue() && held.getTypeName()==used.getTypeName();
}
bool used(std::string_view kind,ItemUseMethod method) {
    if (kind=="THROWABLE" || kind=="FIREWORK")
        return method==ItemUseMethod::Throw || (kind=="FIREWORK" && method==ItemUseMethod::Shoot);
    if (kind=="EMPTY_BUCKET") return method==ItemUseMethod::FillBucket;
    if (kind=="FILLED_BUCKET") return method==ItemUseMethod::PourBucket;
    return (kind=="SHEARS" || kind=="FLINT") && (method==ItemUseMethod::UseTool || method==ItemUseMethod::Interact);
}
// SurvivalMode delegates to GameMode. Bind a synchronous effect only to
// the outer attempt for that local player and hand.
struct Intent {
    inline static thread_local Intent* active{};
    Intent* parent{active};
    LocalPlayer* local{};
    Edge event;
    bool effect{};
    Intent(NativePlayer& p,HandSlot which,ItemStack const* arg,bool first=true) {
        active=this;
        if (parent || !first || !usable(p) || p.isBlocking() || p.getItemUseDuration()>0 ||
            (which!=HandSlot::Mainhand && which!=HandSlot::Offhand)) return;
        auto& player=static_cast<LocalPlayer&>(p);
        bool left=which==HandSlot::Offhand;
        auto const& held=hand(player,left);
        if (held.isNull() || (arg && !agrees(held,*arg))) return;
        auto kind=group(held.getTypeName());
        if (kind.empty() || (kind=="FIREWORK" && !player.isGliding())) return;
        event=edge(player,left);
        local=&player;
    }
    ~Intent(){active=parent;}
    void finish(bool accepted) {
        if (!local || !usable(*local) || int(local->mTickCount)!=event.tick || user(*local)!=event.user) return;
        auto const& now=hand(*local,event.left);
        auto id=now.isNull()?std::string{}:now.getTypeName();
        if (!event.matches(user(*local),event.tick,id,now.isNull()?-1:now.getAuxValue())) return;
        inbox.record(unsigned(local->getClientSubId()),std::move(event),accepted || effect,local->isCreative());
    }
    void confirm(NativePlayer& p,ItemStackBase const& stack,ItemUseMethod method) {
        auto* root=this;
        while (root->parent) root=root->parent;
        if (root->local==&p && !stack.isNull() && stack.getTypeName()==root->event.id &&
            stack.getAuxValue()==root->event.aux && used(group(root->event.id),method)) root->effect=true;
    }
};

#define MOVES_INSTANT_HOOKS(Prefix, Mode) \
LL_TYPE_INSTANCE_HOOK(Prefix##Air,ll::memory::HookPriority::Normal,Mode,&Mode::$useItem, \
    bool,::ItemStack& stack,::HandSlot which) { \
    Intent pending(mPlayer,which,&stack); \
    auto result=origin(stack,which); \
    pending.finish(result);return result; \
} \
LL_TYPE_INSTANCE_HOOK(Prefix##Block,ll::memory::HookPriority::Normal,Mode,&Mode::$useItemOn, \
    ::InteractionResult,::ItemStack& stack,::BlockPos const& pos,uchar face,::Vec3 const& hit, \
    ::HandSlot which,::Block const* block,bool first) { \
    Intent pending(mPlayer,which,&stack,first); \
    auto result=origin(stack,pos,face,hit,which,block,first); \
    pending.finish(result.mSuccess);return result; \
} \
LL_TYPE_INSTANCE_HOOK(Prefix##Entity,ll::memory::HookPriority::Normal,Mode,&Mode::$interact, \
    bool,::Actor& target,::Vec3 const& location,::HandSlot which) { \
    Intent pending(mPlayer,which,nullptr); \
    auto result=origin(target,location,which); \
    pending.finish(result);return result; \
}
MOVES_INSTANT_HOOKS(Base,GameMode)
MOVES_INSTANT_HOOKS(Client,SurvivalMode)
#undef MOVES_INSTANT_HOOKS

LL_TYPE_INSTANCE_HOOK(Effect,ll::memory::HookPriority::Normal,NativePlayer,&NativePlayer::$useItem,
    void,::ItemStackBase& stack,::ItemUseMethod method,bool consume) {
    if (Intent::active) Intent::active->confirm(*this,stack,method);
    else if (usable(*this) && !stack.isNull() && used(group(stack.getTypeName()),method)) {
        auto& p=static_cast<LocalPlayer&>(static_cast<NativePlayer&>(*this));
        bool main=agrees(hand(p,false),stack),off=agrees(hand(p,true),stack);
        if (main!=off) {
            Intent pending(p,off?HandSlot::Offhand:HandSlot::Mainhand,nullptr);
            origin(stack,method,consume);
            pending.finish(true);
            return;
        }
    }
    origin(stack,method,consume);
}

LL_TYPE_INSTANCE_HOOK(Broken,ll::memory::HookPriority::Normal,ItemStackBase,&ItemStackBase::hurtAndBreak,
    bool,int damage,::Actor* owner) {
    if (damage<=0 || !owner || !owner->isLocalPlayer() || isNull() || getTypeName()!="minecraft:shield")
        return origin(damage,owner);
    auto& p=static_cast<LocalPlayer&>(*owner);
    bool main=agrees(hand(p,false),*this),off=agrees(hand(p,true),*this);
    if (!usable(p) || main==off) return origin(damage,owner);
    auto pending=edge(p,off);
    bool result=origin(damage,owner);
    if (result && usable(p) && user(p)==pending.user) inbox.record(unsigned(p.getClientSubId()),std::move(pending),true);
    return result;
}

std::string_view projectile(ActorType type) {
    switch (type) {
    case ActorType::Snowball:return "minecraft:snowball";
    case ActorType::ThrownEgg:return "minecraft:egg";
    case ActorType::Enderpearl:return "minecraft:ender_pearl";
    case ActorType::ExperiencePotion:return "minecraft:experience_bottle";
    case ActorType::ThrownPotion:return "minecraft:splash_potion";
    case ActorType::LingeringPotion:return "minecraft:lingering_potion";
    case ActorType::WindChargeProjectile:return "minecraft:wind_charge";
    case ActorType::FireworksRocket:return "minecraft:firework_rocket";
    default:return {};
    }
}
using Added=void(LegacyClientNetworkHandler::*)(NetworkIdentifier const&,AddActorPacket const&);
LL_TYPE_INSTANCE_HOOK(Shot,ll::memory::HookPriority::Normal,LegacyClientNetworkHandler,
    static_cast<Added>(&LegacyClientNetworkHandler::$handle),void,
    ::NetworkIdentifier const& source,::AddActorPacket const& packet) {
    if (!inbox.awaiting.load()) return origin(source,packet);
    auto* p=mClient.getLocalPlayer();
    if (!p || !usable(*p) || p->getLevel().getRuntimeEntity(*packet.mRuntimeId,false)) return origin(source,packet);
    origin(source,packet);
    if (p!=mClient.getLocalPlayer() || !usable(*p) || !p->isCreative() || !p->hasUniqueID()) return;
    auto* a=p->getLevel().getRuntimeEntity(*packet.mRuntimeId,false);
    if (!a || a->mRemoved || a->getOwnerId()!=p->getOrCreateUniqueID()) return;
    inbox.confirm(unsigned(p->getClientSubId()),user(*p),int(p->mTickCount),projectile(a->getEntityTypeId()));
}
std::array<bool,9> hooks{};
template<class H> bool attach(unsigned i) { return hooks[i]=hooks[i] || H::hook()>=0; }
template<class H> void detach(unsigned i) { if (hooks[i] && H::unhook()) hooks[i]=false; }
} // namespace
bool start() {
    if (attach<BaseAir>(0) && attach<BaseBlock>(1) && attach<BaseEntity>(2) &&
        attach<ClientAir>(3) && attach<ClientBlock>(4) && attach<ClientEntity>(5) &&
        attach<Effect>(6) && attach<Broken>(7) && attach<Shot>(8)) return true;
    stop();return false;
}
bool stop() {
    detach<Shot>(8);detach<Broken>(7);detach<Effect>(6);
    detach<ClientEntity>(5);detach<ClientBlock>(4);detach<ClientAir>(3);
    detach<BaseEntity>(2);detach<BaseBlock>(1);detach<BaseAir>(0);
    inbox.reset();
    return std::none_of(hooks.begin(),hooks.end(),[](bool x){return x;});
}
} // namespace punchy_moves::events
