#pragma once
#include "Spec.h"

namespace hyp { class AssetManager; }

namespace hyp::tool
{
    AssetManager& getAssetManager();
    // Returns 0 on success, 2 when the pre-checks fail, 1 when writing fails.
    int runJob(const JobSpec& job, bool validateOnly);
}
