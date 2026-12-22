#include "GSplatImportDialog.h"

#include <Core/Common/LogSystem.h>

#include <fstream>
#include <type_traits>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#include <shobjidl.h>
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")
#endif

namespace hyp::ed
{
    // .splat 文件就是 SplatData 的紧密数组, 整个文件按字节读进去即可
    static_assert(sizeof(SplatData) == 32);
    static_assert(std::is_trivially_copyable_v<SplatData>);

    std::optional<std::filesystem::path> GSplatImportDialog::openFileDialog()
    {
#ifdef _WIN32
        std::optional<std::filesystem::path> result;

        HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        IFileOpenDialog* dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        {
            constexpr COMDLG_FILTERSPEC filters[] = {
                { L"GSplat Files", L"*.splat" },
                { L"All Files", L"*.*" },
            };
            dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
            dialog->SetTitle(L"Import GSplat");

            if (SUCCEEDED(dialog->Show(nullptr)))
            {
                IShellItem* item = nullptr;
                if (SUCCEEDED(dialog->GetResult(&item)))
                {
                    PWSTR path = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
                    {
                        result = std::filesystem::path(path);
                        CoTaskMemFree(path);
                    }
                    item->Release();
                }
            }
            dialog->Release();
        }

        if (comResult == S_OK || comResult == S_FALSE)
            CoUninitialize();

        return result;
#else
        return std::nullopt;
#endif
    }

    void GSplatImportDialog::beginImport()
    {
        std::optional<std::filesystem::path> sourcePath = openFileDialog();
        if (!sourcePath)
            return;

        std::ifstream file(*sourcePath, std::ios::binary | std::ios::ate);
        if (!file)
            return;

        const std::streamsize fileSize = file.tellg();
        if (fileSize <= 0 || fileSize % sizeof(SplatData) != 0)
        {
            LOG_ERROR("Not a valid .splat file (size is not a multiple of {} bytes): {}", sizeof(SplatData), sourcePath->string());
            return;
        }

        std::vector<SplatData> splats(static_cast<size_t>(fileSize) / sizeof(SplatData));
        file.seekg(0);
        file.read(reinterpret_cast<char*>(splats.data()), fileSize);
        if (!file)
            return;

        mGSplat = createObject<GSplat>(nullptr);
        mGSplatRoot = std::make_unique<GCScopeRoot>(GarbageCollector::get(), mGSplat);
        mGSplat->setSplatData(std::move(splats));
        mName = sourcePath->stem().string();
    }

    std::optional<ImportDialog::Result> GSplatImportDialog::draw()
    {
        Result result{ "", { Result::Entry{ std::move(mName), mGSplat } } };
        mGSplatRoot.reset();
        mGSplat = nullptr;
        return result;
    }
}
