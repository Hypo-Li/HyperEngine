#pragma once
#include "ImportDialog.h"

#include <filesystem>
#include <optional>
#include <string>

namespace hyp::ed
{
    class GLTFConvexHullImportDialog : public ImportDialog
    {
    public:
        void beginImport();
        bool hasPendingImport() const noexcept override { return !mSourcePath.empty(); }
        std::optional<Result> draw() override;

    private:
        std::optional<std::filesystem::path> openFileDialog();
        std::filesystem::path mSourcePath;
        float mConvexRadius = 0.05f;
        std::string mError;
    };
}
