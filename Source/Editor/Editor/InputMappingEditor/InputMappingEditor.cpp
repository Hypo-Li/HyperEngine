#include "InputMappingEditor.h"
#include "InputMappingEditorTab.h"
#include "../AssetEditorRegistry.h"

#include <Core/Common/LogSystem.h>

#include <HypImGui/ImGuiEnumWidgets.h>
#include <imgui.h>
#include <imgui_stdlib.h>

#include <string>
#include <variant>
#include <vector>

namespace hyp::ed
{
    namespace
    {
        AssetEditorRegistrar<InputMapping, InputMappingEditorTab> gRegistrar;

        InputControl makeDefaultControl()
        {
            return KeyboardKey::Space;
        }

        template <typename E>
        bool drawEnumField(const char* label, E& value)
        {
            ImGui::PushID(label);
            ImGui::SetNextItemWidth(160.0f);
            const bool changed = EnumCombo("##Value", &value);
            ImGui::SameLine();
            ImGui::TextUnformatted(label);
            ImGui::PopID();
            return changed;
        }

        bool drawControl(const char* label, InputControl& control)
        {
            bool changed = false;
            ImGui::PushID(label);

            int kind = static_cast<int>(control.index());
            ImGui::SetNextItemWidth(130.0f);
            if (ImGui::Combo("##Kind", &kind, "Keyboard Key\0Mouse Button\0Mouse Axis\0Gamepad Button\0Gamepad Axis\0"))
            {
                switch (kind)
                {
                case 0: control = KeyboardKey::Space; break;
                case 1: control = MouseButton::Left; break;
                case 2: control = MouseAxis::Move_X; break;
                case 3: control = GamepadButton::A; break;
                default: control = GamepadAxis::Left_X; break;
                }
                changed = true;
            }

            ImGui::SameLine();
            ImGui::SetNextItemWidth(180.0f);
            std::visit([&changed](auto& value) { changed |= EnumCombo("##Value", &value); }, control);

            ImGui::SameLine();
            ImGui::TextUnformatted(label);
            ImGui::PopID();
            return changed;
        }

        bool drawAxisSource(const char* label, Axis1DSource& source)
        {
            bool changed = false;
            ImGui::PushID(label);

            int mode = std::holds_alternative<Axis1DComposite>(source) ? 1 : 0;
            ImGui::SetNextItemWidth(160.0f);
            if (ImGui::Combo(label, &mode, "Single\0Composite (+/-)\0"))
            {
                if (mode == 1)
                    source = Axis1DComposite{ makeDefaultControl(), makeDefaultControl() };
                else
                    source = makeDefaultControl();
                changed = true;
            }

            if (InputControl* control = std::get_if<InputControl>(&source))
            {
                changed |= drawControl("Input", *control);
            }
            else
            {
                Axis1DComposite& composite = std::get<Axis1DComposite>(source);
                changed |= drawControl("Positive", composite.positive);
                changed |= drawControl("Negative", composite.negative);
            }

            ImGui::PopID();
            return changed;
        }

        bool drawActionBinding(ActionBinding& binding)
        {
            bool changed = drawControl("Input", binding.input);

            ActionModifier& modifier = binding.modifier;
            changed |= drawEnumField("Trigger", modifier.triggerType);
            if (!PlayerInput::isButton(binding.input))
            {
                changed |= drawEnumField("Axis Direction", modifier.axisDirection);
                changed |= ImGui::DragFloat("Axis Threshold", &modifier.axisThreshold, 0.01f, 0.0f, 1.0f);
            }
            if (modifier.triggerType == TriggerType::Hold)
                changed |= ImGui::DragFloat("Hold Time", &modifier.holdTimeThreshold, 0.01f, 0.0f, 60.0f);
            return changed;
        }

        bool drawAxis1DBinding(Axis1DBinding& binding)
        {
            bool changed = drawAxisSource("Source", binding.source);

            Axis1DModifier& modifier = binding.modifier;
            changed |= ImGui::Checkbox("Invert", &modifier.invert);
            changed |= ImGui::DragFloat("Sensitivity", &modifier.sensitivity, 0.01f);
            changed |= ImGui::DragFloat("Deadzone", &modifier.deadzone, 0.005f, 0.0f, 1.0f);
            return changed;
        }

        bool drawAxis2DBinding(Axis2DBinding& binding)
        {
            bool changed = drawAxisSource("X Source", binding.source.x);
            changed |= drawAxisSource("Y Source", binding.source.y);

            Axis2DModifier& modifier = binding.modifier;
            changed |= ImGui::Checkbox("Invert X", &modifier.invertX);
            changed |= ImGui::Checkbox("Invert Y", &modifier.invertY);
            changed |= ImGui::Checkbox("Radial Clamp", &modifier.enableRadialClamp);
            changed |= ImGui::DragFloat2("Sensitivity", &modifier.sensitivity.x, 0.01f);
            changed |= ImGui::DragFloat("Deadzone", &modifier.deadzone, 0.005f, 0.0f, 1.0f);
            return changed;
        }
    }

    InputMappingEditor::InputMappingEditor(Asset& asset, UndoStack& undoStack) :
        AssetEditorWindow(asset, undoStack),
        mMapping(asset.getOrLoadRootObject<InputMapping>())
    {
    }

    bool InputMappingEditor::drawName(const char* label, HString& name)
    {
        const ImGuiID id = ImGui::GetID(label);
        std::string text = mNameEditId == id ? mNameEditText : std::string(name.toStringView());
        if (ImGui::InputText(label, &text))
        {
            mNameEditId = id;
            mNameEditText = std::move(text);
        }

        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            name = HString(mNameEditText);
            mNameEditId = 0;
            return true;
        }
        return false;
    }

    template <typename Entry, typename MakeBinding, typename DrawBinding>
    bool InputMappingEditor::drawEntries(const char* title, std::vector<Entry>& entries, const char* defaultName,
        MakeBinding makeBinding, DrawBinding drawBinding)
    {
        bool changed = false;
        ImGui::PushID(title);
        if (ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen))
        {
            int removeEntry = -1;
            for (size_t i = 0; i < entries.size(); ++i)
            {
                Entry& entry = entries[i];
                ImGui::PushID(static_cast<int>(i));

                const char* entryTitle = entry.name.empty() ? "<unnamed>" : entry.name.toCString();
                if (ImGui::TreeNodeEx("##Entry", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed, "%s", entryTitle))
                {
                    changed |= drawName("Name", entry.name);

                    int removeBinding = -1;
                    for (size_t b = 0; b < entry.bindings.size(); ++b)
                    {
                        ImGui::PushID(static_cast<int>(b));
                        ImGui::Separator();
                        changed |= drawBinding(entry.bindings[b]);
                        if (ImGui::SmallButton("Remove Binding"))
                            removeBinding = static_cast<int>(b);
                        ImGui::PopID();
                    }
                    if (removeBinding >= 0)
                    {
                        entry.bindings.erase(entry.bindings.begin() + removeBinding);
                        changed = true;
                    }

                    ImGui::Separator();
                    if (ImGui::Button("Add Binding"))
                    {
                        entry.bindings.push_back(makeBinding());
                        changed = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Remove Entry"))
                        removeEntry = static_cast<int>(i);

                    ImGui::TreePop();
                }
                ImGui::PopID();
            }

            if (removeEntry >= 0)
            {
                entries.erase(entries.begin() + removeEntry);
                changed = true;
            }

            if (ImGui::Button("Add Entry"))
            {
                Entry& entry = entries.emplace_back();
                entry.name = HString(defaultName);
                entry.bindings.push_back(makeBinding());
                changed = true;
            }
        }
        ImGui::PopID();
        return changed;
    }

    void InputMappingEditor::onDraw()
    {
        if (!mMapping)
        {
            ImGui::TextDisabled("Input mapping failed to load.");
            return;
        }

        ImGui::BeginDisabled(!getAsset().isDirty());
        if (ImGui::Button("Save") && !getAsset().save())
            LOG_ERROR("Failed to save Input Mapping asset '{}'.", getAsset().getPath());
        ImGui::EndDisabled();

        ImGui::SameLine();
        ImGui::TextDisabled("Bindings under the same name are combined; any one of them can trigger it.");

        bool changed = false;
        changed |= drawEntries("Actions", mMapping->getActions(), "NewAction",
            [] { return ActionBinding{ makeDefaultControl(), {} }; }, drawActionBinding);
        changed |= drawEntries("Axes 1D", mMapping->getAxes1D(), "NewAxis1D",
            [] { return Axis1DBinding{ makeDefaultControl(), {} }; }, drawAxis1DBinding);
        changed |= drawEntries("Axes 2D", mMapping->getAxes2D(), "NewAxis2D",
            [] { return Axis2DBinding{ Axis2DComposite{ makeDefaultControl(), makeDefaultControl() }, {} }; },
            drawAxis2DBinding);

        if (changed)
            getAsset().setDirty(true);
    }
}
