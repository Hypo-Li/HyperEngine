#include <Renderer/Proxy/Drawable/GSplatRenderProxy.h>
#include <Renderer/Proxy/SceneProxy.h>

namespace hyp
{
    GSplatRenderProxy::GSplatRenderProxy(SceneProxy& sceneProxy, const Desc& desc) :
        DrawableProxy(sceneProxy, desc)
    {
        sceneProxy.registerElement(this);
    }

    GSplatRenderProxy::~GSplatRenderProxy() noexcept
    {
        SceneProxy& sceneProxy = getSceneProxy();
        sceneProxy.unregisterElement(this);
        sceneProxy.clearGSplatRenderProxySplatData(this);
    }
}
