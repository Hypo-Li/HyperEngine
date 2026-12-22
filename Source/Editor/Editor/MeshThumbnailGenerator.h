#pragma once
#include "ThumbnailGenerator.h"

namespace hyp::ed
{
    class MeshThumbnailGenerator final : public IThumbnailGenerator
    {
    public:
        bool supports(const Class& assetClass) const noexcept override;
        Preparation prepare(Asset& asset) const override;
        bool canGenerate(Asset& asset) const override;
    };
}
