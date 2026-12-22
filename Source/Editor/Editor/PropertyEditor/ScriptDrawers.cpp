#include "PropertyDrawer.h"

#include <Engine/Component/Script/ScriptExecutor.h>
#include <Engine/Context.h>
#include <Engine/Input/InputSystem.h>
#include <Engine/Script/Script.h>
#include <Engine/Script/ScriptFieldValue.h>

#include <HypImGui/ImGuiDragCapture.h>
#include <HypImGui/ImGuiFilterableCombo.h>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace hyp::ed
{
    namespace
    {
        using Overrides = std::vector<ScriptFieldOverride>;

        enum class FieldKind
        {
            Bool,
            Int,
            Float,
            Double,
            String,
            Float2,
            Float3,
            Float4,
            Double3,
            Enum,
        };

        constexpr float kDragSpeed = 0.01f;

        bool drawScriptTypeCombo(DrawContext& context, const Script* script, HString& value)
        {
            context.discrete = true;

            const auto isSelectable = [](const ScriptTypeInfo& type)
            {
                return type.kind == ScriptTypeKind::Entity_Script && !type.isAbstract;
            };

            std::string preview = value.empty() ? "(Auto)" : value.toCString();
            if (!value.empty())
            {
                const bool found = script && std::any_of(script->getTypes().begin(), script->getTypes().end(),
                    [&](const ScriptTypeInfo& type) { return isSelectable(type) && type.fullName == value; });
                if (!found)
                    preview += " (Missing)";
            }

            bool changed = false;
            if (BeginFilterableCombo("##v", preview.c_str()))
            {
                if (FilterableComboItem("(Auto)", value.empty()))
                {
                    value = HString();
                    changed = true;
                }
                if (script)
                {
                    for (const ScriptTypeInfo& type : script->getTypes())
                    {
                        if (isSelectable(type) && FilterableComboItem(type.fullName.toCString(), type.fullName == value))
                        {
                            value = type.fullName;
                            changed = true;
                        }
                    }
                }
                EndFilterableCombo();
            }
            return changed;
        }

        FieldKind kindOf(const ScriptFieldInfo& field)
        {
            const std::string_view name = field.typeName.toStringView();
            if (name == "bool") return FieldKind::Bool;
            if (name == "int") return FieldKind::Int;
            if (name == "float") return FieldKind::Float;
            if (name == "double") return FieldKind::Double;
            if (name == "string") return FieldKind::String;
            if (name == "float2") return FieldKind::Float2;
            if (name == "float3") return FieldKind::Float3;
            if (name == "float4") return FieldKind::Float4;
            if (name == "double3") return FieldKind::Double3;
            return FieldKind::Enum;
        }

        bool matchesKind(FieldKind kind, const ScriptFieldValue& value)
        {
            const ScriptFieldValue::Value& v = value.value;
            switch (kind)
            {
            case FieldKind::Bool: return std::holds_alternative<bool>(v);
            case FieldKind::Int: return std::holds_alternative<int32_t>(v);
            case FieldKind::Float: return std::holds_alternative<float>(v);
            case FieldKind::Double: return std::holds_alternative<double>(v);
            case FieldKind::String: return std::holds_alternative<std::string>(v);
            case FieldKind::Float2: return std::holds_alternative<float2>(v);
            case FieldKind::Float3: return std::holds_alternative<float3>(v);
            case FieldKind::Float4: return std::holds_alternative<float4>(v);
            case FieldKind::Double3: return std::holds_alternative<double3>(v);
            case FieldKind::Enum: return std::holds_alternative<ScriptEnumValue>(v);
            }
            return false;
        }

        template <typename T>
        ScriptFieldValue makeValue(T value)
        {
            ScriptFieldValue result;
            result.value.emplace<T>(std::move(value));
            return result;
        }

        ScriptFieldValue makeZero(FieldKind kind, const std::vector<HString>* enumMembers)
        {
            switch (kind)
            {
            case FieldKind::Bool: return makeValue(false);
            case FieldKind::Int: return makeValue(int32_t{ 0 });
            case FieldKind::Float: return makeValue(0.0f);
            case FieldKind::Double: return makeValue(0.0);
            case FieldKind::String: return makeValue(std::string());
            case FieldKind::Float2: return makeValue(float2(0.0f));
            case FieldKind::Float3: return makeValue(float3(0.0f));
            case FieldKind::Float4: return makeValue(float4(0.0f));
            case FieldKind::Double3: return makeValue(double3(0.0));
            case FieldKind::Enum:
                return makeValue(ScriptEnumValue{ enumMembers && !enumMembers->empty()
                    ? std::string(enumMembers->front().toStringView()) : std::string() });
            }
            return {};
        }

        template <typename T>
        bool parseNumber(const std::string& text, T& out)
        {
            const char* end = text.data() + text.size();
            const auto result = std::from_chars(text.data(), end, out);
            return result.ec == std::errc() && result.ptr == end;
        }

        std::optional<ScriptFieldValue> parseDefault(const ScriptFieldInfo& field, FieldKind kind)
        {
            const std::string& text = field.defaultValue;
            switch (kind)
            {
            case FieldKind::Bool:
                if (text == "true")
                    return makeValue(true);
                if (text == "false")
                    return makeValue(false);
                return std::nullopt;
            case FieldKind::Int:
            {
                int32_t value = 0;
                return parseNumber(text, value) ? std::optional(makeValue(value)) : std::nullopt;
            }
            case FieldKind::Float:
            {
                float value = 0.0f;
                return parseNumber(text, value) ? std::optional(makeValue(value)) : std::nullopt;
            }
            case FieldKind::Double:
            {
                double value = 0.0;
                return parseNumber(text, value) ? std::optional(makeValue(value)) : std::nullopt;
            }
            case FieldKind::String:
                return makeValue(text);
            case FieldKind::Float2:
            case FieldKind::Float3:
            case FieldKind::Float4:
            case FieldKind::Double3:
                return text == "0" ? std::optional(makeZero(kind, nullptr)) : std::nullopt;
            case FieldKind::Enum:
                return text.empty() ? std::nullopt : std::optional(makeValue(ScriptEnumValue{ text }));
            }
            return std::nullopt;
        }

        const std::vector<HString>* findEnumMembers(const Script* script, HString typeName)
        {
            if (!script)
                return nullptr;

            for (const ScriptTypeInfo& type : script->getTypes())
            {
                if (type.kind == ScriptTypeKind::Enumeration && type.fullName == typeName)
                    return &type.enumMembers;
            }
            return nullptr;
        }

        const ScriptFieldOverride* findEntry(const Overrides& entries, HString name)
        {
            const auto it = std::find_if(entries.begin(), entries.end(),
                [name](const ScriptFieldOverride& entry) { return entry.name == name; });
            return it == entries.end() ? nullptr : &*it;
        }

        void upsertEntry(Overrides& entries, HString name, ScriptFieldValue value)
        {
            const auto it = std::find_if(entries.begin(), entries.end(),
                [name](const ScriptFieldOverride& entry) { return entry.name == name; });
            if (it != entries.end())
                it->value = std::move(value);
            else
                entries.push_back({ name, std::move(value) });
        }

        void eraseEntry(Overrides& entries, HString name)
        {
            std::erase_if(entries, [name](const ScriptFieldOverride& entry) { return entry.name == name; });
        }

        bool dragValue(void* data, ImGuiDataType dataType, int components)
        {
            const bool changed = components == 1
                ? ImGui::DragScalar("##v", dataType, data, kDragSpeed, nullptr, nullptr, "%.3f")
                : ImGui::DragScalarN("##v", dataType, data, components, kDragSpeed, nullptr, nullptr, "%.3f");
            CaptureCursorDuringDrag(Context::get().getInputSystem().getWindow());
            return changed;
        }

        struct ValueDrawer
        {
            const std::vector<HString>* enumMembers;

            bool operator()(bool& value) const
            {
                return ImGui::Checkbox("##v", &value);
            }

            bool operator()(int32_t& value) const
            {
                constexpr int32_t step = 1;
                constexpr int32_t stepFast = 10;
                return ImGui::InputScalar("##v", ImGuiDataType_S32, &value, &step, &stepFast);
            }

            bool operator()(float& value) const
            {
                return dragValue(&value, ImGuiDataType_Float, 1);
            }

            bool operator()(double& value) const
            {
                return dragValue(&value, ImGuiDataType_Double, 1);
            }

            bool operator()(std::string& value) const
            {
                return ImGui::InputText("##v", &value);
            }

            bool operator()(float2& value) const
            {
                return dragValue(&value.x, ImGuiDataType_Float, 2);
            }

            bool operator()(float3& value) const
            {
                return dragValue(&value.x, ImGuiDataType_Float, 3);
            }

            bool operator()(float4& value) const
            {
                return dragValue(&value.x, ImGuiDataType_Float, 4);
            }

            bool operator()(double3& value) const
            {
                return dragValue(&value.x, ImGuiDataType_Double, 3);
            }

            bool operator()(ScriptEnumValue& value) const
            {
                if (!enumMembers)
                    return ImGui::InputText("##v", &value.memberName);

                bool changed = false;
                if (ImGui::BeginCombo("##v", value.memberName.c_str()))
                {
                    for (HString member : *enumMembers)
                    {
                        const bool selected = member.toStringView() == value.memberName;
                        if (ImGui::Selectable(member.toCString(), selected))
                        {
                            value.memberName = std::string(member.toStringView());
                            changed = true;
                        }
                        if (selected)
                            ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
                return changed;
            }
        };

        void drawStaleRow(GroupDrawContext& context, HString name, const char* text)
        {
            const std::string label(name.toStringView());
            context.row({ label.c_str(), 1.0f, true, true },
                [&]
                {
                    ImGui::TextDisabled("%s", text);
                    return false;
                },
                [&] { eraseEntry(context.edit<Overrides>(), name); });
        }

        void drawFieldRow(GroupDrawContext& context, const Script* script, const ScriptFieldInfo& field)
        {
            const FieldKind kind = kindOf(field);
            const std::vector<HString>* enumMembers = kind == FieldKind::Enum
                ? findEnumMembers(script, field.typeName) : nullptr;

            const ScriptFieldOverride* entry = findEntry(context.current<Overrides>(), field.name);
            if (entry && !matchesKind(kind, entry->value))
            {
                drawStaleRow(context, field.name, "(Type changed)");
                return;
            }

            const bool overridden = entry != nullptr;
            const std::optional<ScriptFieldValue> fallback = overridden ? std::nullopt : parseDefault(field, kind);
            const bool needsOverrideButton = !overridden && !fallback;
            const bool discrete = needsOverrideButton || kind == FieldKind::Bool
                || (kind == FieldKind::Enum && enumMembers);

            const std::string label(field.name.toStringView());
            context.row({ label.c_str(), 1.0f, discrete, overridden },
                [&]
                {
                    if (needsOverrideButton)
                    {
                        if (!ImGui::Button("Override"))
                            return false;
                        upsertEntry(context.edit<Overrides>(), field.name, makeZero(kind, enumMembers));
                        return true;
                    }

                    ScriptFieldValue shown = overridden ? entry->value : *fallback;
                    if (!std::visit(ValueDrawer{ enumMembers }, shown.value))
                        return false;

                    upsertEntry(context.edit<Overrides>(), field.name, std::move(shown));
                    return true;
                },
                [&] { eraseEntry(context.edit<Overrides>(), field.name); });
        }

        PropertyDrawerRegistrar<ScriptExecutor, HString> gExecutorTypeNameDrawer("Type Name",
            [](DrawContext& context, HString& value)
            {
                const auto& executor = static_cast<const ScriptExecutor&>(context.object);
                return drawScriptTypeCombo(context, executor.getScript(), value);
            });

        PropertyGroupDrawerRegistrar<ScriptExecutor> gFieldValuesDrawer("Field Values",
            [](GroupDrawContext& context)
            {
                const auto& executor = static_cast<const ScriptExecutor&>(context.object);
                const Script* script = executor.getScript();
                const std::vector<const ScriptFieldInfo*> fields = script
                    ? script->collectFields(executor.getResolvedTypeName())
                    : std::vector<const ScriptFieldInfo*>{};

                std::vector<HString> unmatched;
                for (const ScriptFieldOverride& entry : context.current<Overrides>())
                {
                    const bool declared = std::any_of(fields.begin(), fields.end(),
                        [&](const ScriptFieldInfo* field) { return field->name == entry.name; });
                    if (!declared)
                        unmatched.push_back(entry.name);
                }

                if (fields.empty() && unmatched.empty())
                {
                    ImGui::TextDisabled("No fields.");
                    return;
                }

                for (const ScriptFieldInfo* field : fields)
                    drawFieldRow(context, script, *field);
                for (HString name : unmatched)
                    drawStaleRow(context, name, "(Missing)");
            });
    }
}
