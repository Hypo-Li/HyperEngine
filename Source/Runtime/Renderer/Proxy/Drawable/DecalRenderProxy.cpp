#include <Renderer/Proxy/Drawable/DecalRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

namespace hyp
{
    namespace
    {
        constexpr uint32_t kVerticesPerBox = 36;
    }

    DecalRenderProxy::DecalRenderProxy(SceneProxy& sceneProxy, const Desc& desc) :
        DrawableProxy(sceneProxy, desc.drawable)
    {
        sceneProxy.registerElement(this);

        mDrawItem.material = desc.material;
        mDrawItem.instanceIndex = getInstanceIndex();
        mDrawItem.vertexLayout = VertexLayout(VertexLayoutType::Decal, VertexAttributeMask::None);
        mDrawItem.vertexCount = kVerticesPerBox;
        mDrawItem.source = this;
    }

    DecalRenderProxy::~DecalRenderProxy() noexcept
    {
        getSceneProxy().unregisterElement(this);
    }
}
