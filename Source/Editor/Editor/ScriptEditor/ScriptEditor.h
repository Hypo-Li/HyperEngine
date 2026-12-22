#pragma once
#include "../AssetEditorWindow.h"

#include <Core/Asset/Asset.h>
#include <Engine/Script/Script.h>
#include <LanguageIntelligence/Providers/CSharpProvider.h>
#include <ScriptCompiler/ScriptCompilerTypes.h>

#include <TextEditor.h>

#include <string>
#include <vector>

namespace hyp::ed
{
    class ScriptEditor final : public AssetEditorWindow
    {
    public:
        ScriptEditor(Asset& asset, UndoStack& undoStack);

        bool needsApply() const noexcept { return mNeedsApply; }
        void applyPendingChanges();

    protected:
        void onDraw() override;

    private:
        void refreshReferencesText();
        void refreshSourceSyntaxHighlighting(const std::vector<lang::SourceEdit>& edits = {});
        void compile();
        void drawTypes() const;
        void drawDiagnostics() const;

        Script* mScript = nullptr;
        TextEditor mSourceEditor;
        lang::CSharpSyntaxHighlighter mSourceSyntaxHighlighter;
        std::string mPreviousSource;
        std::string mAssemblyName;
        std::string mReferences;
        bool mNeedsApply = false;
        std::string mStatus;
        std::vector<ScriptCompilerDiagnostic> mDiagnostics;
    };
}
