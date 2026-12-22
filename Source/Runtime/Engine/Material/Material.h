#pragma once
#include <Core/Common/Api.h>
#include <Core/Object/Object.h>
#include <RenderBase/Proxy/ProxyHandle.h>

namespace hyp
{
    class HYP_API Material : public Object
    {
        REFLECT_CLASS(Material)
    public:
        Material();

        ~Material() noexcept;

        void preDestroy() override;

        MaterialProxyHandle getOrCreateMaterialProxy();

        virtual void onParameterResourceChanged() = 0;

    protected:
        MaterialProxyHandle getMaterialProxyHandle() const noexcept
        {
            return mProxyHandle;
        }

        virtual void createMaterialProxy(MaterialProxyHandle handle) = 0;

        void destroyMaterialProxy(MaterialProxyHandle handle);

    private:
        MaterialProxyHandle mProxyHandle;
    };

    template <> HYP_API Type* Reflection::createType<Material>();
}
