#include "MeshRenderer.h"
#include "../../Framework/Entity.h"
#include "../../Framework/Scene.h"
#include "../../Context.h"

#include <RenderBase/RenderFrontend.h>
#include <Renderer/Proxy/Drawable/MeshRenderProxy.h>
#include <Renderer/Proxy/Drawable/StaticMeshRenderProxy.h>
#include <Renderer/Proxy/Drawable/SkeletalMeshRenderProxy.h>
#include <Renderer/Proxy/Drawable/SplineMeshRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

namespace hyp
{
    REGISTER_CLASS(MeshRenderer)

    MeshRenderer::~MeshRenderer()
    {
        assert(!mListeningToMesh);
    }

    template <ProxyType PROXY_TYPE>
    void MeshRenderer::createRenderProxy()
    {
        using Proxy = typename TProxyTraits<PROXY_TYPE>::Proxy;

        auto& renderFrontend = Context::get().getRenderFrontend();
        TProxyHandle<PROXY_TYPE> proxyHandle = renderFrontend.allocateProxyHandle<PROXY_TYPE>();
        mProxyType = PROXY_TYPE;
        mProxyHandle = proxyHandle;

        SceneProxyHandle sceneProxyHandle = getScene()->getOrCreateSceneProxy();
        const auto& renderTagRegistry = Context::get().getRenderTagRegistry();

        renderFrontend.enqueueLambda(
            [proxyHandle,
            bounds = computeBounds(),
            worldMatrix = getEntity()->getTransform().getWorldMatrix(),
            mobility = getEntity()->getMobility(),
            visible = getEntity()->isEffectivelyVisible(),
            renderMask = ~(renderTagRegistry.getBuiltinDecalMask() | (mCastShadow ? 0u : renderTagRegistry.getBuiltinShadowDepthMask())),
            sortOrder = mSortOrder,
            receiveDecals = mReceiveDecals,
            owner = getGuid(),
            sceneProxyHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                SceneProxy* sceneProxy = proxyManager.getProxy(sceneProxyHandle);
                proxyManager.createProxy(proxyHandle, *sceneProxy, typename Proxy::Desc{
                    .drawable = {
                        .instance = { .visible = visible, .mobility = mobility, .worldMatrix = worldMatrix },
                        .bounds = bounds,
                        .renderMask = renderMask,
                        .sortOrder = sortOrder,
                        .owner = owner
                    },
                    .receiveDecals = receiveDecals
                });
            }
        );
    }

    template <ProxyType PROXY_TYPE>
    void MeshRenderer::destroyRenderProxy()
    {
        auto& renderFrontend = Context::get().getRenderFrontend();
        TProxyHandle<PROXY_TYPE> proxyHandle(mProxyHandle);
        renderFrontend.enqueueLambda(
            [proxyHandle](FrameContext& context)
            {
                context.getProxyManager().destroyProxy(proxyHandle);
            }
        );

        renderFrontend.freeProxyHandle(proxyHandle);
    }

    template void MeshRenderer::createRenderProxy<ProxyType::Static_Mesh_Render>();
    template void MeshRenderer::createRenderProxy<ProxyType::Skeletal_Mesh_Render>();
    template void MeshRenderer::createRenderProxy<ProxyType::Spline_Mesh_Render>();
    template void MeshRenderer::destroyRenderProxy<ProxyType::Static_Mesh_Render>();
    template void MeshRenderer::destroyRenderProxy<ProxyType::Skeletal_Mesh_Render>();
    template void MeshRenderer::destroyRenderProxy<ProxyType::Spline_Mesh_Render>();

    void MeshRenderer::onRegister()
    {
        Mesh* mesh = getMesh();
        mOverrideMaterials.resize(mesh ? mesh->getMaterialCount() : 0);

        updateProxyDrawItems();
        attachMeshListener();

        auto& transform = getEntity()->getTransform();
        getScene()->registerTransformListener(&transform, this);
    }

    void MeshRenderer::onUnregister()
    {
        detachMeshListener(getMesh());

        Scene* scene = getScene();
        scene->unregisterTransformListener(&getEntity()->getTransform(), this);
    }

    void MeshRenderer::onVisibilityChanged(bool visible)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyType = mProxyType, proxyHandle = mProxyHandle, visible](FrameContext& context)
            {
                getMeshRenderProxy(context.getProxyManager(), proxyType, proxyHandle)->setVisible(visible);
            }
        );
    }

    void MeshRenderer::onTransformUpdate(const Transform& transform)
    {
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyType = mProxyType,
            proxyHandle = mProxyHandle,
            bounds = computeBounds(),
            worldMatrix = transform.getWorldMatrix()]
            (FrameContext& context)
            {
                MeshRenderProxy* proxy = getMeshRenderProxy(context.getProxyManager(), proxyType, proxyHandle);
                proxy->setBounds(bounds);
                proxy->updateInstanceTransform(worldMatrix);
            }
        );
    }

    void MeshRenderer::onMobilityChanged(Mobility mobility)
    {
        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyType = mProxyType, proxyHandle = mProxyHandle, mobility](FrameContext& context)
            {
                getMeshRenderProxy(context.getProxyManager(), proxyType, proxyHandle)->setMobility(mobility);
            }
        );
    }

    void MeshRenderer::onMeshChanged(Mesh* oldMesh)
    {
        detachMeshListener(oldMesh);

        Mesh* mesh = getMesh();
        mOverrideMaterials.clear();
        mOverrideMaterials.resize(mesh ? mesh->getMaterialCount() : 0);
        updateProxyDrawItems();

        // 换 mesh 不会触发 onTransformUpdate(), 之前这里漏了包围盒更新——渲染用的几何体已经
        // 换成新 mesh 了, 但 MeshRenderProxy 上参与剔除测试的包围盒还停在旧 mesh(或空)的值,
        // 导致新几何体明明在屏幕上却被按旧包围盒误剔除
        if (mProxyHandle.isValid())
        {
            updateProxyBoundingBox();
            attachMeshListener();
        }
    }

    void MeshRenderer::updateProxyBoundingBox()
    {
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyType = mProxyType, proxyHandle = mProxyHandle, bounds = computeBounds()](FrameContext& context)
            {
                getMeshRenderProxy(context.getProxyManager(), proxyType, proxyHandle)->setBounds(bounds);
            }
        );
    }

    void MeshRenderer::onMeshMaterialsChanged()
    {
        Mesh* mesh = getMesh();
        mOverrideMaterials.resize(mesh ? mesh->getMaterialCount() : 0);
        updateProxyDrawItems();
    }

    void MeshRenderer::onMeshGeometryChanged(GeometryChangeFlags flags)
    {
        if (!enumHasAnyFlags(flags, GeometryChangeFlags::Geometry))
            return;

        updateProxyDrawItems();
        if (mProxyHandle.isValid())
            updateProxyBoundingBox();
    }

    void MeshRenderer::attachMeshListener()
    {
        Mesh* mesh = getMesh();
        if (mListeningToMesh || !mesh)
            return;

        mesh->addMaterialListener(this);
        mesh->addGeometryListener(this);
        mListeningToMesh = true;
    }

    void MeshRenderer::detachMeshListener(Mesh* mesh)
    {
        if (!mListeningToMesh)
            return;

        assert(mesh);
        mesh->removeMaterialListener(this);
        mesh->removeGeometryListener(this);
        mListeningToMesh = false;
    }

    Material* MeshRenderer::getEffectiveMaterial(uint32_t index) const noexcept
    {
        assert(index < mOverrideMaterials.size());
        Material* overrideMaterial = mOverrideMaterials[index];
        return overrideMaterial ? overrideMaterial : getMesh()->getMaterial(index);
    }

    void MeshRenderer::setSortOrder(int8_t sortOrder)
    {
        if (mSortOrder == sortOrder)
            return;
        mSortOrder = sortOrder;

        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyType = mProxyType, proxyHandle = mProxyHandle, sortOrder](FrameContext& context)
            {
                getMeshRenderProxy(context.getProxyManager(), proxyType, proxyHandle)->setSortOrder(sortOrder);
            }
        );
    }

    void MeshRenderer::setCastShadow(bool castShadow)
    {
        if (mCastShadow == castShadow)
            return;
        mCastShadow = castShadow;

        if (!mProxyHandle.isValid())
            return;

        const auto& renderTagRegistry = Context::get().getRenderTagRegistry();
        Context::get().getRenderFrontend().enqueueLambda(
            [proxyType = mProxyType,
            proxyHandle = mProxyHandle,
            renderMask = ~(renderTagRegistry.getBuiltinDecalMask() | (castShadow ? 0u : renderTagRegistry.getBuiltinShadowDepthMask()))](FrameContext& context)
            {
                getMeshRenderProxy(context.getProxyManager(), proxyType, proxyHandle)->setRenderMask(renderMask);
            }
        );
    }

    void MeshRenderer::setReceiveDecals(bool receiveDecals)
    {
        if (mReceiveDecals == receiveDecals)
            return;
        mReceiveDecals = receiveDecals;

        if (!mProxyHandle.isValid())
            return;

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyType = mProxyType, proxyHandle = mProxyHandle, receiveDecals](FrameContext& context)
            {
                getMeshRenderProxy(context.getProxyManager(), proxyType, proxyHandle)->setReceiveDecals(receiveDecals);
            }
        );
    }

    BoxSphereBoundsd MeshRenderer::computeBounds()
    {
        Mesh* mesh = getMesh();
        if (!mesh)
            return {};
        return BoxSphereBoundsd(mesh->getOrUpdateBounds()).transformBy(getEntity()->getTransform().getWorldMatrix());
    }

    void MeshRenderer::setOverrideMaterial(uint32_t index, Material* material)
    {
        assert(index < mOverrideMaterials.size());
        mOverrideMaterials[index] = material;

        updateProxyDrawItems();
    }

    void MeshRenderer::updateProxyDrawItems()
    {
        if (!mProxyHandle.isValid())
            return;

        Mesh* mesh = getMesh();

        struct DrawItemHandle
        {
            MaterialProxyHandle material;
            GeometryProxyHandle geometry;
            uint32_t submeshIndex;
            uint32_t lodLevel;
        };
        std::vector<DrawItemHandle> drawItemHandles;
        struct LODRange
        {
            uint32_t startItem;
            uint32_t itemCount;
            float minScreenPercentage;
        };
        std::vector<MeshRenderProxy::LODRange> lodRanges;

        if (mesh)
        {
            lodRanges.resize(mesh->getLODCount());
            for (uint32_t i = 0; i < mesh->getLODCount(); ++i)
            {
                const GeometryProxyHandle geometryProxyHandle = mesh->getOrCreateGeometryProxy(i);
                const Mesh::LOD& lod = mesh->getLOD(i);
                const uint32_t sectionCount = geometryProxyHandle.isValid() ? static_cast<uint32_t>(lod.sections.size()) : 0;
                lodRanges[i] = { static_cast<uint32_t>(drawItemHandles.size()), sectionCount, lod.minScreenPercentage };
                for (uint32_t j = 0; j < sectionCount; ++j)
                {
                    MaterialProxyHandle materialProxyHandle = getEffectiveMaterial(lod.sections[j].materialIndex)->getOrCreateMaterialProxy();
                    drawItemHandles.emplace_back(materialProxyHandle, geometryProxyHandle, j, i);
                }
            }
        }

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyType = mProxyType,
            proxyHandle = mProxyHandle,
            drawItemHandles = std::move(drawItemHandles),
            lodRanges = std::move(lodRanges)](FrameContext& context) mutable
            {
                auto& proxyManager = context.getProxyManager();
                MeshRenderProxy* proxy = getMeshRenderProxy(proxyManager, proxyType, proxyHandle);

                std::vector<DrawItem> drawItems;
                drawItems.reserve(drawItemHandles.size());
                for (auto& drawItemHandle : drawItemHandles)
                {
                    MaterialProxy* materialProxy = proxyManager.getProxy(drawItemHandle.material);
                    GeometryProxy* geometryProxy = proxyManager.getProxy(drawItemHandle.geometry);
                    uint32_t submeshIndex = drawItemHandle.submeshIndex;
                    drawItems.emplace_back(materialProxy, geometryProxy, submeshIndex, proxy->getMeshInstanceIndex());
                    drawItems.back().lodLevel = drawItemHandle.lodLevel;
                }
                proxy->setDrawItems(std::move(drawItems), std::move(lodRanges));
            }
        );
    }

    template <> Type* Reflection::createType<MeshRenderer>()
    {
        auto c = new TClass<MeshRenderer, Renderer>("MeshRenderer");
        c->setDisplayName("Mesh Renderer");
        c->addProperty("Override Materials", &MeshRenderer::mOverrideMaterials)
            ->setCustomElementSetter([](MeshRenderer& renderer, size_t index, Material* const& material)
            {
                renderer.setOverrideMaterial(static_cast<uint32_t>(index), material);
            });
        c->addProperty("Sort Order", &MeshRenderer::mSortOrder)->setCustomSetter(&MeshRenderer::setSortOrder)->addAttribute(attr::Range{ -128.0f, 127.0f, 1.0f });
        c->addProperty("Cast Shadow", &MeshRenderer::mCastShadow)->setCustomSetter(&MeshRenderer::setCastShadow);
        c->addProperty("Receive Decals", &MeshRenderer::mReceiveDecals)->setCustomSetter(&MeshRenderer::setReceiveDecals);
        return c;
    }
}
