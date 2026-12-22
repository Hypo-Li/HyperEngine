#include "AssetInspectorApp.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace hyp::inspector
{
    namespace
    {
        bool containsCaseInsensitive(std::string_view haystack, std::string_view needle)
        {
            if (needle.empty())
                return true;
            auto it = std::search(
                haystack.begin(), haystack.end(),
                needle.begin(), needle.end(),
                [](char a, char b)
                {
                    return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                }
            );
            return it != haystack.end();
        }

        const char* statusText(SchemaStatus s)
        {
            switch (s)
            {
            case SchemaStatus::Matched: return "Matched";
            case SchemaStatus::MissingClass: return "MissingClass";
            case SchemaStatus::MissingProperty: return "Legacy";
            case SchemaStatus::TypeMismatch: return "TypeMismatch";
            case SchemaStatus::UnknownType: return "UnknownType";
            case SchemaStatus::ReadError: return "ReadError";
            }
            return "";
        }

        ImVec4 statusColor(SchemaStatus s)
        {
            switch (s)
            {
            case SchemaStatus::Matched: return ImVec4(0.45f, 0.85f, 0.45f, 1.0f);
            case SchemaStatus::MissingClass:
            case SchemaStatus::MissingProperty:
            case SchemaStatus::TypeMismatch:
                return ImVec4(0.95f, 0.78f, 0.25f, 1.0f);
            case SchemaStatus::UnknownType:
            case SchemaStatus::ReadError:
                return ImVec4(0.95f, 0.40f, 0.35f, 1.0f);
            }
            return ImVec4(1, 1, 1, 1);
        }

        std::unique_ptr<AssetTreeNode> buildTreeFromAssets(const std::vector<ScannedAssetSummary>& items)
        {
            auto root = std::make_unique<AssetTreeNode>();
            for (const auto& item : items)
            {
                AssetTreeNode* current = root.get();
                std::istringstream iss(item.virtualPath);
                std::string segment;
                while (std::getline(iss, segment, '/'))
                {
                    if (segment.empty())
                        continue;
                    auto& child = current->children[segment];
                    if (!child)
                    {
                        child = std::make_unique<AssetTreeNode>();
                        child->name = segment;
                    }
                    current = child.get();
                }
                current->asset = &item;
            }
            return root;
        }

        bool treeNodeHasVisibleMatches(
            const AssetTreeNode& node,
            std::string_view filter,
            bool issuesOnly
        )
        {
            if (node.asset)
            {
                const auto& item = *node.asset;
                if (issuesOnly && item.headerValid && item.brokenImportCount == 0)
                    return false;
                if (containsCaseInsensitive(item.virtualPath, filter) ||
                    containsCaseInsensitive(item.rootClassName, filter) ||
                    containsCaseInsensitive(item.rootGuid.toString(), filter))
                {
                    return true;
                }
            }
            for (const auto& [_, child] : node.children)
            {
                if (treeNodeHasVisibleMatches(*child, filter, issuesOnly))
                    return true;
            }
            return false;
        }
    }

    void AssetInspectorApp::initialize(
        const std::filesystem::path& engineAssetRoot,
        const std::filesystem::path& projectAssetRoot,
        const std::filesystem::path& initialFile
    )
    {
        mEngineAssetRoot = engineAssetRoot;
        mProjectAssetRoot = projectAssetRoot;

        std::string projStr = mProjectAssetRoot.string();
        std::snprintf(mProjectRootBuf, sizeof(mProjectRootBuf), "%s", projStr.c_str());

        rescanAll();

        if (!initialFile.empty())
        {
            std::string fileStr = initialFile.string();
            std::snprintf(mOpenFileBuf, sizeof(mOpenFileBuf), "%s", fileStr.c_str());
            openAsset(initialFile, initialFile.filename().string(), AssetSourceKind::Standalone);
        }
    }

    void AssetInspectorApp::rescanAll()
    {
        mIndex.clear();
        if (!mEngineAssetRoot.empty())
            mIndex.scanDirectory(mEngineAssetRoot, AssetSourceKind::Engine);
        if (!mProjectAssetRoot.empty())
            mIndex.scanDirectory(mProjectAssetRoot, AssetSourceKind::Project);
        mIndex.validateImports();
        rebuildAssetTrees();

        mStatusMessage = "Engine: " + std::to_string(mIndex.getEngineAssets().size())
            + " | Project: " + std::to_string(mIndex.getProjectAssets().size());
    }

    void AssetInspectorApp::rebuildAssetTrees()
    {
        mProjectTree = buildTreeFromAssets(mIndex.getProjectAssets());
        mEngineTree = buildTreeFromAssets(mIndex.getEngineAssets());
    }

    void AssetInspectorApp::openAsset(const std::filesystem::path& physicalPath, const std::string& virtualPath, AssetSourceKind sourceKind)
    {
        mCurrentAsset = AssetParser::parseFile(physicalPath, virtualPath, sourceKind, mIndex);
        mHasCurrentAsset = true;
        mSelectedExportIndex = mCurrentAsset.objects.empty() ? -1 : 0;
        mSelectedImportIndex = -1;
        mSelectionKind = mSelectedExportIndex >= 0 ? SelectionKind::Export : SelectionKind::None;
        mSelectedHexBytes.clear();
        mSelectedPropName.clear();
    }

    void AssetInspectorApp::drawUi()
    {
        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);

        ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoTitleBar
            | ImGuiWindowFlags_NoCollapse
            | ImGuiWindowFlags_NoResize
            | ImGuiWindowFlags_NoMove
            | ImGuiWindowFlags_NoBringToFrontOnFocus
            | ImGuiWindowFlags_NoNavFocus
            | ImGuiWindowFlags_MenuBar;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::Begin("AssetInspectorHost", nullptr, hostFlags);
        ImGui::PopStyleVar(3);

        drawMenuBar();

        ImGuiID dockspaceId = ImGui::GetID("AssetInspectorDockspace");
        if (!mLayoutInitialized || mResetLayout)
        {
            const bool shouldBuild = mResetLayout || (ImGui::DockBuilderGetNode(dockspaceId) == nullptr);
            mLayoutInitialized = true;
            mResetLayout = false;
            if (shouldBuild)
            {
                ImGui::DockBuilderRemoveNode(dockspaceId);
                ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
                ImGui::DockBuilderSetNodeSize(dockspaceId, viewport->WorkSize);

                ImGuiID mainId = dockspaceId;
                ImGuiID leftId = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.24f, nullptr, &mainId);
                ImGuiID rightId = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.28f, nullptr, &mainId);
                ImGuiID bottomId = ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Down, 0.22f, nullptr, &mainId);

                ImGui::DockBuilderDockWindow("Asset Explorer", leftId);
                ImGui::DockBuilderDockWindow("Inspector", mainId);
                ImGui::DockBuilderDockWindow("Details", rightId);
                ImGui::DockBuilderDockWindow("Diagnostics", bottomId);
                ImGui::DockBuilderFinish(dockspaceId);
            }
        }
        ImGui::DockSpace(dockspaceId, ImVec2(0.0f, 0.0f));
        ImGui::End();

        drawPopups();

        if (mShowAssetExplorer)
            drawAssetExplorerPanel();
        if (mShowInspector)
            drawInspectorPanel();
        if (mShowDetails)
            drawDetailsPanel();
        if (mShowDiagnostics)
            drawDiagnosticsPanel();
    }

    void AssetInspectorApp::drawMenuBar()
    {
        if (ImGui::BeginMenuBar())
        {
            if (ImGui::BeginMenu("File"))
            {
                if (ImGui::MenuItem("Open Asset..."))
                    mOpenAssetPopup = true;
                if (ImGui::MenuItem("Set Project Root..."))
                    mSetProjectRootPopup = true;
                if (ImGui::MenuItem("Rescan"))
                    rescanAll();

                ImGui::Separator();
                const bool canExport = mHasCurrentAsset && mCurrentAsset.headerOk;
                if (ImGui::MenuItem("Export JSON", nullptr, false, canExport))
                {
                    nlohmann::json j = AssetParser::exportToJson(mCurrentAsset);
                    std::filesystem::path outPath = mCurrentAsset.physicalPath;
                    outPath += ".inspected.json";
                    std::ofstream out(outPath);
                    if (out.is_open())
                    {
                        out << j.dump(2);
                        mStatusMessage = "Exported: " + outPath.filename().string();
                    }
                    else
                    {
                        mStatusMessage = "Failed to write JSON";
                    }
                }

                ImGui::Separator();
                if (ImGui::MenuItem("Exit"))
                    mRequestExit = true;

                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("View"))
            {
                ImGui::MenuItem("Asset Explorer", nullptr, &mShowAssetExplorer);
                ImGui::MenuItem("Inspector", nullptr, &mShowInspector);
                ImGui::MenuItem("Details", nullptr, &mShowDetails);
                ImGui::MenuItem("Diagnostics", nullptr, &mShowDiagnostics);
                ImGui::Separator();
                if (ImGui::MenuItem("Reset Layout"))
                {
                    mShowAssetExplorer = true;
                    mShowInspector = true;
                    mShowDetails = true;
                    mShowDiagnostics = true;
                    mResetLayout = true;
                }
                ImGui::EndMenu();
            }

            if (!mStatusMessage.empty())
            {
                const float textWidth = ImGui::CalcTextSize(mStatusMessage.c_str()).x;
                const float avail = ImGui::GetContentRegionAvail().x;
                if (avail > textWidth + 16.0f)
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + avail - textWidth - 8.0f);
                ImGui::TextDisabled("%s", mStatusMessage.c_str());
            }

            ImGui::EndMenuBar();
        }
    }

    void AssetInspectorApp::drawPopups()
    {
        if (mOpenAssetPopup)
        {
            ImGui::OpenPopup("Open Asset");
            mOpenAssetPopup = false;
        }
        if (ImGui::BeginPopupModal("Open Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::SetNextItemWidth(480.0f);
            const bool enterPressed = ImGui::InputTextWithHint(
                "##OpenAssetPath", "Path to .asset file...",
                mOpenFileBuf, sizeof(mOpenFileBuf),
                ImGuiInputTextFlags_EnterReturnsTrue
            );
            if (ImGui::Button("Open", ImVec2(100.0f, 0.0f)) || enterPressed)
            {
                std::filesystem::path p(mOpenFileBuf);
                if (!p.empty())
                    openAsset(p, p.filename().string(), AssetSourceKind::Standalone);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        if (mSetProjectRootPopup)
        {
            ImGui::OpenPopup("Set Project Asset Root");
            mSetProjectRootPopup = false;
        }
        if (ImGui::BeginPopupModal("Set Project Asset Root", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            ImGui::SetNextItemWidth(480.0f);
            const bool enterPressed = ImGui::InputTextWithHint(
                "##ProjectRootPath", "Project Asset directory...",
                mProjectRootBuf, sizeof(mProjectRootBuf),
                ImGuiInputTextFlags_EnterReturnsTrue
            );
            if (ImGui::Button("Scan", ImVec2(100.0f, 0.0f)) || enterPressed)
            {
                mProjectAssetRoot = std::filesystem::path(mProjectRootBuf);
                rescanAll();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    void AssetInspectorApp::drawAssetTree(const AssetTreeNode& node, bool isRoot)
    {
        if (!isRoot)
        {
            if (!treeNodeHasVisibleMatches(node, mAssetFilterBuf, mIssuesOnly))
                return;

            if (node.asset && node.children.empty())
            {
                const auto& item = *node.asset;
                const bool selected = mHasCurrentAsset && mCurrentAsset.physicalPath == item.physicalPath;
                if (!item.headerValid || item.brokenImportCount > 0)
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.55f, 0.45f, 1.0f));

                std::string label = node.name + "  [" + item.rootClassName + "]";
                if (ImGui::Selectable(label.c_str(), selected))
                {
                    std::snprintf(mOpenFileBuf, sizeof(mOpenFileBuf), "%s", item.physicalPath.string().c_str());
                    openAsset(item.physicalPath, item.virtualPath, item.sourceKind);
                }

                if (!item.headerValid || item.brokenImportCount > 0)
                    ImGui::PopStyleColor();
                return;
            }

            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth;
            if (mAssetFilterBuf[0] != '\0' || mIssuesOnly)
                flags |= ImGuiTreeNodeFlags_DefaultOpen;

            if (ImGui::TreeNodeEx(node.name.c_str(), flags))
            {
                if (node.asset)
                {
                    const auto& item = *node.asset;
                    const bool selected = mHasCurrentAsset && mCurrentAsset.physicalPath == item.physicalPath;
                    std::string label = item.virtualPath + "  [" + item.rootClassName + "]";
                    if (ImGui::Selectable(label.c_str(), selected))
                    {
                        std::snprintf(mOpenFileBuf, sizeof(mOpenFileBuf), "%s", item.physicalPath.string().c_str());
                        openAsset(item.physicalPath, item.virtualPath, item.sourceKind);
                    }
                }
                for (const auto& [_, child] : node.children)
                    drawAssetTree(*child, false);
                ImGui::TreePop();
            }
            return;
        }

        for (const auto& [_, child] : node.children)
            drawAssetTree(*child, false);
    }

    void AssetInspectorApp::drawAssetExplorerPanel()
    {
        if (!ImGui::Begin("Asset Explorer", &mShowAssetExplorer))
        {
            ImGui::End();
            return;
        }

        ImGui::SetNextItemWidth(-95.0f);
        ImGui::InputTextWithHint("##AssetFilter", "Filter assets...", mAssetFilterBuf, sizeof(mAssetFilterBuf));
        ImGui::SameLine();
        ImGui::Checkbox("Issues", &mIssuesOnly);

        if (ImGui::BeginTabBar("AssetListTabs"))
        {
            if (ImGui::BeginTabItem("Project"))
            {
                ImGui::BeginChild("ProjectTreeScroll", ImVec2(0, 260), ImGuiChildFlags_Borders);
                if (mProjectTree && !mProjectTree->children.empty())
                    drawAssetTree(*mProjectTree, true);
                else
                    ImGui::TextDisabled("No project assets scanned.");
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Engine"))
            {
                ImGui::BeginChild("EngineTreeScroll", ImVec2(0, 260), ImGuiChildFlags_Borders);
                if (mEngineTree && !mEngineTree->children.empty())
                    drawAssetTree(*mEngineTree, true);
                else
                    ImGui::TextDisabled("No engine assets scanned.");
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        ImGui::SeparatorText("Object Table");
        if (!mHasCurrentAsset)
        {
            ImGui::TextDisabled("Select an asset to view its object tables.");
        }
        else if (!mCurrentAsset.headerOk)
        {
            ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.35f, 1.0f), "Header Error: %s", mCurrentAsset.headerError.c_str());
        }
        else
        {
            ImGui::Text("Exports (%zu)", mCurrentAsset.objects.size());
            ImGui::BeginChild("ExportsList", ImVec2(0, 140), ImGuiChildFlags_Borders);
            for (int i = 0; i < static_cast<int>(mCurrentAsset.objects.size()); ++i)
            {
                const auto& obj = mCurrentAsset.objects[i];
                std::string label = "[" + std::to_string(i) + "] " + obj.exportClassName;
                if (obj.ownerId < 0)
                    label += "  (owner [" + std::to_string(-obj.ownerId - 1) + "])";
                else if (obj.ownerId > 0)
                    label += "  (owner Import[" + std::to_string(obj.ownerId - 1) + "])";
                if (!obj.classExistsInReflection)
                    label += " *";

                const bool selected = (mSelectedExportIndex == i && mSelectionKind == SelectionKind::Export);
                if (ImGui::Selectable(label.c_str(), selected))
                {
                    mSelectedExportIndex = i;
                    mSelectionKind = SelectionKind::Export;
                }
            }
            ImGui::EndChild();

            ImGui::Text("Imports (%zu)", mCurrentAsset.importResolutions.size());
            ImGui::BeginChild("ImportsList", ImVec2(0, 0), ImGuiChildFlags_Borders);
            for (int i = 0; i < static_cast<int>(mCurrentAsset.importResolutions.size()); ++i)
            {
                const auto& res = mCurrentAsset.importResolutions[i];
                if (!res.resolved)
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.50f, 0.42f, 1.0f));
                else if (!res.classMatches)
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.78f, 0.25f, 1.0f));

                std::string label = "[" + std::to_string(i) + "] "
                    + std::string(res.entry.className.toStringView()) + " : "
                    + (res.entry.assetPath.empty() ? res.entry.guid.toString() : res.entry.assetPath);

                const bool selected = (mSelectedImportIndex == i && mSelectionKind == SelectionKind::Import);
                if (ImGui::Selectable(label.c_str(), selected))
                {
                    mSelectedImportIndex = i;
                    mSelectionKind = SelectionKind::Import;
                    std::string g = res.entry.guid.toString();
                    std::snprintf(mEditGuidBuf, sizeof(mEditGuidBuf), "%s", g.c_str());
                }

                if (!res.resolved || !res.classMatches)
                    ImGui::PopStyleColor();
            }
            ImGui::EndChild();
        }

        ImGui::End();
    }

    void AssetInspectorApp::drawInspectorPanel()
    {
        if (!ImGui::Begin("Inspector", &mShowInspector))
        {
            ImGui::End();
            return;
        }

        if (!mHasCurrentAsset || !mCurrentAsset.headerOk)
        {
            ImGui::TextDisabled("Select or open an asset to inspect its properties.");
            ImGui::End();
            return;
        }

        if (mSelectedExportIndex < 0 || mSelectedExportIndex >= static_cast<int>(mCurrentAsset.objects.size()))
        {
            ImGui::TextDisabled("No export object selected.");
            ImGui::End();
            return;
        }

        const auto& obj = mCurrentAsset.objects[mSelectedExportIndex];
        ImGui::Text("%s  Export[%d]", obj.exportClassName.c_str(), mSelectedExportIndex);
        ImGui::TextDisabled(
            "GUID: %s | Version: %u | Props: %u | Body: %llu B | Reflection: %s",
            obj.guid.toString().c_str(),
            obj.bodyVersion,
            obj.bodyPropCount,
            static_cast<unsigned long long>(obj.bodyByteLength),
            obj.classExistsInReflection ? "Matched" : "Missing"
        );

        ImGui::SetNextItemWidth(260.0f);
        ImGui::InputTextWithHint("##PropFilter", "Filter properties...", mPropFilterBuf, sizeof(mPropFilterBuf));
        ImGui::SameLine();
        ImGui::Checkbox("Schema Issues Only", &mShowOnlySchemaIssues);

        constexpr ImGuiTableFlags tableFlags = ImGuiTableFlags_BordersV
            | ImGuiTableFlags_BordersOuterH
            | ImGuiTableFlags_Resizable
            | ImGuiTableFlags_RowBg
            | ImGuiTableFlags_ScrollY;

        if (ImGui::BeginTable("PropertiesTable", 5, tableFlags))
        {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.25f);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.20f);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.33f);
            ImGui::TableSetupColumn("Schema", ImGuiTableColumnFlags_WidthFixed, 95.0f);
            ImGui::TableSetupColumn("Offset / Size", ImGuiTableColumnFlags_WidthFixed, 100.0f);
            ImGui::TableHeadersRow();

            for (int i = 0; i < static_cast<int>(obj.properties.size()); ++i)
            {
                const auto& prop = obj.properties[i];
                if (mShowOnlySchemaIssues && prop.status == SchemaStatus::Matched)
                    continue;
                if (!containsCaseInsensitive(prop.name, mPropFilterBuf) &&
                    !containsCaseInsensitive(prop.recordedTypeName, mPropFilterBuf))
                    continue;
                drawPropertyNode(prop, i);
            }

            ImGui::EndTable();
        }

        ImGui::End();
    }

    void AssetInspectorApp::drawPropertyNode(const ParsedProperty& prop, int nodeIndex)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        ImGui::PushID(nodeIndex);
        const bool hasChildren = prop.value && (
            !prop.value->structProperties.empty() ||
            !prop.value->elements.empty() ||
            !prop.value->mapEntries.empty()
        );

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanFullWidth;
        if (!hasChildren)
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;

        const bool open = ImGui::TreeNodeEx(prop.name.c_str(), flags);
        if (ImGui::IsItemClicked())
        {
            if (prop.value && prop.value->kind == ValueKind::ObjectRef)
            {
                if (prop.value->isImportRef && prop.value->refTableIndex < mCurrentAsset.importResolutions.size())
                {
                    mSelectedImportIndex = static_cast<int>(prop.value->refTableIndex);
                    mSelectionKind = SelectionKind::Import;
                    std::string g = mCurrentAsset.importResolutions[mSelectedImportIndex].entry.guid.toString();
                    std::snprintf(mEditGuidBuf, sizeof(mEditGuidBuf), "%s", g.c_str());
                }
                else if (!prop.value->isImportRef && prop.value->refTableIndex < mCurrentAsset.objects.size())
                {
                    mSelectedExportIndex = static_cast<int>(prop.value->refTableIndex);
                    mSelectionKind = SelectionKind::Export;
                }
            }
            else
            {
                mSelectionKind = SelectionKind::Property;
                mSelectedPropName = prop.name;
                mSelectedPropRecordedType = prop.recordedTypeName;
                mSelectedPropExpectedType = prop.expectedTypeName;
                mSelectedPropStatus = prop.status;
                mSelectedPropOffset = prop.offset;
                mSelectedPropSize = prop.size;
                mSelectedHexBytes = prop.rawBytes;
            }
        }

        if (ImGui::BeginPopupContextItem("PropCtx"))
        {
            if (ImGui::MenuItem("Copy Name"))
                ImGui::SetClipboardText(prop.name.c_str());
            if (prop.value && ImGui::MenuItem("Copy Value"))
                ImGui::SetClipboardText(prop.value->summary().c_str());
            if (prop.value && (prop.value->kind == ValueKind::Guid || prop.value->kind == ValueKind::ObjectRef || prop.value->kind == ValueKind::SoftRef))
            {
                if (ImGui::MenuItem("Copy GUID"))
                    ImGui::SetClipboardText(prop.value->guidVal.toString().c_str());
            }
            ImGui::EndPopup();
        }

        ImGui::TableNextColumn();
        ImGui::TextUnformatted(prop.recordedTypeName.c_str());

        ImGui::TableNextColumn();
        if (prop.value)
        {
            if (prop.value->kind == ValueKind::ObjectRef && !prop.value->refResolved)
                ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.38f, 1.0f), "%s", prop.value->summary().c_str());
            else
                ImGui::TextUnformatted(prop.value->summary().c_str());
        }

        ImGui::TableNextColumn();
        ImGui::TextColored(statusColor(prop.status), "%s", statusText(prop.status));

        ImGui::TableNextColumn();
        ImGui::Text("%llu / %llu", static_cast<unsigned long long>(prop.offset), static_cast<unsigned long long>(prop.size));

        if (hasChildren && open)
        {
            if (!prop.value->structProperties.empty())
            {
                for (int i = 0; i < static_cast<int>(prop.value->structProperties.size()); ++i)
                    drawPropertyNode(prop.value->structProperties[i], i);
            }
            else if (!prop.value->elements.empty())
            {
                for (int i = 0; i < static_cast<int>(prop.value->elements.size()); ++i)
                {
                    if (prop.value->elements[i])
                        drawValueNode("[" + std::to_string(i) + "]", *prop.value->elements[i], prop.value->elements[i]->typeName.c_str(), i);
                }
            }
            else if (!prop.value->mapEntries.empty())
            {
                for (int i = 0; i < static_cast<int>(prop.value->mapEntries.size()); ++i)
                {
                    const auto& [k, mv] = prop.value->mapEntries[i];
                    std::string keyLabel = k ? k->summary() : "<null>";
                    if (mv)
                        drawValueNode(keyLabel, *mv, mv->typeName.c_str(), i);
                }
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    void AssetInspectorApp::drawValueNode(const std::string& label, const ParsedValue& val, const char* typeName, int nodeIndex)
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        ImGui::PushID(nodeIndex);
        const bool hasChildren = !val.structProperties.empty() || !val.elements.empty() || !val.mapEntries.empty();
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanFullWidth;
        if (!hasChildren)
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;

        const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
        if (ImGui::IsItemClicked() && val.kind == ValueKind::ObjectRef)
        {
            if (val.isImportRef && val.refTableIndex < mCurrentAsset.importResolutions.size())
            {
                mSelectedImportIndex = static_cast<int>(val.refTableIndex);
                mSelectionKind = SelectionKind::Import;
                std::string g = mCurrentAsset.importResolutions[mSelectedImportIndex].entry.guid.toString();
                std::snprintf(mEditGuidBuf, sizeof(mEditGuidBuf), "%s", g.c_str());
            }
            else if (!val.isImportRef && val.refTableIndex < mCurrentAsset.objects.size())
            {
                mSelectedExportIndex = static_cast<int>(val.refTableIndex);
                mSelectionKind = SelectionKind::Export;
            }
        }

        if (ImGui::BeginPopupContextItem("ValCtx"))
        {
            if (ImGui::MenuItem("Copy Value"))
                ImGui::SetClipboardText(val.summary().c_str());
            if (val.kind == ValueKind::Guid || val.kind == ValueKind::ObjectRef || val.kind == ValueKind::SoftRef)
            {
                if (ImGui::MenuItem("Copy GUID"))
                    ImGui::SetClipboardText(val.guidVal.toString().c_str());
            }
            ImGui::EndPopup();
        }

        ImGui::TableNextColumn();
        ImGui::TextUnformatted(typeName ? typeName : "");

        ImGui::TableNextColumn();
        if (val.kind == ValueKind::ObjectRef && !val.refResolved)
            ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.38f, 1.0f), "%s", val.summary().c_str());
        else
            ImGui::TextUnformatted(val.summary().c_str());

        ImGui::TableNextColumn();
        ImGui::TextDisabled("-");

        ImGui::TableNextColumn();
        ImGui::TextDisabled("-");

        if (hasChildren && open)
        {
            for (int i = 0; i < static_cast<int>(val.structProperties.size()); ++i)
                drawPropertyNode(val.structProperties[i], i);
            for (int i = 0; i < static_cast<int>(val.elements.size()); ++i)
            {
                if (val.elements[i])
                    drawValueNode("[" + std::to_string(i) + "]", *val.elements[i], val.elements[i]->typeName.c_str(), i);
            }
            for (int i = 0; i < static_cast<int>(val.mapEntries.size()); ++i)
            {
                const auto& [k, mv] = val.mapEntries[i];
                if (mv)
                    drawValueNode(k ? k->summary() : "<null>", *mv, mv->typeName.c_str(), i);
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    void AssetInspectorApp::drawDetailsPanel()
    {
        if (!ImGui::Begin("Details", &mShowDetails))
        {
            ImGui::End();
            return;
        }

        if (!mHasCurrentAsset || !mCurrentAsset.headerOk)
        {
            ImGui::TextDisabled("No asset opened.");
            ImGui::End();
            return;
        }

        ImGui::SeparatorText("Asset Overview");
        ImGui::TextWrapped("Virtual Path: %s", mCurrentAsset.virtualPath.c_str());
        ImGui::TextWrapped("Physical Path: %s", mCurrentAsset.physicalPath.string().c_str());
        ImGui::Text("File Size: %llu B  (Header %u B | Body %llu B | Bulk %llu B)",
            static_cast<unsigned long long>(mCurrentAsset.fileSize),
            mCurrentAsset.header.headerByteLength,
            static_cast<unsigned long long>(mCurrentAsset.header.bodyByteLength),
            static_cast<unsigned long long>(mCurrentAsset.fileSize >= mCurrentAsset.bulkSectionOffset
                ? (mCurrentAsset.fileSize - mCurrentAsset.bulkSectionOffset) : 0));

        if (mSelectionKind == SelectionKind::Export &&
            mSelectedExportIndex >= 0 && mSelectedExportIndex < static_cast<int>(mCurrentAsset.objects.size()))
        {
            const auto& obj = mCurrentAsset.objects[mSelectedExportIndex];
            ImGui::SeparatorText("Export Object");
            ImGui::Text("Index: %d (Ref ID: %d)", mSelectedExportIndex, obj.exportId);
            ImGui::Text("Class: %s", obj.exportClassName.c_str());
            ImGui::Text("GUID: %s", obj.guid.toString().c_str());
            ImGui::Text("Owner ID: %d", obj.ownerId);
            ImGui::Text("Body Version: %u", obj.bodyVersion);
            ImGui::Text("Body Properties: %u", obj.bodyPropCount);
            ImGui::Text("Body Size: %llu bytes", static_cast<unsigned long long>(obj.bodyByteLength));
            ImGui::Text("Reflection: %s", obj.classExistsInReflection ? "Available" : "Missing");
        }
        else if (mSelectionKind == SelectionKind::Import &&
            mSelectedImportIndex >= 0 && mSelectedImportIndex < static_cast<int>(mCurrentAsset.importResolutions.size()))
        {
            const auto& res = mCurrentAsset.importResolutions[mSelectedImportIndex];
            ImGui::SeparatorText("Import Reference");
            ImGui::Text("Index: %d (Ref ID: +%d)", mSelectedImportIndex, mSelectedImportIndex + 1);
            ImGui::Text("Class: %s", std::string(res.entry.className.toStringView()).c_str());
            ImGui::TextWrapped("Path: %s", res.entry.assetPath.c_str());
            ImGui::Text("GUID: %s", res.entry.guid.toString().c_str());
            if (res.resolved)
                ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1.0f), "Resolved: %s", res.resolvedPath.c_str());
            else
                ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.38f, 1.0f), "Unresolved");

            if (ImGui::TreeNode("Edit Header Reference"))
            {
                if (mCurrentAsset.sourceKind == AssetSourceKind::Engine)
                    ImGui::Checkbox("Allow editing Engine asset", &mAllowEngineEdit);

                const bool canEdit = (mCurrentAsset.sourceKind != AssetSourceKind::Engine) || mAllowEngineEdit;
                if (!canEdit)
                {
                    ImGui::TextDisabled("Engine assets are read-only by default.");
                }
                else
                {
                    ImGui::InputText("GUID", mEditGuidBuf, sizeof(mEditGuidBuf));
                    if (ImGui::Button("Save Header"))
                    {
                        Guid newGuid = Guid::fromString(mEditGuidBuf);
                        if (!newGuid.isValid())
                        {
                            mStatusMessage = "Invalid GUID format";
                        }
                        else
                        {
                            auto newImports = mCurrentAsset.header.imports;
                            newImports[mSelectedImportIndex].guid = newGuid;
                            if (const ScannedAssetSummary* target = mIndex.findByGuid(newGuid))
                            {
                                newImports[mSelectedImportIndex].assetPath = target->virtualPath;
                                newImports[mSelectedImportIndex].className = HString(target->rootClassName);
                            }
                            std::string err;
                            if (AssetParser::patchHeaderImports(mCurrentAsset.physicalPath, newImports, err))
                            {
                                mStatusMessage = "Saved header";
                                rescanAll();
                                openAsset(mCurrentAsset.physicalPath, mCurrentAsset.virtualPath, mCurrentAsset.sourceKind);
                            }
                            else
                            {
                                mStatusMessage = "Save failed: " + err;
                            }
                        }
                    }

                    ImGui::SetNextItemWidth(-1.0f);
                    ImGui::InputTextWithHint("##TargetPicker", "Filter target asset...", mTargetAssetFilterBuf, sizeof(mTargetAssetFilterBuf));
                    ImGui::BeginChild("TargetAssetList", ImVec2(0, 180), ImGuiChildFlags_Borders);
                    for (const ScannedAssetSummary* candidate : mIndex.getAllAssetsSorted())
                    {
                        if (!candidate->headerValid)
                            continue;
                        if (!containsCaseInsensitive(candidate->virtualPath, mTargetAssetFilterBuf) &&
                            !containsCaseInsensitive(candidate->rootClassName, mTargetAssetFilterBuf))
                            continue;

                        std::string label = candidate->virtualPath + "  (" + candidate->rootClassName + ")";
                        if (ImGui::Selectable(label.c_str()))
                        {
                            auto newImports = mCurrentAsset.header.imports;
                            newImports[mSelectedImportIndex].guid = candidate->rootGuid;
                            newImports[mSelectedImportIndex].className = HString(candidate->rootClassName);
                            newImports[mSelectedImportIndex].assetPath = candidate->virtualPath;

                            std::string err;
                            if (AssetParser::patchHeaderImports(mCurrentAsset.physicalPath, newImports, err))
                            {
                                mStatusMessage = "Updated import -> " + candidate->virtualPath;
                                rescanAll();
                                openAsset(mCurrentAsset.physicalPath, mCurrentAsset.virtualPath, mCurrentAsset.sourceKind);
                                break;
                            }
                            else
                            {
                                mStatusMessage = "Save failed: " + err;
                            }
                        }
                    }
                    ImGui::EndChild();
                }
                ImGui::TreePop();
            }
        }
        else if (mSelectionKind == SelectionKind::Property)
        {
            ImGui::SeparatorText("Property");
            ImGui::Text("Name: %s", mSelectedPropName.c_str());
            ImGui::Text("Recorded Type: %s", mSelectedPropRecordedType.c_str());
            if (!mSelectedPropExpectedType.empty())
                ImGui::Text("Engine Type: %s", mSelectedPropExpectedType.c_str());
            ImGui::TextColored(statusColor(mSelectedPropStatus), "Schema: %s", statusText(mSelectedPropStatus));
            ImGui::Text("Offset / Size: %llu / %llu bytes",
                static_cast<unsigned long long>(mSelectedPropOffset),
                static_cast<unsigned long long>(mSelectedPropSize));

            ImGui::SeparatorText("Raw Bytes");
            if (mSelectedHexBytes.empty())
            {
                ImGui::TextDisabled("<empty>");
            }
            else
            {
                ImGui::BeginChild("HexScroll", ImVec2(0, 0), ImGuiChildFlags_Borders);
                for (size_t row = 0; row < mSelectedHexBytes.size(); row += 16)
                {
                    char line[128];
                    int pos = std::snprintf(line, sizeof(line), "%04zX: ", row);
                    for (size_t col = 0; col < 16; ++col)
                    {
                        if (row + col < mSelectedHexBytes.size())
                            pos += std::snprintf(line + pos, sizeof(line) - pos, "%02X ", mSelectedHexBytes[row + col]);
                        else
                            pos += std::snprintf(line + pos, sizeof(line) - pos, "   ");
                    }
                    pos += std::snprintf(line + pos, sizeof(line) - pos, " ");
                    for (size_t col = 0; col < 16 && row + col < mSelectedHexBytes.size(); ++col)
                    {
                        unsigned char c = mSelectedHexBytes[row + col];
                        line[pos++] = (c >= 32 && c < 127) ? static_cast<char>(c) : '.';
                    }
                    line[pos] = '\0';
                    ImGui::TextUnformatted(line);
                }
                ImGui::EndChild();
            }
        }

        ImGui::End();
    }

    void AssetInspectorApp::drawDiagnosticsPanel()
    {
        if (!ImGui::Begin("Diagnostics", &mShowDiagnostics))
        {
            ImGui::End();
            return;
        }
        if (!mHasCurrentAsset)
        {
            ImGui::TextDisabled("No asset opened.");
            ImGui::End();
            return;
        }

        if (mCurrentAsset.diagnostics.empty())
        {
            ImGui::TextDisabled("No diagnostics.");
            ImGui::End();
            return;
        }

        ImGui::BeginChild("DiagScroll");
        for (const auto& d : mCurrentAsset.diagnostics)
        {
            ImVec4 col = ImVec4(0.8f, 0.8f, 0.8f, 1.0f);
            const char* tag = "[INFO]";
            if (d.severity == DiagnosticEntry::Severity::Warning)
            {
                col = ImVec4(0.95f, 0.78f, 0.25f, 1.0f);
                tag = "[WARN]";
            }
            else if (d.severity == DiagnosticEntry::Severity::Error)
            {
                col = ImVec4(0.95f, 0.45f, 0.38f, 1.0f);
                tag = "[ERR ]";
            }
            ImGui::TextColored(col, "%s [%s] %s", tag, d.location.c_str(), d.message.c_str());
        }
        ImGui::EndChild();
        ImGui::End();
    }
}
