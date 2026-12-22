#pragma once
#include <Core/Common/Api.h>
#include <RenderBase/Proxy/ProxyHandle.h>

namespace hyp
{
    template <ProxyType PROXY_TYPE>
    struct TProxyTraits
    {
        using Proxy = void;
    };

    class RenderBackend;
    class ProxyPool;
    class HYP_TYPE_API RenderProxy
    {
        friend class ProxyPool;
    public:
        HYP_API RenderProxy();

        virtual ~RenderProxy() noexcept = default;

        RenderBackend& getRenderBackend() const noexcept { return *mRenderBackend; }

        uint32_t getIndex() const noexcept { return mIndex; }

    private:
        RenderBackend* mRenderBackend;
        uint32_t mIndex;

        struct ConstructionContext
        {
            RenderBackend* renderBackend;
            uint32_t index;
        };
        HYP_LOCAL static thread_local std::vector<ConstructionContext> sContextStack;
    };
}
