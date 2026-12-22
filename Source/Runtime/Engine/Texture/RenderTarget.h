#pragma once
#include <Core/Common/Api.h>
#include "Texture.h"

namespace hyp
{
    class HYP_API RenderTarget : public Texture
    {
        REFLECT_CLASS(RenderTarget);
    public:
        RenderTarget();

        ~RenderTarget() noexcept;

        void setName(HString name) noexcept;

        HString getName() const noexcept
        {
            return mName;
        }

        void setSize(uint32_t width, uint32_t height) noexcept;

        void setFormat(PixelFormat format) noexcept;

        void setReadbackEnabled(bool enabled) noexcept;

        void apply();

    private:
        void createTextureProxy(TextureProxyHandle handle) override;

    private:
        HString mName;
        bool mDirty = false;
        bool mReadbackEnabled = false;
    };

    template <> HYP_API Type* Reflection::createType<RenderTarget>();
}
