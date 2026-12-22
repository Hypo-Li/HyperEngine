#include "ImGuiObjectRefCombo.h"
#include "ImGuiFilterableCombo.h"

#include <imgui.h>

namespace hyp
{
    bool ObjectRefCombo(
        const char* strId,
        const char* previewLabel,
        bool allowNone,
        const std::function<void(std::vector<ObjectRefCandidate>&)>& collectCandidates,
        Guid& guid,
        Class*& clazz
    )
    {
        bool changed = false;
        if (!BeginFilterableCombo(strId, previewLabel))
            return false;

        const Guid current = guid;
        if (allowNone && FilterableComboItem("(None)", !current.isValid()))
        {
            guid = Guid();
            clazz = nullptr;
            changed = true;
        }

        std::vector<ObjectRefCandidate> candidates;
        collectCandidates(candidates);
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            const ObjectRefCandidate& candidate = candidates[i];
            ImGui::PushID(static_cast<int>(i));
            if (FilterableComboItem(candidate.label.c_str(), candidate.guid == current))
            {
                guid = candidate.guid;
                clazz = candidate.clazz;
                changed = true;
            }
            ImGui::PopID();
        }

        EndFilterableCombo();
        return changed;
    }
}
