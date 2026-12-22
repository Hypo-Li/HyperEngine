#include "TextEditorTreeSitter.h"

#include <algorithm>

namespace hyp::ed
{
    namespace
    {
        struct BytePosition
        {
            size_t byteOffset = 0;
            lang::SourcePoint point;
        };

        BytePosition bytePositionForDocPos(std::string_view source, TextEditor::DocPos position)
        {
            size_t lineStart = 0;
            for (size_t line = 0; line < position.line; ++line)
            {
                const size_t newline = source.find('\n', lineStart);
                if (newline == std::string_view::npos)
                    return { source.size(), { static_cast<uint32_t>(line), 0 } };
                lineStart = newline + 1;
            }

            size_t byteColumn = 0;
            size_t codePoints = 0;
            while (lineStart + byteColumn < source.size() && source[lineStart + byteColumn] != '\n' &&
                codePoints < position.index)
            {
                const unsigned char byte = static_cast<unsigned char>(source[lineStart + byteColumn]);
                byteColumn += byte < 0x80 ? 1 : byte < 0xE0 ? 2 : byte < 0xF0 ? 3 : 4;
                ++codePoints;
            }
            return { lineStart + byteColumn, { static_cast<uint32_t>(position.line), static_cast<uint32_t>(byteColumn) } };
        }
    }

    std::vector<lang::SourceEdit> buildTreeSitterSourceEdits(
        std::string& workingText,
        const std::vector<TextEditor::Change>& changes)
    {
        std::vector<lang::SourceEdit> edits;
        edits.reserve(changes.size());
        for (const TextEditor::Change& change : changes)
        {
            if (change.insert)
            {
                const BytePosition start = bytePositionForDocPos(workingText, change.start);
                workingText.insert(start.byteOffset, change.text);
                const BytePosition newEnd = bytePositionForDocPos(workingText, change.end);
                edits.push_back({ static_cast<uint32_t>(start.byteOffset), static_cast<uint32_t>(start.byteOffset),
                    static_cast<uint32_t>(newEnd.byteOffset), start.point, start.point, newEnd.point });
            }
            else
            {
                const BytePosition start = bytePositionForDocPos(workingText, change.start);
                const BytePosition oldEnd = bytePositionForDocPos(workingText, change.end);
                workingText.erase(start.byteOffset, oldEnd.byteOffset - start.byteOffset);
                edits.push_back({ static_cast<uint32_t>(start.byteOffset), static_cast<uint32_t>(oldEnd.byteOffset),
                    static_cast<uint32_t>(start.byteOffset), start.point, oldEnd.point, start.point });
            }
        }
        return edits;
    }
}
