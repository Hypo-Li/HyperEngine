#pragma once

#include <LanguageIntelligence/TreeSitterEdit.h>

#include <TextEditor.h>

#include <string>
#include <vector>

namespace hyp::ed
{
    // Replays a TextEditor transaction against its pre-edit source and emits the exact
    // tree-sitter edit sequence. The caller verifies workingText against the live document.
    std::vector<lang::SourceEdit> buildTreeSitterSourceEdits(
        std::string& workingText,
        const std::vector<TextEditor::Change>& changes);
}
