#pragma once
#include "AssetParser.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace hyp::inspector
{
    struct AssetTreeNode
    {
        std::string name;
        std::map<std::string, std::unique_ptr<AssetTreeNode>> children;
        const ScannedAssetSummary* asset = nullptr;
    };

    class AssetInspectorApp
    {
    public:
        void initialize(
            const std::filesystem::path& engineAssetRoot,
            const std::filesystem::path& projectAssetRoot,
            const std::filesystem::path& initialFile = {}
        );

        void drawUi();
        bool shouldExit() const noexcept { return mRequestExit; }

    private:
        enum class SelectionKind
        {
            None,
            Export,
            Import,
            Property,
        };

        void rescanAll();
        void rebuildAssetTrees();
        void openAsset(const std::filesystem::path& physicalPath, const std::string& virtualPath, AssetSourceKind sourceKind);

        void drawMenuBar();
        void drawPopups();
        void drawAssetExplorerPanel();
        void drawAssetTree(const AssetTreeNode& node, bool isRoot);
        void drawInspectorPanel();
        void drawDetailsPanel();
        void drawDiagnosticsPanel();

        void drawPropertyNode(const ParsedProperty& prop, int nodeIndex);
        void drawValueNode(const std::string& label, const ParsedValue& val, const char* typeName, int nodeIndex);

    private:
        std::filesystem::path mEngineAssetRoot;
        std::filesystem::path mProjectAssetRoot;

        char mProjectRootBuf[512] = {};
        char mOpenFileBuf[512] = {};
        char mAssetFilterBuf[128] = {};
        char mPropFilterBuf[128] = {};
        char mTargetAssetFilterBuf[128] = {};
        char mEditGuidBuf[64] = {};

        bool mIssuesOnly = false;
        bool mAllowEngineEdit = false;
        bool mShowOnlySchemaIssues = false;
        bool mLayoutInitialized = false;
        bool mResetLayout = false;
        bool mRequestExit = false;

        bool mShowAssetExplorer = true;
        bool mShowInspector = true;
        bool mShowDetails = true;
        bool mShowDiagnostics = true;

        bool mOpenAssetPopup = false;
        bool mSetProjectRootPopup = false;

        AssetIndex mIndex;
        std::unique_ptr<AssetTreeNode> mProjectTree;
        std::unique_ptr<AssetTreeNode> mEngineTree;

        bool mHasCurrentAsset = false;
        ParsedAsset mCurrentAsset;
        int mSelectedExportIndex = 0;
        int mSelectedImportIndex = -1;
        SelectionKind mSelectionKind = SelectionKind::None;

        std::string mSelectedPropName;
        std::string mSelectedPropRecordedType;
        std::string mSelectedPropExpectedType;
        SchemaStatus mSelectedPropStatus = SchemaStatus::Matched;
        uint64_t mSelectedPropOffset = 0;
        uint64_t mSelectedPropSize = 0;
        std::vector<uint8_t> mSelectedHexBytes;

        std::string mStatusMessage;
    };
}
