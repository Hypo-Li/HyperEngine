#include "DecalRenderer.h"
#include "../../Framework/Entity.h"
#include "../../Framework/Scene.h"
#include "../../Context.h"

#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/Drawable/DecalRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <glm/gtc/matrix_transform.hpp>

namespace hyp
{
    REGISTER_CLASS(DecalRenderer)

    namespace
    {
        constexpr float kMinDecalSize = 0.001f;

        float3 clampDecalSize(float3 decalSize)
        {
            return glm::max(decalSize, float3(kMinDecalSize));
        }
    }

    DecalRenderer::~DecalRenderer() noexcept
    {
    }

    void DecalRenderer::onRegister()
    {
        mDecalSize = clampDecalSize(mDecalSize);

        MaterialProxyHandle materialHandle;
        if (mMaterial)
            materialHandle = mMaterial->getOrCreateMaterialProxy();

        auto& renderFrontend = Context::get().getRenderFrontend();
        mProxyHandle = renderFrontend.allocateProxyHandle<ProxyType::Decal_Render>();

        auto& transform = getEntity()->getTransform();
        Scene* scene = getScene();
        SceneProxyHandle sceneProxyHandle = scene->getOrCreateSceneProxy();

        renderFrontend.enqueueLambda(
            [proxyHandle = mProxyHandle,
            materialHandle,
            bounds = computeBounds(),
            worldMatrix = computeWorldMatrix(),
            mobility = getEntity()->getMobility(),
            visible = getEntity()->isEffectivelyVisible(),
            renderMask = Context::get().getRenderTagRegistry().getBuiltinDecalMask(),
            sortOrder = mSortOrder,
            owner = getGuid(),
            sceneProxyHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);
                proxyManager.createProxy(proxyHandle, *sceneProxy, DecalRenderProxy::Desc{
                    .drawable = {
                        .instance = { .visible = visible, .mobility = mobility, .worldMatrix = worldMatrix },
                        .bounds = bounds,
                        .renderMask = renderMask,
                        .sortOrder = sortOrder,
                        .owner = owner
                    },
                    .material = materialHandle.isValid() ? proxyManager.getProxy(materialHandle) : nullptr
                });
            }
        );

        scene->registerTransformListener(&transform, this);
    }

    void DecalRenderer::onUnregister()
    {
        Scene* scene = getScene();
        scene->unregisterTransformListener(&getEntity()->getTransform(), this);

        auto& renderFrontend = Context::get().getRenderFrontend();
        renderFrontend.enqueueLambda(
            [proxyHandle = mProxyHandle](FrameContext& context)
            {
                context.getProxyManager().destroyProxy(proxyHandle);
            }
        );

        renderFrontend.freeProxyHandle(mProxyHandle);
        mProxyHandle.reset();
    }

    void DecalRenderer::onVisibilityChanged(bool visible)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, visible](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setVisible(visible);
            }
        );
    }

    void DecalRenderer::onTransformUpdate(const Transform& transform)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            bounds = computeBounds(),
            worldMatrix = computeWorldMatrix()](FrameContext& context)
            {
                DecalRenderProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                proxy->setBounds(bounds);
                proxy->updateInstanceTransform(worldMatrix);
            }
        );
    }

    void DecalRenderer::onMobilityChanged(Mobility mobility)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, mobility](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setMobility(mobility);
            }
        );
    }

    void DecalRenderer::setMaterial(Material* material)
    {
        if (mMaterial == material)
            return;
        mMaterial = material;

        if (!mProxyHandle.isValid())
            return;

        MaterialProxyHandle materialHandle;
        if (material)
            materialHandle = material->getOrCreateMaterialProxy();

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, materialHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                proxyManager.getProxy(proxyHandle)->setMaterial(
                    materialHandle.isValid() ? proxyManager.getProxy(materialHandle) : nullptr
                );
            }
        );
    }

    void DecalRenderer::setDecalSize(float3 decalSize)
    {
        decalSize = clampDecalSize(decalSize);
        if (mDecalSize == decalSize)
            return;
        mDecalSize = decalSize;

        if (mProxyHandle.isValid())
            onTransformUpdate(getEntity()->getTransform());
    }

    void DecalRenderer::setSortOrder(int8_t sortOrder)
    {
        if (mSortOrder == sortOrder)
            return;
        mSortOrder = sortOrder;

        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle, sortOrder](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setSortOrder(sortOrder);
            }
        );
    }

    BoxSphereBoundsd DecalRenderer::computeBounds()
    {
        return BoxSphereBoundsd(Boxd(double3(-1.0), double3(1.0))).transformBy(computeWorldMatrix());
    }

    double4x4 DecalRenderer::computeWorldMatrix() const
    {
        return getEntity()->getTransform().getWorldMatrix() * glm::scale(double4x4(1.0), double3(mDecalSize));
    }

    template <> Type* Reflection::createType<DecalRenderer>()
    {
        auto c = new TClass<DecalRenderer, Renderer>("DecalRenderer");
        c->setDisplayName("Decal Renderer");
        c->addProperty("Material", &DecalRenderer::mMaterial)->addAttribute(attr::AssetPicker{})->setCustomSetter(&DecalRenderer::setMaterial);
        c->addProperty("Decal Size", &DecalRenderer::mDecalSize)->setCustomSetter(&DecalRenderer::setDecalSize)->addAttribute(attr::Range{ 0.001f, 100000.0f, 0.01f });
        c->addProperty("Sort Order", &DecalRenderer::mSortOrder)->setCustomSetter(&DecalRenderer::setSortOrder)->addAttribute(attr::Range{ -128.0f, 127.0f, 1.0f });
        return c;
    }
}
