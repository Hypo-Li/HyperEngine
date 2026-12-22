#include "GLTFImportDialog.h"

#include <AssetInterchange/GLTFLoader.h>
#include <Engine/Animation/AnimationClip.h>
#include <Engine/Mesh/SkeletalMesh.h>
#include <Engine/Mesh/StaticMesh.h>
#include <Engine/Skeleton/Skeleton.h>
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
    std::vector<std::filesystem::path> GLTFImportDialog::openFileDialog()
    {
#ifdef _WIN32
        std::vector<std::filesystem::path> results;

        HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        IFileOpenDialog* dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        {
            DWORD options = 0;
            if (SUCCEEDED(dialog->GetOptions(&options)))
                dialog->SetOptions(options | FOS_ALLOWMULTISELECT);

            constexpr COMDLG_FILTERSPEC filters[] = {
                { L"glTF Files", L"*.gltf;*.glb" },
                { L"All Files", L"*.*" },
            };
            dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
            dialog->SetTitle(L"Import glTF Model");

            if (SUCCEEDED(dialog->Show(nullptr)))
            {
                IShellItemArray* items = nullptr;
                if (SUCCEEDED(dialog->GetResults(&items)))
                {
                    DWORD count = 0;
                    if (SUCCEEDED(items->GetCount(&count)))
                    {
                        results.reserve(count);
                        for (DWORD i = 0; i < count; ++i)
                        {
                            IShellItem* item = nullptr;
                            if (SUCCEEDED(items->GetItemAt(i, &item)))
                            {
                                PWSTR path = nullptr;
                                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
                                {
                                    results.emplace_back(path);
                                    CoTaskMemFree(path);
                                }
                                item->Release();
                            }
                        }
                    }
                    items->Release();
                }
            }
            dialog->Release();
        }

        if (comResult == S_OK || comResult == S_FALSE)
            CoUninitialize();

        return results;
#else
        return {};
#endif
    }

    void GLTFImportDialog::resetPerFileOptions()
    {
        mImportMaterials = true;
        mImportSkinning = true;
        mImportAnimations = true;
        mCombineMeshes = false;
    }

    std::optional<ImportDialog::Result> GLTFImportDialog::loadSingleFile(const std::filesystem::path& sourcePath) const
    {
        GLTFLoader loader;
        bool importAnimations = mImportSkinning && mImportAnimations;
        std::optional<GLTFLoadResult> loadResult = loader.loadMesh(
            sourcePath, mImportMaterials, mImportSkinning, importAnimations, mCombineMeshes);
        if (!loadResult)
            return std::nullopt;

        Result importResult;
        importResult.folderName = sourcePath.stem().string();

        for (size_t i = 0; i < loadResult->meshes.size(); ++i)
        {
            // Mesh Card 数据量小, 不走 DDC, 导入时直接烘一次落盘就够(跟 MDF 不同——
            // 后者只在真正需要时才烘, 见 StaticMesh::ensureDistanceFieldData())
            loadResult->meshes[i]->bakeCardData();
            importResult.entries.push_back({ "StaticMeshes/" + loadResult->meshNames[i], loadResult->meshes[i] });
        }
        for (size_t i = 0; i < loadResult->skeletalMeshes.size(); ++i)
            importResult.entries.push_back({ "SkeletalMeshes/" + loadResult->skeletalMeshNames[i], loadResult->skeletalMeshes[i] });
        for (size_t i = 0; i < loadResult->skeletons.size(); ++i)
            importResult.entries.push_back({ "Skeletons/" + loadResult->skeletonNames[i], loadResult->skeletons[i] });
        for (size_t i = 0; i < loadResult->animations.size(); ++i)
            importResult.entries.push_back({ "Animations/" + loadResult->animationNames[i], loadResult->animations[i] });
        for (size_t i = 0; i < loadResult->materials.size(); ++i)
            importResult.entries.push_back({ "Materials/" + loadResult->materialNames[i], loadResult->materials[i] });
        for (size_t i = 0; i < loadResult->textures.size(); ++i)
            importResult.entries.push_back({ "Textures/" + loadResult->textureNames[i], loadResult->textures[i] });

        if (importResult.entries.empty())
            return std::nullopt;

        return importResult;
    }

    void GLTFImportDialog::beginImport()
    {
        std::vector<std::filesystem::path> sourcePaths = openFileDialog();
        if (sourcePaths.empty())
            return;

        mSourcePaths = std::move(sourcePaths);
        mCurrentIndex = 0;
        mBatchImport = true;
        resetPerFileOptions();
    }

    std::optional<ImportDialog::Result> GLTFImportDialog::draw()
    {
        std::vector<Result> results = drawBatch();
        if (results.empty())
            return std::nullopt;
        return std::move(results.front());
    }

    std::vector<ImportDialog::Result> GLTFImportDialog::drawBatch()
    {
        if (mCurrentIndex >= mSourcePaths.size())
            return {};

        ImGui::OpenPopup("GLTFImportDialog");

        if (!ImGui::BeginPopupModal("GLTFImportDialog", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return {};

        bool hasMultipleRemaining = (mSourcePaths.size() - mCurrentIndex) > 1;

        if (BeginPropertyTable("GLTFImportDialog.Properties", ImGuiTableFlags_BordersInnerH))
        {
            BeginPropertyRow("File");
            std::string fileDisplay;
            if (hasMultipleRemaining && mBatchImport)
            {
                fileDisplay = std::to_string(mSourcePaths.size() - mCurrentIndex) + " files (" +
                    mSourcePaths[mCurrentIndex].filename().string() + ", ...)";
            }
            else if (mSourcePaths.size() > 1)
            {
                fileDisplay = mSourcePaths[mCurrentIndex].filename().string() + " (" +
                    std::to_string(mCurrentIndex + 1) + "/" + std::to_string(mSourcePaths.size()) + ")";
            }
            else
            {
                fileDisplay = mSourcePaths[mCurrentIndex].filename().string();
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(fileDisplay.c_str());

            if (hasMultipleRemaining)
            {
                BeginPropertyRow("Batch Import");
                ImGui::Checkbox("##BatchImport", &mBatchImport);
            }

            BeginPropertyRow("Import Materials");
            ImGui::Checkbox("##ImportMaterials", &mImportMaterials);

            BeginPropertyRow("Import Skinning");
            ImGui::Checkbox("##ImportSkinning", &mImportSkinning);

            BeginPropertyRow("Import Animations");
            ImGui::BeginDisabled(!mImportSkinning);
            ImGui::Checkbox("##ImportAnimations", &mImportAnimations);
            ImGui::EndDisabled();

            BeginPropertyRow("Combine Meshes");
            ImGui::Checkbox("##CombineMeshes", &mCombineMeshes);

            EndPropertyTable();
        }

        ImGui::Spacing();

        std::vector<Result> results;

        if (ImGui::Button("Import"))
        {
            if (hasMultipleRemaining && mBatchImport)
            {
                for (; mCurrentIndex < mSourcePaths.size(); ++mCurrentIndex)
                {
                    if (std::optional<Result> imported = loadSingleFile(mSourcePaths[mCurrentIndex]))
                        results.push_back(std::move(*imported));
                }
                mSourcePaths.clear();
                mCurrentIndex = 0;
            }
            else
            {
                if (std::optional<Result> imported = loadSingleFile(mSourcePaths[mCurrentIndex]))
                    results.push_back(std::move(*imported));

                ++mCurrentIndex;
                if (mCurrentIndex >= mSourcePaths.size())
                {
                    mSourcePaths.clear();
                    mCurrentIndex = 0;
                }
                else
                {
                    resetPerFileOptions();
                }
            }

            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
        {
            mSourcePaths.clear();
            mCurrentIndex = 0;
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
        return results;
    }
}
