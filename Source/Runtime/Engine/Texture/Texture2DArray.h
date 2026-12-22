#pragma once
#include <Core/Common/Api.h>
#include "Texture.h"

namespace hyp
{
    class HYP_API Texture2DArray : public Texture
    {
        REFLECT_CLASS(Texture2DArray)
    public:
        Texture2DArray();

        ~Texture2DArray() noexcept;

        void initialize(
            uint32_t width,
            uint32_t height,
            uint32_t layers,
            PixelFormat format,
            uint32_t mipLevels = 0
        );

    protected:
        void createTextureProxy(TextureProxyHandle handle) override;
    };

    template <> HYP_API Type* Reflection::createType<Texture2DArray>();
}
