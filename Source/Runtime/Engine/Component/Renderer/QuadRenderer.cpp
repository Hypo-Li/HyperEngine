#include "QuadRenderer.h"
#include "../../Framework/Entity.h"
#include "../../Framework/Scene.h"
#include "../../Context.h"

#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/Drawable/QuadRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>

namespace hyp
{
    REGISTER_CLASS(QuadRenderer)

    namespace
    {
        uint32_t packRGBA8(const float4& color)
        {
            auto quantize = [](float value)
            {
                return static_cast<uint32_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
            };
            return quantize(color.x) | (quantize(color.y) << 8) | (quantize(color.z) << 16) | (quantize(color.w) << 24);
        }
    }

    uint32_t packUnorm16x2(float2 value)
    {
        auto quantize = [](float v)
        {
            return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 65535.0f + 0.5f);
        };
        return quantize(value.x) | (quantize(value.y) << 16);
    }

    QuadRenderer::~QuadRenderer()
    {
    }

    void QuadRenderer::onRegister()
    {
        std::vector<QuadElement> elements;
        buildLayout(elements, mBlockSize);

        MaterialProxyHandle materialHandle;
        if (mMaterial)
            materialHandle = mMaterial->getOrCreateMaterialProxy();

        auto& renderFrontend = Context::get().getRenderFrontend();
        mProxyHandle = renderFrontend.allocateProxyHandle<ProxyType::Quad_Render>();

        auto& transform = getEntity()->getTransform();
        Scene* scene = getScene();
        SceneProxyHandle sceneProxyHandle = scene->getOrCreateSceneProxy();
        const auto& renderTagRegistry = Context::get().getRenderTagRegistry();

        renderFrontend.enqueueLambda(
            [proxyHandle = mProxyHandle,
            materialHandle,
            elements = std::move(elements),
            placement = makePlacement(),
            bounds = computeBounds(),
            worldMatrix = computeWorldMatrix(),
            mobility = getEntity()->getMobility(),
            visible = getEntity()->isEffectivelyVisible(),
            sortOrder = mSortOrder,
            renderMask = ~(renderTagRegistry.getBuiltinDecalMask() | (mCastShadow ? 0u : renderTagRegistry.getBuiltinShadowDepthMask())),
            owner = getGuid(),
            sceneProxyHandle](FrameContext& context) mutable
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);
                proxyManager.createProxy(proxyHandle, *sceneProxy, QuadRenderProxy::Desc{
                    .drawable = {
                        .instance = { .visible = visible, .mobility = mobility, .worldMatrix = worldMatrix },
                        .bounds = bounds,
                        .renderMask = renderMask,
                        .sortOrder = sortOrder,
                        .owner = owner
                    },
                    .material = materialHandle.isValid() ? proxyManager.getProxy(materialHandle) : nullptr,
                    .elements = std::move(elements),
                    .placement = placement
                });
            }
        );

        scene->registerTransformListener(&transform, this);
    }

    void QuadRenderer::onUnregister()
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

    void QuadRenderer::onVisibilityChanged(bool visible)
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

    void QuadRenderer::onTransformUpdate(const Transform& transform)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            bounds = computeBounds(),
            worldMatrix = computeWorldMatrix()](FrameContext& context)
            {
                QuadRenderProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                proxy->setBounds(bounds);
                proxy->updateInstanceTransform(worldMatrix);
            }
        );
    }

    void QuadRenderer::onMobilityChanged(Mobility mobility)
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

    void QuadRenderer::setMaterial(Material* material)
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

    void QuadRenderer::setAnchor(float2 anchor)
    {
        if (mAnchor == anchor)
            return;
        mAnchor = anchor;
        markPlacementDirty();
    }

    void QuadRenderer::setOffset(float3 offset)
    {
        if (mOffset == offset)
            return;
        mOffset = offset;
        markPlacementDirty();
    }

    void QuadRenderer::setTint(float4 tint)
    {
        if (mTint == tint)
            return;
        mTint = tint;
        markPlacementDirty();
    }

    void QuadRenderer::setBillboardMode(QuadBillboardMode billboardMode)
    {
        if (mBillboardMode == billboardMode)
            return;
        mBillboardMode = billboardMode;
        markPlacementDirty();
    }

    void QuadRenderer::setAutoScaleStrength(float autoScaleStrength)
    {
        if (mAutoScaleStrength == autoScaleStrength)
            return;
        mAutoScaleStrength = autoScaleStrength;
        markPlacementDirty();
    }

    void QuadRenderer::setReferenceDistance(float referenceDistance)
    {
        if (mReferenceDistance == referenceDistance)
            return;
        mReferenceDistance = referenceDistance;
        markPlacementDirty();
    }

    void QuadRenderer::setMinScale(float minScale)
    {
        if (mMinScale == minScale)
            return;
        mMinScale = minScale;
        markPlacementDirty();
    }

    void QuadRenderer::setMaxScale(float maxScale)
    {
        if (mMaxScale == maxScale)
            return;
        mMaxScale = maxScale;
        markPlacementDirty();
    }

    void QuadRenderer::setDepthBias(float depthBias)
    {
        if (mDepthBias == depthBias)
            return;
        mDepthBias = depthBias;
        markPlacementDirty();
    }

    void QuadRenderer::setSortOrder(int8_t sortOrder)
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

    void QuadRenderer::setCastShadow(bool castShadow)
    {
        if (mCastShadow == castShadow)
            return;
        mCastShadow = castShadow;

        if (!mProxyHandle.isValid())
            return;

        const auto& renderTagRegistry = Context::get().getRenderTagRegistry();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            renderMask = ~(renderTagRegistry.getBuiltinDecalMask() | (castShadow ? 0u : renderTagRegistry.getBuiltinShadowDepthMask()))](FrameContext& context)
            {
                context.getProxyManager().getProxy(proxyHandle)->setRenderMask(renderMask);
            }
        );
    }

    BoxSphereBoundsd QuadRenderer::computeBounds()
    {
        const double extentScale = mAutoScaleStrength > 0.0f ? std::max(1.0, double(mMaxScale)) : 1.0;
        const double3 localMin = double3(-double(mAnchor.x) * mBlockSize.x, 0.0, -double(mAnchor.y) * mBlockSize.y) * extentScale;
        const double3 localMax = double3((1.0 - mAnchor.x) * mBlockSize.x, 0.0, (1.0 - mAnchor.y) * mBlockSize.y) * extentScale;
        const double4x4 worldMatrix = computeWorldMatrix();

        Boxd box;
        if (mBillboardMode == QuadBillboardMode::None)
        {
            box = Boxd(localMin, localMax).transformBy(worldMatrix);
        }
        else
        {
            const double3 farthestCorner = glm::max(glm::abs(localMin), glm::abs(localMax));
            const double axisScale = std::max(glm::length(double3(worldMatrix[0])), glm::length(double3(worldMatrix[2])));
            const double radius = glm::length(farthestCorner) * axisScale;
            const double3 center(worldMatrix[3]);
            box = Boxd(center - double3(radius), center + double3(radius));
        }

        const double3 depthBiasPadding(std::abs(double(mDepthBias)));
        return BoxSphereBoundsd(Boxd(box.getMin() - depthBiasPadding, box.getMax() + depthBiasPadding));
    }

    void QuadRenderer::markLayoutDirty()
    {
        std::vector<QuadElement> elements;
        buildLayout(elements, mBlockSize);

        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            elements = std::move(elements),
            placement = makePlacement(),
            bounds = computeBounds()](FrameContext& context) mutable
            {
                QuadRenderProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                proxy->setElements(std::move(elements));
                proxy->setPlacement(placement);
                proxy->setBounds(bounds);
            }
        );
    }

    void QuadRenderer::markPlacementDirty()
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = mProxyHandle,
            placement = makePlacement(),
            bounds = computeBounds(),
            worldMatrix = computeWorldMatrix()](FrameContext& context)
            {
                QuadRenderProxy* proxy = context.getProxyManager().getProxy(proxyHandle);
                proxy->setPlacement(placement);
                proxy->setBounds(bounds);
                proxy->updateInstanceTransform(worldMatrix);
            }
        );
    }

    QuadPlacement QuadRenderer::makePlacement() const
    {
        QuadPlacement placement;
        placement.billboardMode = mBillboardMode;
        placement.autoScaleStrength = mAutoScaleStrength;
        placement.referenceDistance = mReferenceDistance;
        placement.minScale = mMinScale;
        placement.maxScale = mMaxScale;
        placement.depthBias = mDepthBias;
        placement.blockSize = mBlockSize;
        placement.anchor = mAnchor;
        placement.tint = packRGBA8(mTint);
        return placement;
    }

    double4x4 QuadRenderer::computeWorldMatrix() const
    {
        return getEntity()->getTransform().getWorldMatrix() * glm::translate(double4x4(1.0), double3(mOffset));
    }

    template <> Type* Reflection::createType<QuadBillboardMode>()
    {
        auto e = new TEnumeration<QuadBillboardMode>("QuadBillboardMode");
        e->addValue("None", QuadBillboardMode::None);
        e->addValue("Screen", QuadBillboardMode::Screen);
        e->addValue("Axis", QuadBillboardMode::Axis);
        return e;
    }

    template <> Type* Reflection::createType<QuadRenderer>()
    {
        auto c = new TClass<QuadRenderer, Renderer>("QuadRenderer");
        c->setDisplayName("Quad Renderer");
        const auto isAutoScaling = [](const Object& object)
        {
            return static_cast<const QuadRenderer&>(object).getAutoScaleStrength() > 0.0f;
        };

        c->addProperty("Material", &QuadRenderer::mMaterial)->addAttribute(attr::AssetPicker{})->setCustomSetter(&QuadRenderer::setMaterial);
        c->addProperty("Anchor", &QuadRenderer::mAnchor)->setCustomSetter(&QuadRenderer::setAnchor)->addAttribute(attr::Range{ 0.0f, 1.0f, 0.01f });
        c->addProperty("Offset", &QuadRenderer::mOffset)->setCustomSetter(&QuadRenderer::setOffset);
        c->addProperty("Tint", &QuadRenderer::mTint)->setCustomSetter(&QuadRenderer::setTint)->addAttribute(attr::LinearColor{});
        c->addProperty("Billboard Mode", &QuadRenderer::mBillboardMode)->setCustomSetter(&QuadRenderer::setBillboardMode);
        c->addProperty("Auto Scale Strength", &QuadRenderer::mAutoScaleStrength)
            ->setCustomSetter(&QuadRenderer::setAutoScaleStrength)
            ->addAttribute(attr::Range{ 0.0f, 1.0f, 0.01f });
        c->addProperty("Reference Distance", &QuadRenderer::mReferenceDistance)
            ->setCustomSetter(&QuadRenderer::setReferenceDistance)
            ->addAttribute(attr::Range{ 0.001f, 100000.0f, 0.1f })
            ->addAttribute(attr::EnableIf(isAutoScaling));
        c->addProperty("Min Scale", &QuadRenderer::mMinScale)
            ->setCustomSetter(&QuadRenderer::setMinScale)
            ->addAttribute(attr::Range{ 0.0f, 1000.0f, 0.01f })
            ->addAttribute(attr::EnableIf(isAutoScaling));
        c->addProperty("Max Scale", &QuadRenderer::mMaxScale)
            ->setCustomSetter(&QuadRenderer::setMaxScale)
            ->addAttribute(attr::Range{ 0.0f, 100000.0f, 0.1f })
            ->addAttribute(attr::EnableIf(isAutoScaling));
        c->addProperty("Depth Bias", &QuadRenderer::mDepthBias)
            ->setCustomSetter(&QuadRenderer::setDepthBias)
            ->addAttribute(attr::Range{ -1000.0f, 1000.0f, 0.001f })
            ->addAttribute(attr::Format("%.4f"));
        c->addProperty("Sort Order", &QuadRenderer::mSortOrder)->setCustomSetter(&QuadRenderer::setSortOrder)->addAttribute(attr::Range{ -128.0f, 127.0f, 1.0f });
        c->addProperty("Cast Shadow", &QuadRenderer::mCastShadow)->setCustomSetter(&QuadRenderer::setCastShadow);
        return c;
    }
}
