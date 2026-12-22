#include "GLTFConvexHullImportDialog.h"

#include <AssetInterchange/GLTFLoader.h>
#include <HypImGui/ImGuiPropertyWidgets.h>

#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#include <shobjidl.h>
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")
#endif

namespace hyp::ed
{
    std::optional<std::filesystem::path> GLTFConvexHullImportDialog::openFileDialog()
    {
#ifdef _WIN32
        std::optional<std::filesystem::path> result;
        HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IFileOpenDialog* dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        {
            constexpr COMDLG_FILTERSPEC filters[] = { { L"glTF Files", L"*.gltf;*.glb" } };
            dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
            dialog->SetTitle(L"Import Convex Hull from glTF");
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

    void GLTFConvexHullImportDialog::beginImport()
    {
        std::optional<std::filesystem::path> path = openFileDialog();
        if (!path)
            return;
        mSourcePath = *path;
        mConvexRadius = 0.05f;
        mError.clear();
    }

    std::optional<ImportDialog::Result> GLTFConvexHullImportDialog::draw()
    {
        ImGui::OpenPopup("GLTFConvexHullImportDialog");
        if (!ImGui::BeginPopupModal("GLTFConvexHullImportDialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return std::nullopt;

        std::string fileName = mSourcePath.filename().string();
        ImGui::TextUnformatted(fileName.c_str());
        ImGui::DragFloat("Convex Radius (m)", &mConvexRadius, 0.001f, 0.0f, 1.0f, "%.3f");
        if (!mError.empty())
            ImGui::TextWrapped("%s", mError.c_str());

        std::optional<Result> result;
        if (ImGui::Button("Import"))
        {
            if (mConvexRadius < 0.0f)
                mError = "Convex radius must be non-negative.";
            else
            {
                GLTFLoader loader;
                if (std::optional<GLTFConvexHullLoadResult> loaded = loader.loadConvexHulls(
                    mSourcePath, mConvexRadius))
                {
                    Result imported;
                    imported.folderName = mSourcePath.stem().string();
                    for (size_t i = 0; i < loaded->hulls.size(); ++i)
                        imported.entries.push_back({ "ConvexHulls/" + loaded->names[i], loaded->hulls[i] });
                    result = std::move(imported);
                    mSourcePath.clear();
                    ImGui::CloseCurrentPopup();
                }
                else
                    mError = "Import failed. See the log for the invalid mesh or glTF data.";
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
        {
            mSourcePath.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return result;
    }
}
