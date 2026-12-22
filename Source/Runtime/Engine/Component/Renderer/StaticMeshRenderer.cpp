#include "StaticMeshRenderer.h"
#include "../../Framework/Entity.h"
#include "../../Framework/Scene.h"
#include "../../Context.h"
#include "../../Material/MaterialInstance.h"

#include <RenderBase/RenderFrontend.h>
#include <RenderBase/Proxy/MeshShapeProxy.h>
#include <Renderer/Proxy/Drawable/StaticMeshRenderProxy.h>

namespace hyp
{
    REGISTER_CLASS(StaticMeshRenderer)

    namespace
    {
        bool isVirtualGeometryCompatible(Material* material)
        {
            const auto* instance = dynamic_cast<MaterialInstance*>(material);
            const auto* materialTemplate = instance ? instance->getTemplate() : dynamic_cast<MaterialTemplate*>(material);
            if (!materialTemplate)
                return false;

            const BlendMode blendMode = materialTemplate->getBlendMode();
            return (blendMode == BlendMode::Opaque || blendMode == BlendMode::Masked)
                && !materialTemplate->hasVertexPositionOffset();
        }
    }

    void StaticMeshRenderer::onRegister()
    {
        createRenderProxy<ProxyType::Static_Mesh_Render>();
        MeshRenderer::onRegister();
        updateMeshShapeProxy();
        updateVirtualGeometry();
        getScene()->registerLumenStateListener(this);
    }

    void StaticMeshRenderer::onUnregister()
    {
        getScene()->unregisterLumenStateListener(this);
        MeshRenderer::onUnregister();
        destroyRenderProxy<ProxyType::Static_Mesh_Render>();
    }

    void StaticMeshRenderer::setMesh(StaticMesh* newMesh)
    {
        if (mMesh == newMesh)
            return;

        StaticMesh* oldMesh = mMesh;
        mMesh = newMesh;
        onMeshChanged(oldMesh);
        updateMeshShapeProxy();
        updateVirtualGeometry();
    }

    void StaticMeshRenderer::setOverrideMaterial(uint32_t index, Material* material)
    {
        MeshRenderer::setOverrideMaterial(index, material);
        updateVirtualGeometry();
    }

    void StaticMeshRenderer::onMeshMaterialsChanged()
    {
        MeshRenderer::onMeshMaterialsChanged();
        updateVirtualGeometry();
    }

    void StaticMeshRenderer::onMeshGeometryChanged(GeometryChangeFlags flags)
    {
        if (enumHasAnyFlags(flags, GeometryChangeFlags::Geometry))
            MeshRenderer::onMeshGeometryChanged(flags);
        if (enumHasAnyFlags(flags, GeometryChangeFlags::VirtualGeometry))
            updateVirtualGeometry();
    }

    void StaticMeshRenderer::updateVirtualGeometry()
    {
        if (!getProxyHandle().isValid())
            return;

        std::shared_ptr<const vg::MeshSource> source;
        std::vector<MaterialProxyHandle> materialHandles;
        if (mMesh && mMesh->isVirtualGeometry())
        {
            bool compatible = true;
            for (uint32_t i = 0; i < mMesh->getMaterialCount(); ++i)
            {
                Material* material = getEffectiveMaterial(i);
                compatible = isVirtualGeometryCompatible(material) && compatible;
                materialHandles.push_back(material ? material->getOrCreateMaterialProxy() : MaterialProxyHandle{});
            }

            if (compatible)
                source = mMesh->getVirtualGeometryMeshSource();
        }

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = StaticMeshRenderProxyHandle(getProxyHandle()), source = std::move(source), materialHandles = std::move(materialHandles)](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                std::vector<MaterialProxy*> materialProxies;
                materialProxies.reserve(materialHandles.size());
                for (auto handle : materialHandles)
                    materialProxies.push_back(handle.isValid() ? proxyManager.getProxy(handle) : nullptr);
                proxyManager.getProxy(proxyHandle)->setVirtualGeometry(source, std::move(materialProxies));
            }
        );
    }

    void StaticMeshRenderer::updateMeshShapeProxy()
    {
        if (!getProxyHandle().isValid())
            return;

        // meshShapeProxyHandle 只给 Card/SDF(Lumen)用, 普通渲染完全不碰它——场景没开 Lumen
        // 时干脆不创建, 既不用现烘不会被用到的 MDF, 也避免"先在非 Lumen 场景建出一个没有
        // SDF 数据的 shape proxy, 之后进 Lumen 场景也捡不回来"这个陈旧代理问题(shape proxy
        // 是资产级、只建一次、没有失效重建机制)
        MeshShapeProxyHandle meshShapeProxyHandle;
        Scene* scene = getEntity()->getScene();
        if (mMesh && scene && scene->isLumenEnabled())
        {
            meshShapeProxyHandle = mMesh->getOrCreateMeshShapeProxy();
        }

        Context::get().getRenderFrontend().enqueueLambda(
            [proxyHandle = StaticMeshRenderProxyHandle(getProxyHandle()), meshShapeProxyHandle](FrameContext& context)
            {
                auto& proxyManager = context.getProxyManager();
                MeshShapeProxy* meshShapeProxy = meshShapeProxyHandle.isValid() ? proxyManager.getProxy(meshShapeProxyHandle) : nullptr;
                StaticMeshRenderProxy* proxy = proxyManager.getProxy(proxyHandle);
                proxy->setMeshShapeProxy(meshShapeProxy);
            }
        );
    }

    void StaticMeshRenderer::onLumenEnabledChanged(bool enabled)
    {
        updateMeshShapeProxy();
    }

    template <> Type* Reflection::createType<StaticMeshRenderer>()
    {
        auto c = new TClass<StaticMeshRenderer, MeshRenderer>("StaticMeshRenderer");
        c->setDisplayName("Static Mesh Renderer");
        c->addProperty("Mesh", &StaticMeshRenderer::mMesh)->addAttribute(attr::AssetPicker{})->
            setCustomSetter(&StaticMeshRenderer::setMesh)->
            addAttribute(attr::Affects::members(&MeshRenderer::mOverrideMaterials))->
            addAttribute(attr::DisplayPriority{ -1 });
        return c;
    }
}
