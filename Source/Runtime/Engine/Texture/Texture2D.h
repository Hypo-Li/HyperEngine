#pragma once
#include <Core/Common/Api.h>
#include "Texture.h"

namespace hyp
{
    class HYP_API Texture2D : public Texture
    {
        REFLECT_CLASS(Texture2D)
    public:
        Texture2D();

        ~Texture2D() noexcept;

        void initialize(
            uint32_t width,
            uint32_t height,
            PixelFormat format,
            uint32_t mipLevels = 0
        );

    protected:
        void createTextureProxy(TextureProxyHandle handle) override;
    };

    template <> HYP_API Type* Reflection::createType<Texture2D>();
}
