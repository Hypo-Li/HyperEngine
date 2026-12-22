#include <RenderBase/Proxy/ResourceProxy.h>
#include <RenderBase/RenderBackend.h>

namespace hyp
{
    ResourceProxy::~ResourceProxy() noexcept
    {
        getRenderBackend().getPrepareQueue().remove(this);
    }

    void ResourceProxy::markNeedsPrepare()
    {
        getRenderBackend().getPrepareQueue().enqueue(this);
    }
}
