#pragma once
#include "ThumbnailGenerator.h"

namespace hyp::ed
{
    class TextureThumbnailGenerator final : public IThumbnailGenerator
    {
    public:
        bool supports(const Class& assetClass) const noexcept override;
        Preparation prepare(Asset& asset) const override;
    };
}
