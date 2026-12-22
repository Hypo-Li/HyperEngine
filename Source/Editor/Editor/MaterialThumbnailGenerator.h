#pragma once
#include "ThumbnailGenerator.h"

namespace hyp::ed
{
    class MaterialThumbnailGenerator final : public IThumbnailGenerator
    {
    public:
        bool supports(const Class& assetClass) const noexcept override;
        Preparation prepare(Asset& asset) const override;
        bool canGenerate(Asset& asset) const override;
    };
}
