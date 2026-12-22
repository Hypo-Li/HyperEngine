#pragma once
#include "ImportDialog.h"

#include <filesystem>
#include <optional>
#include <vector>

namespace hyp::ed
{
    // "Add > Mesh"的导入流程: 弹原生文件框选一个或多个 .gltf/.glb -> 配置导入选项 -> Import/Cancel。
    // 多选时默认勾选 Batch Import 一次性批量导入全部文件; 取消勾选则逐个弹出对话框单独配置。
    // 点 Import 之前不解析文件——beginImport() 只记路径, GLTFLoader::loadMesh() 只在点 Import 那
    // 一刻才调用。
    class GLTFImportDialog : public ImportDialog
    {
    public:
        void beginImport();

        bool hasPendingImport() const noexcept override
        {
            return mCurrentIndex < mSourcePaths.size();
        }

        std::optional<Result> draw() override;
        std::vector<Result> drawBatch() override;

    private:
        std::vector<std::filesystem::path> openFileDialog();
        std::optional<Result> loadSingleFile(const std::filesystem::path& sourcePath) const;
        void resetPerFileOptions();

        std::vector<std::filesystem::path> mSourcePaths;
        size_t mCurrentIndex = 0;
        bool mBatchImport = true;
        bool mImportMaterials = true;
        bool mImportSkinning = true;
        bool mImportAnimations = true;
        bool mCombineMeshes = false;
    };
}
