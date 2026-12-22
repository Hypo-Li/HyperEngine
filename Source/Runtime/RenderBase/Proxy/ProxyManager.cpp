#include "ProxyManager.h"

namespace hyp
{
    void ProxyPool::pushProxyConstructionParameters(uint32_t index)
    {
        RenderProxy::sContextStack.emplace_back(&mRenderBackend, index);
    }

    void ProxyPool::popProxyConstructionParameters()
    {
        RenderProxy::sContextStack.pop_back();
    }
}
