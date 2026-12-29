#include "MovesFaceRender.h"
#include "MovesFaceGeometry.h"
#include "MovesCamera.h"
#include "MovesSample.h"
#include "MovesDiagnostics.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/gui/screens/ScreenContext.h"
#include "mc/client/model/models/DataDrivenModel.h"
#include "mc/client/options/IOptionRegistry.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/client/renderer/BaseActorRenderContext.h"
#include "mc/client/renderer/RenderMaterialGroup.h"
#include "mc/client/renderer/Tessellator.h"
#include "mc/client/renderer/TessellatorQuadInfo.h"
#include "mc/client/renderer/actor/ActorResourceDefinition.h"
#include "mc/client/renderer/actor/ActorRenderData.h"
#include "mc/client/renderer/actor/ActorTextureInfo.h"
#include "mc/client/renderer/game/ItemInHandRenderer.h"
#include "mc/common/client/renderer/helpers/MeshHelpers.h"
#include "mc/deps/core/math/Vec4.h"
#include "mc/deps/core/renderer/RenderMaterialInfo.h"
#include "mc/deps/core/resource/ResourceLocation.h"
#include "mc/deps/core/string/HashedString.h"
#include "mc/deps/minecraft_renderer/renderer/BedrockTextureData.h"
#include "mc/deps/minecraft_renderer/renderer/IsMissingTexture.h"
#include "mc/deps/minecraft_renderer/renderer/MaterialPtr.h"
#include "mc/deps/minecraft_renderer/renderer/RenderMaterial.h"
#include "mc/deps/minecraft_renderer/renderer/TexturePtr.h"
#include "mc/deps/minecraft_renderer/resources/ClientTexture.h"
#include "mc/deps/minecraft_renderer/resources/OffscreenCaptureDescription.h"
#include "mc/deps/minecraft_renderer/resources/PBRTexturePtrs.h"
#include "mc/deps/minecraft_renderer/resources/ServerTexture.h"
#include "mc/deps/renderer/Camera.h"
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/util/MolangScriptArg.h"
#include "mc/util/molang/ExpressionNode.h"
#include "mc/world/actor/ActorFlags.h"
#include "mc/world/actor/RenderParams.h"
#include "mc/world/actor/animation/AnimationComponent.h"
#include "mc/world/actor/player/AnimatedImageData.h"
#include "mc/world/actor/player/SerializedSkinImpl.h"
#include "mc/world/actor/player/SerializedSkinRef.h"
#include <algorithm>
#include <atomic>
#include <memory>

namespace punchy_moves::face {
namespace {
struct Frame {
    std::uint64_t actor{};
    std::uintptr_t token{};
    int dimension{},tick{},scan{},still{},hurt{12};
    unsigned width{},height{};
    bool behind{};
    Cue expression{};
    std::optional<Layout> layout;
};
std::array<std::atomic<std::shared_ptr<Frame const>>,4> published;
struct Pass {
    std::weak_ptr<Frame const> frame;
    std::int64_t serial{};
    float alpha{};
};
thread_local std::array<Pass,4> last;

enum class Stage { Ineligible,Layout,View,Pose,Texture,Material,Closed,Turn,Failure,Scope,Idle };
template<class... Args> void note(Stage stage,Args const&... args) noexcept {
#ifdef PUNCHY_MOVES_TRACE
    static std::atomic<unsigned> samples[11]{};
    auto n=++samples[unsigned(stage)];
    if (n<=4 || n%500==0) try { trace::write("Face",unsigned(stage),n,args...); } catch (...) {}
#else
    (void)stage;
    (void)sizeof...(args);
#endif
}
std::uintptr_t signature(::SerializedSkinImpl const& skin) {
    return reinterpret_cast<std::uintptr_t>(skin.mSkinImage->mImageBytes.data());
}
bool suitable(::SerializedSkinImpl const& skin) {
    auto const& image=*skin.mSkinImage;
    return classic(*skin.mDefaultGeometryName,skin.mIsPersona,!skin.mSkinAnimatedImages->empty(),
                   skin.mOverridesPlayerAppearance) &&
           image.imageFormat==::mce::ImageFormat::RGBA8Unorm && image.mDepth<=1 &&
           image.mImageBytes.data();
}
void capture(unsigned slot,::LocalPlayer& player,Sample const& s,bool playing) {
    auto& cell=published[slot];
    auto const& skin=player.mSkin.get();
    if (!s.actor || s.foreign || s.spectator || player.mRemoved || !player.mLevel ||
        !player.hasRuntimeID() || std::uint64_t(player.getRuntimeID().rawID)!=s.actor ||
        !skin || !skin->mSkinImpl.get()) { cell.store(nullptr);return; }
    auto const& data=skin->mSkinImpl.get()->mObject;
    auto const& image=*data.mSkinImage;
    if (!suitable(data)) {
        note(Stage::Ineligible,"image",image.mWidth,image.mHeight,unsigned(image.imageFormat),
             "persona",bool(data.mIsPersona),"override",bool(data.mOverridesPlayerAppearance),
             "animated",!data.mSkinAnimatedImages->empty(),"geometry",
             classic(*data.mDefaultGeometryName,false,false,false));
        cell.store(nullptr);return;
    }
    auto previous=cell.load();
    auto f=std::make_shared<Frame>();
    f->actor=s.actor;f->tick=s.tick;f->dimension=s.dimension;f->token=signature(data);
    f->expression=cue(s.group,s.usingItem,s.charged,s.left,playing);
    f->width=image.mWidth;f->height=image.mHeight;
    bool match=previous && previous->actor==s.actor && previous->dimension==s.dimension &&
               previous->token==f->token && previous->width==f->width && previous->height==f->height &&
               s.tick>=previous->tick && std::int64_t(s.tick)-previous->tick<=4;
    if (match && std::int64_t(s.tick)-previous->scan<40) {
        f->layout=previous->layout;
        f->scan=previous->scan;
    } else {
        auto grid=normalize({image.mWidth,image.mHeight,{image.mImageBytes.data(),image.mImageBytes.size()}});
        if (grid) f->layout=detect(*grid);
        f->scan=s.tick;
        note(Stage::Layout,"image",f->width,f->height,"pair",bool(f->layout),
             "solid",f->layout && f->layout->solid,"row",f->layout?f->layout->pair.eyes[0].y:-1);
    }
    if (match) {
        int delta=s.tick-previous->tick;
        if (s.grounded && std::hypot(s.forward,s.right)<.001 && !s.usingItem &&
            !s.attack && !s.mining && !s.hurt && s.riding.empty())
            f->still=std::min(2000,previous->still+delta);
        f->hurt=std::min(12,previous->hurt+delta);
        f->behind=previous->behind;
    }
    if (s.hurt) { f->hurt=0;f->behind=s.hurtBackward; }
    cell.store(std::move(f));
}
bool submit(::BaseActorRenderContext& ctx,::LocalPlayer& player,glm::mat4 const& model,
            ::mce::TexturePtr const& skin,Geometry const& geometry) {
    auto& screen=ctx.mScreenContext;
    auto& stack=*screen.camera.worldMatrixStack;
    if (stack.stack->empty()) { note(Stage::Material,"empty stack");return false; }
    if (*stack.top()._m!=glm::mat4(1.f)) {
        auto& m=*stack.top()._m;
        note(Stage::Material,"non-identity",m[0].x,m[1].y,m[2].z,m[3].w);
        return false;
    }
    auto service=screen.tessellator.mBufferResourceService.lock();
    if (!service) { note(Stage::Material,"service");return false; }
    constexpr auto name="entity_alphatest_one_sided";
    ::mce::MaterialPtr material(::mce::RenderMaterialGroup::switchable(),HashedString(name));
    auto const& info=material.mRenderMaterialInfoPtr.get();
    if (!info || !info->mPtr || info->mHashedName->getString()!=name) {
        note(Stage::Material,"unavailable");return false;
    }
    ::Tessellator local(service);
    local.begin({},::mce::PrimitiveMode::TriangleList,int(geometry.size)*6,false);
    for (unsigned i=0;i<geometry.size;++i) {
        auto& q=geometry.quads[i];
        for (int k:{0,1,2,0,2,3}) {
            local.mNextUV[0]->emplace(q.u,q.v);
            local.mNextNormal->emplace(glm::vec3(0,0,-1),0.f);
            local.vertex(k<2?q.x0:q.x1,k==1 || k==2?q.y1:q.y0,q.z);
        }
    }
    using Binding=std::variant<std::monostate,::mce::TexturePtr,::mce::ClientTexture,::mce::ServerTexture>;
    Binding texture(std::in_place_type<::mce::TexturePtr>,skin);
    auto scope=stack.push(false);
    *stack.getTop()._m=model;
    ctx.mItemInHandRenderer.setupShaderParameters(screen,ctx,player,ctx.mFrameAlpha);
    MeshHelpers::renderMeshImmediately(screen,local,material,texture,OffscreenCaptureDescription{});
    return true;
}
void render(::BaseActorRenderContext& ctx,::LocalPlayer& player,std::int64_t serial,glm::mat4 const& head) {
    auto& screen=ctx.mScreenContext;
    auto slot=unsigned(screen.subClientId);
    float alpha=ctx.mFrameAlpha;
    if (slot>=published.size() || !(alpha>=0 && alpha<=1) || !ctx.mImpl ||
        ctx.mClientInstance.getLocalPlayer()!=&player || !player.hasRuntimeID() ||
        !player.isAlive() || player.mRemoved || !player.mLevel || player.isSpectator() ||
        player.isSleeping() || player.isInvisible() || !player.mAnimationComponent ||
        player.getStatusFlag(ActorFlags::IsInUi) || ctx.mIsRenderingOnMap ||
        screen.isDrawingFirstPersonObjects || screen.isCapturingPanorama || screen.isDrawingUI ||
        screen.isDrawingPersistentUIElement || screen.isDrawingEditorSelectionHighlight) return;
    int view=ctx.mClientInstance.getOptions().getPlayerViewPerspective();
    if (view!=1 && view!=2) return;
    auto f=published[slot].load();
    note(Stage::Scope,"view",view,"published",bool(f),"tick",f && f->tick==int(player.mTickCount),
         "match",f && bool(f->layout));
    if (!f || !f->layout || f->tick!=int(player.mTickCount) || f->dimension!=int(player.getDimensionId()) ||
        f->actor!=std::uint64_t(player.getRuntimeID().rawID) || camera::hideAvatar(slot,f->actor,f->tick)) return;
    auto& prior=last[slot];
    if (prior.serial==serial && prior.alpha==alpha && prior.frame.lock()==f) return;
    auto const& skin=player.mSkin.get();
    if (!skin || !skin->mSkinImpl.get()) return;
    auto const& data=skin->mSkinImpl.get()->mObject;
    if (!suitable(data) || signature(data)!=f->token) { note(Stage::View,"skin changed");return; }
    auto& params=*player.mAnimationComponent->mRenderParams;
    if (params.mActor!=&player || params.mShadowContext==ShadowContext::ShadowOnly ||
        params.mShadowContext==ShadowContext::PlayerShadowMapOnly) {
        note(Stage::View,"shadow or owner");return;
    }
    auto model=params.mModel.lock();
    if (!model) { note(Stage::View,"model");return; }
    auto resource=model->mResourceDefinition.lock();
    if (!resource) { note(Stage::View,"resource");return; }
    auto& textures=*resource->mTextureMap;
    auto entry=std::find_if(textures.begin(),textures.end(),[](auto const& pair) {
        return pair.first=="default";
    });
    if (entry==textures.end()) { note(Stage::Texture,"absent");return; }
    auto const& texture=entry->second.mTexturePtrs->mColorTexture.get();
    if (!texture.mResourceLocationPtr || !texture.mClientTexture ||
        !(unsigned(texture.mClientTexture->mTextureLoadState)&unsigned(TextureLoadState::LoadedBit)) ||
        texture.mClientTexture->mIsMissingTexture!=IsMissingTexture::No) {
        note(Stage::Texture,"loading");return;
    }
    auto const& desc=*texture.mClientTexture->mTextureDescription;
    if (desc.mWidth!=f->width || (desc.mHeight!=f->height && desc.mHeight!=f->width)) {
        note(Stage::Texture,"dimensions",desc.mWidth,desc.mHeight);return;
    }
    auto body=player.getInterpolatedBodyRot(alpha);
    auto yaw=std::remainder(player.getInterpolatedHeadRot(alpha)-body,360.f);
    auto look=player.getViewVector(alpha);
    auto pitch=glm::degrees(std::asin(std::clamp(-look.y,-1.f,1.f)));
    auto signal=sample(std::uint32_t(f->actor),float(f->tick)+alpha,float(f->still)+alpha,
                       pitch,yaw,float(f->hurt)+alpha,f->behind,f->expression);
    auto geometry=compose(*f->layout,signal,desc.mHeight==desc.mWidth?64:32);
    if (!geometry.size) { note(Stage::Idle,"view",view);return; }
    float scale=.9375f;
    for (auto const& [key,expr]:*resource->mActorScripts) if (key.getString()=="scale") {
        auto value=std::get_if<float>(&*expr.mImpl);
        if (!value) { note(Stage::Pose,"dynamic scale");return; }
        scale=*value;break;
    }
    auto feet=player.getInterpolatedPosition(alpha)+(player.getFeetPos()-player.getPosition())-
              *ctx.mImpl->mCameraPosition;
    float glide{};
    if (player.isGliding()) {
        auto angles=::ActorRenderData::getDamageOrGlidingXYRotation(player,alpha,false);
        if (angles) glide=angles->first;
    }
    auto world=headTransform({feet.x,feet.y,feet.z},body,scale*float(player.mScale),head,glide);
    if (!world) { note(Stage::Pose,"transform");return; }
    if (!submit(ctx,player,*world,texture,geometry)) return;
    prior={f,serial,alpha};
    note(signal.lid>.25f?Stage::Closed:Stage::Turn,"quads",geometry.size,
         "view",view,"scale",scale,"lid",signal.lid,"pitch",pitch,"yaw",yaw);
}
} // namespace
void reset() noexcept { for (auto& slot:published) slot.store(nullptr); }
void publish(unsigned slot,::LocalPlayer& player,Sample const& sample,bool playing) noexcept {
    if (slot>=published.size()) return;
    try { capture(slot,player,sample,playing); }
    catch (...) { published[slot].store(nullptr);note(Stage::Failure,"capture"); }
}
void draw(::BaseActorRenderContext& ctx,::LocalPlayer& player,std::int64_t serial,
          glm::mat4 const& head) noexcept {
    try { render(ctx,player,serial,head); }
    catch (...) { note(Stage::Failure,"draw"); }
}
} // namespace punchy_moves::face
