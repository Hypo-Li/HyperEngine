#include "ScriptEditor.h"
#include "ScriptEditorTab.h"
#include "../AssetEditorRegistry.h"
#include "../ScriptBuildService.h"
#include "../TextEditorTreeSitter.h"

#include <Core/Asset/AssetManager.h>
#include <Core/Common/LogSystem.h>
#include <Engine/Context.h>
#include <Engine/Script/Script.h>

#include <HypImGui/ImGuiFrontend.h>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <sstream>

namespace hyp::ed
{
    namespace
    {
        AssetEditorRegistrar<Script, ScriptEditorTab> gRegistrar;

        std::string trim(std::string value)
        {
            const size_t first = value.find_first_not_of(" \t\r");
            if (first == std::string::npos)
                return {};
            const size_t last = value.find_last_not_of(" \t\r");
            return value.substr(first, last - first + 1);
        }

        std::vector<std::string> splitReferences(const std::string& text)
        {
            std::vector<std::string> references;
            std::stringstream stream(text);
            std::string line;
            while (std::getline(stream, line))
            {
                line = trim(std::move(line));
                if (!line.empty())
                    references.push_back(std::move(line));
            }
            return references;
        }

        const char* kindName(ScriptTypeKind kind)
        {
            switch (kind)
            {
            case ScriptTypeKind::Entity_Script: return "Entity Script";
            default: return "Enum";
            }
        }

        TextEditor::Color sourceColor(lang::CSharpSyntaxKind kind)
        {
            switch (kind)
            {
            case lang::CSharpSyntaxKind::Namespace: return TextEditor::Color::knownIdentifier;
            case lang::CSharpSyntaxKind::Type: return TextEditor::Color::knownIdentifier;
            case lang::CSharpSyntaxKind::Method: return TextEditor::Color::preprocessor;
            case lang::CSharpSyntaxKind::Variable: return TextEditor::Color::identifier;
            case lang::CSharpSyntaxKind::Parameter: return TextEditor::Color::parameter;
            case lang::CSharpSyntaxKind::Property: return TextEditor::Color::text;
            case lang::CSharpSyntaxKind::EnumMember: return TextEditor::Color::enumMember;
            }
            return TextEditor::Color::identifier;
        }
    }

    ScriptEditor::ScriptEditor(Asset& asset, UndoStack& undoStack) :
        AssetEditorWindow(asset, undoStack),
        mScript(asset.getOrLoadRootObject<Script>())
    {
        if (!mScript)
            return;

        mSourceEditor.SetLanguage(TextEditor::Language::Cs());
        TextEditor::Palette sourcePalette = TextEditor::GetDarkPalette();
        sourcePalette[static_cast<size_t>(TextEditor::Color::keyword)] = IM_COL32(0xD8, 0xA0, 0xDF, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::number)] = IM_COL32(0xB5, 0xCE, 0xA8, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::string)] = IM_COL32(0xE8, 0xC9, 0xBB, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::punctuation)] = IM_COL32(0xD4, 0xD4, 0xD4, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::preprocessor)] = IM_COL32(0xDC, 0xDC, 0xAA, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::identifier)] = IM_COL32(0x9C, 0xDC, 0xFE, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::knownIdentifier)] = IM_COL32(0x4E, 0xC9, 0xB0, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::text)] = IM_COL32(0xDA, 0xDA, 0xDA, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::background)] = IM_COL32(0x1E, 0x1E, 0x1E, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::lineNumber)] = IM_COL32(0x85, 0x85, 0x85, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::currentLineNumber)] = IM_COL32(0xC6, 0xC6, 0xC6, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::whitespace)] = IM_COL32(0xE3, 0xE4, 0xE2, 0x29);
        sourcePalette[static_cast<size_t>(TextEditor::Color::declaration)] = IM_COL32(0x56, 0x9C, 0xD6, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::parameter)] = IM_COL32(0x9A, 0x9A, 0x9A, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::globalVariable)] = IM_COL32(0xC8, 0xC8, 0xC8, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::enumMember)] = IM_COL32(0xB8, 0xD7, 0xA3, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::macro)] = IM_COL32(0xBE, 0xB7, 0xFF, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::comment)] = IM_COL32(0x6A, 0x99, 0x55, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::cursor)] = IM_COL32(0xAE, 0xAF, 0xAD, 255);
        sourcePalette[static_cast<size_t>(TextEditor::Color::selection)] = IM_COL32(0x26, 0x4F, 0x78, 255);
        const ImU32 punctuationColor = sourcePalette.get(TextEditor::Color::punctuation);
        sourcePalette[static_cast<size_t>(TextEditor::Color::matchingBracketBackground)] =
            sourcePalette.get(TextEditor::Color::background);
        sourcePalette[static_cast<size_t>(TextEditor::Color::matchingBracketActive)] =
            sourcePalette.get(TextEditor::Color::background);
        sourcePalette[static_cast<size_t>(TextEditor::Color::matchingBracketLevel1)] = punctuationColor;
        sourcePalette[static_cast<size_t>(TextEditor::Color::matchingBracketLevel2)] = punctuationColor;
        sourcePalette[static_cast<size_t>(TextEditor::Color::matchingBracketLevel3)] = punctuationColor;
        sourcePalette[static_cast<size_t>(TextEditor::Color::matchingBracketError)] = punctuationColor;
        mSourceEditor.SetPalette(sourcePalette);
        mSourceEditor.SetInsertSpacesOnTabs(true);
        mSourceEditor.SetShowLineNumbersEnabled(true);
        mSourceEditor.SetLineNumberLeftMargin(1);
        mSourceEditor.SetLineFoldingEnabled(true);
        mSourceEditor.SetText(mScript->getSource());
        refreshSourceSyntaxHighlighting();
        mPreviousSource = mSourceEditor.GetText();
        mSourceEditor.SetTransactionCallback([this](const std::vector<TextEditor::Change>& changes)
        {
            mNeedsApply = true;
            std::string workingText = mPreviousSource;
            std::vector<lang::SourceEdit> edits = buildTreeSitterSourceEdits(workingText, changes);
            const std::string currentSource = mSourceEditor.GetText();
            if (workingText != currentSource)
                edits.clear();
            refreshSourceSyntaxHighlighting(edits);
            mPreviousSource = currentSource;
        });
        mAssemblyName = std::string(mScript->getAssemblyName().toStringView());
        refreshReferencesText();
    }

    void ScriptEditor::refreshReferencesText()
    {
        mReferences.clear();
        if (!mScript)
            return;

        for (const HString& reference : mScript->getReferences())
        {
            if (!mReferences.empty())
                mReferences.push_back('\n');
            mReferences += reference.toStringView();
        }
    }

    void ScriptEditor::refreshSourceSyntaxHighlighting(const std::vector<lang::SourceEdit>& edits)
    {
        std::vector<TextEditor::SemanticToken> semanticTokens;
        for (const lang::CSharpSyntaxToken& token : mSourceSyntaxHighlighter.analyze(mSourceEditor.GetText(), edits))
        {
            semanticTokens.emplace_back(
                TextEditor::DocPos(token.line, token.startCodePoint),
                TextEditor::DocPos(token.line, token.endCodePoint),
                sourceColor(token.kind));
        }
        mSourceEditor.SetSemanticTokens(std::move(semanticTokens));
    }

    void ScriptEditor::applyPendingChanges()
    {
        if (!mScript)
            return;

        std::vector<HString> references;
        for (const std::string& reference : splitReferences(mReferences))
            references.emplace_back(reference);

        mScript->setSource(mSourceEditor.GetText());
        mScript->setAssemblyName(HString(mAssemblyName));
        mScript->setReferences(std::move(references));
        getAsset().setDirty(true);
        mNeedsApply = false;
        compile();
    }

    void ScriptEditor::compile()
    {
        mDiagnostics.clear();

        const ScriptBuildResult build = ScriptBuildService::get().build(Context::get().getAssetManager());
        if (build.status == ScriptBuildResult::Status::Unavailable)
        {
            mStatus = "The C# toolchain is unavailable.";
            return;
        }

        const std::string& path = getAsset().getPath();
        for (const ScriptCompilerDiagnostic& diagnostic : build.compiler.diagnostics)
        {
            if (diagnostic.sourcePath.empty() || diagnostic.sourcePath == path)
                mDiagnostics.push_back(diagnostic);
        }

        const auto metadata = std::find_if(build.compiler.metadata.begin(), build.compiler.metadata.end(),
            [&path](const ScriptFileMetadata& file) { return file.path == path; });
        if (metadata == build.compiler.metadata.end())
        {
            mStatus = build.compiler.error.empty() ? "Compilation failed." : "Compilation failed: " + build.compiler.error;
            return;
        }

        mStatus = "Compiled.";
        if (metadata->types != mScript->getTypes())
        {
            mScript->setTypes(metadata->types);
            getAsset().setDirty(true);
        }
    }

    void ScriptEditor::drawTypes() const
    {
        if (!ImGui::CollapsingHeader("Script Types", ImGuiTreeNodeFlags_DefaultOpen))
            return;

        if (mScript->getTypes().empty())
            ImGui::TextDisabled("No types yet. Apply to compile.");

        for (const ScriptTypeInfo& type : mScript->getTypes())
        {
            const std::string title = std::string(type.fullName.toStringView()) + " (" + kindName(type.kind)
                + (type.isAbstract ? ", abstract" : "") + ")";
            if (!ImGui::TreeNode(title.c_str()))
                continue;

            for (const ScriptFieldInfo& field : type.fields)
            {
                ImGui::BulletText("%s : %s%s%s", field.name.toCString(), field.typeName.toCString(),
                    field.defaultValue.empty() ? "" : " = ", field.defaultValue.c_str());
            }
            for (const HString& member : type.enumMembers)
                ImGui::BulletText("%s", member.toCString());
            ImGui::TreePop();
        }
    }

    void ScriptEditor::drawDiagnostics() const
    {
        if (mDiagnostics.empty())
            return;
        if (!ImGui::CollapsingHeader("Diagnostics", ImGuiTreeNodeFlags_DefaultOpen))
            return;

        for (const ScriptCompilerDiagnostic& diagnostic : mDiagnostics)
        {
            const ImVec4 color = diagnostic.severity == ScriptDiagnosticSeverity::Error
                ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
                : diagnostic.severity == ScriptDiagnosticSeverity::Warning
                    ? ImVec4(1.0f, 0.85f, 0.3f, 1.0f) : ImGui::GetStyleColorVec4(ImGuiCol_Text);
            ImGui::TextColored(color, "(%d,%d) %s: %s", diagnostic.line, diagnostic.column,
                diagnostic.id.c_str(), diagnostic.message.c_str());
        }
    }

    void ScriptEditor::onDraw()
    {
        if (!mScript)
        {
            ImGui::TextDisabled("Script failed to load.");
            return;
        }

        ImGui::BeginDisabled(!mNeedsApply);
        if (ImGui::Button("Apply"))
            applyPendingChanges();
        ImGui::EndDisabled();

        ImGui::SameLine();
        const bool canSave = mNeedsApply || getAsset().isDirty();
        ImGui::BeginDisabled(!canSave);
        if (ImGui::Button("Save"))
        {
            if (mNeedsApply)
                applyPendingChanges();

            if (!getAsset().save())
                LOG_ERROR("Failed to save Script asset '{}'.", getAsset().getPath());
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::TextUnformatted(mNeedsApply ? "Changes not applied." : mStatus.c_str());

        ImGui::Separator();
        ImGui::TextUnformatted("Assembly");
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::InputText("##AssemblyName", &mAssemblyName))
            mNeedsApply = true;

        ImGui::TextUnformatted("References (one assembly per line)");
        if (ImGui::InputTextMultiline("##References", &mReferences, ImVec2(-1.0f, ImGui::GetTextLineHeight() * 4.0f)))
            mNeedsApply = true;

        ImGui::TextUnformatted("Source");
        const float sourceHeight = std::max(ImGui::GetContentRegionAvail().y * 0.55f, ImGui::GetTextLineHeight() * 8.0f);
        if (ImGui::BeginChild("ScriptSourceEditorChild", ImVec2(-1.0f, sourceHeight), ImGuiChildFlags_ResizeY))
        {
            ImGui::PushFont(ImGuiFrontend::getMonospaceFont());
            mSourceEditor.Render("##ScriptSourceEditor", ImVec2(-1.0f, -1.0f));
            ImGui::PopFont();
        }
        ImGui::EndChild();

        drawTypes();
        drawDiagnostics();
    }
}
