#pragma once
#include "../AssetEditorWindow.h"

#include <Core/Asset/Asset.h>
#include <Engine/Input/InputMapping.h>

#include <string>
#include <vector>

namespace hyp::ed
{
    class InputMappingEditor final : public AssetEditorWindow
    {
    public:
        InputMappingEditor(Asset& asset, UndoStack& undoStack);

    protected:
        void onDraw() override;

    private:
        bool drawName(const char* label, HString& name);

        template <typename Entry, typename MakeBinding, typename DrawBinding>
        bool drawEntries(const char* title, std::vector<Entry>& entries, const char* defaultName,
            MakeBinding makeBinding, DrawBinding drawBinding);

    private:
        InputMapping* mMapping = nullptr;
        ImGuiID mNameEditId = 0;
        std::string mNameEditText;
    };
}
