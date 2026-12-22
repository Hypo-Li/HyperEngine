#pragma once
#include "ImportDialog.h"

#include <Engine/GSplat/GSplat.h>

#include <filesystem>
#include <optional>
#include <string>

namespace hyp::ed
{
    // "Add > GSplat"的导入流程: 弹原生文件框选 .splat, 选完直接解析, 下一次 draw() 就交出结果,
    // 没有配置窗口。
    class GSplatImportDialog : public ImportDialog
    {
    public:
        void beginImport();

        bool hasPendingImport() const noexcept override
        {
            return mGSplat != nullptr;
        }

        std::optional<Result> draw() override;

    private:
        std::optional<std::filesystem::path> openFileDialog();

        std::string mName;
        GSplat* mGSplat = nullptr;
        std::unique_ptr<GCScopeRoot> mGSplatRoot;
    };
}
