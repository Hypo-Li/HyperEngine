#include "PropertyEditor.h"
#include "PropertyDrawer.h"
#include "PropertyValue.h"
#include "../AssetComboEd.h"
#include "../UndoStack.h"

#include <Core/Asset/Asset.h>
#include <Core/Asset/AssetManager.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector.h>
#include <Core/Reflection/Special/HypObjSoftRef.h>
#include <Core/Reflection/Special/StdArray.h>
#include <Engine/Context.h>
#include <Engine/Framework/Component.h>
#include <Engine/Framework/Entity.h>
#include <Engine/Framework/Scene.h>
#include <Engine/Input/InputSystem.h>

#include <HypImGui/IconsMaterialSymbols.h>
#include <HypImGui/ImGuiColorWidgets.h>
#include <HypImGui/ImGuiDragCapture.h>
#include <HypImGui/ImGuiEnumWidgets.h>
#include <HypImGui/ImGuiObjectRefCombo.h>
#include <HypImGui/ImGuiPropertyWidgets.h>
#include <HypImGui/ImGuiWidgets.h>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cassert>
#include <cfloat>
#include <cstdio>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace hyp::ed
{
    namespace
    {
        constexpr float kDefaultFloatSpeed = 0.01f;

        bool drawTypeValue(DrawContext& context, const Property& property, Type* type, void* value);

        struct ResolvedRange
        {
            bool bounded = false;
            float min = 0.0f;
            float max = 0.0f;
            float speed = 0.0f;
        };

        ResolvedRange resolveRange(const attr::Range* range)
        {
            ResolvedRange resolved;
            if (!range)
                return resolved;

            resolved.bounded = true;
            resolved.min = range->min;
            resolved.max = range->max;
            resolved.speed = range->speed;
            return resolved;
        }

        template <typename T>
        bool dragScalar(void* value, ImGuiDataType dataType, int components, const ResolvedRange& range, const char* format)
        {
            const float speed = range.speed > 0.0f ? range.speed : kDefaultFloatSpeed;

            T minValue{};
            T maxValue{};
            const T* minPtr = nullptr;
            const T* maxPtr = nullptr;
            ImGuiSliderFlags flags = ImGuiSliderFlags_None;
            if (range.bounded)
            {
                minValue = static_cast<T>(range.min);
                maxValue = static_cast<T>(range.max);
                minPtr = &minValue;
                maxPtr = &maxValue;
                flags = ImGuiSliderFlags_AlwaysClamp;
            }

            // ImGui 把 min >= max 当作不限范围, 区间退化成一个点时只能禁用控件
            ImGui::BeginDisabled(range.bounded && range.min >= range.max);
            const bool changed = components == 1
                ? ImGui::DragScalar("##v", dataType, value, speed, minPtr, maxPtr, format, flags)
                : ImGui::DragScalarN("##v", dataType, value, components, speed, minPtr, maxPtr, format, flags);
            CaptureCursorDuringDrag(Context::get().getInputSystem().getWindow());
            ImGui::EndDisabled();
            return changed;
        }

        template <typename T>
        bool inputInteger(void* value, ImGuiDataType dataType, int components, const ResolvedRange& range, const char* format)
        {
            constexpr T step = 1;
            constexpr T stepFast = 10;

            ImGui::BeginDisabled(range.bounded && range.min >= range.max);
            const bool changed = components == 1
                ? ImGui::InputScalar("##v", dataType, value, &step, &stepFast, format)
                : ImGui::InputScalarN("##v", dataType, value, components, nullptr, nullptr, format);
            ImGui::EndDisabled();

            if (changed && range.bounded)
            {
                const T minValue = static_cast<T>(range.min);
                const T maxValue = static_cast<T>(range.max);
                T* data = static_cast<T*>(value);
                for (int i = 0; i < components; ++i)
                    data[i] = std::clamp(data[i], minValue, maxValue);
            }
            return changed;
        }

        bool drawScalarWidget(void* value, ImGuiDataType dataType, int components, const ResolvedRange& range, const char* format)
        {
            switch (dataType)
            {
            case ImGuiDataType_S8:     return inputInteger<int8_t>(value, dataType, components, range, format);
            case ImGuiDataType_U8:     return inputInteger<uint8_t>(value, dataType, components, range, format);
            case ImGuiDataType_S16:    return inputInteger<int16_t>(value, dataType, components, range, format);
            case ImGuiDataType_U16:    return inputInteger<uint16_t>(value, dataType, components, range, format);
            case ImGuiDataType_S32:    return inputInteger<int32_t>(value, dataType, components, range, format);
            case ImGuiDataType_U32:    return inputInteger<uint32_t>(value, dataType, components, range, format);
            case ImGuiDataType_S64:    return inputInteger<int64_t>(value, dataType, components, range, format);
            case ImGuiDataType_U64:    return inputInteger<uint64_t>(value, dataType, components, range, format);
            case ImGuiDataType_Float:  return dragScalar<float>(value, dataType, components, range, format ? format : "%.3f");
            case ImGuiDataType_Double: return dragScalar<double>(value, dataType, components, range, format ? format : "%.3f");
            default:                   return false;
            }
        }

        struct ScalarInfo
        {
            Type* type;
            ImGuiDataType dataType;
            int components;
        };

        const std::vector<ScalarInfo>& scalarInfos()
        {
            static const std::vector<ScalarInfo> infos = {
                { Reflection::getType<int8_t>(),   ImGuiDataType_S8, 1 },
                { Reflection::getType<uint8_t>(),  ImGuiDataType_U8, 1 },
                { Reflection::getType<int16_t>(),  ImGuiDataType_S16, 1 },
                { Reflection::getType<uint16_t>(), ImGuiDataType_U16, 1 },
                { Reflection::getType<int32_t>(),  ImGuiDataType_S32, 1 },
                { Reflection::getType<uint32_t>(), ImGuiDataType_U32, 1 },
                { Reflection::getType<int64_t>(),  ImGuiDataType_S64, 1 },
                { Reflection::getType<uint64_t>(), ImGuiDataType_U64, 1 },
                { Reflection::getType<float>(),    ImGuiDataType_Float, 1 },
                { Reflection::getType<double>(),   ImGuiDataType_Double, 1 },

                { Reflection::getType<float2>(),  ImGuiDataType_Float, 2 },
                { Reflection::getType<float3>(),  ImGuiDataType_Float, 3 },
                { Reflection::getType<float4>(),  ImGuiDataType_Float, 4 },
                { Reflection::getType<double2>(), ImGuiDataType_Double, 2 },
                { Reflection::getType<double3>(), ImGuiDataType_Double, 3 },
                { Reflection::getType<double4>(), ImGuiDataType_Double, 4 },
                { Reflection::getType<int2>(),    ImGuiDataType_S32, 2 },
                { Reflection::getType<int3>(),    ImGuiDataType_S32, 3 },
                { Reflection::getType<int4>(),    ImGuiDataType_S32, 4 },
                { Reflection::getType<uint2>(),   ImGuiDataType_U32, 2 },
                { Reflection::getType<uint3>(),   ImGuiDataType_U32, 3 },
                { Reflection::getType<uint4>(),   ImGuiDataType_U32, 4 },

                // 四元数在内存里按 w, x, y, z 排列(见 Quaternion.h 的 GLM_FORCE_QUAT_DATA_WXYZ), 和反射的属性顺序一致
                { Reflection::getType<Quaternion>(), ImGuiDataType_Float, 4 },
            };
            return infos;
        }

        bool drawScalar(const Property& property, Type* type, void* value, bool& handled)
        {
            for (const ScalarInfo& info : scalarInfos())
            {
                if (info.type != type)
                    continue;

                handled = true;
                if (property.hasAttribute<attr::LinearColor>() && info.dataType == ImGuiDataType_Float)
                {
                    if (info.components == 3)
                        return LinearColorEdit3("##v", static_cast<float*>(value));
                    if (info.components == 4)
                        return LinearColorEdit4("##v", static_cast<float*>(value));
                }
                const attr::Format* format = property.findAttribute<attr::Format>();
                return drawScalarWidget(value, info.dataType, info.components, resolveRange(property.findAttribute<attr::Range>()), format ? format->text.c_str() : nullptr);
            }
            handled = false;
            return false;
        }

        bool drawText(std::string& text)
        {
            return ImGui::InputText("##v", &text);
        }

        bool drawObjectReference(DrawContext& context, const Property& property, Type* type, void* value)
        {
            Object* current = *static_cast<Object* const*>(value);

            if (!property.hasAttribute<attr::AssetPicker>())
            {
                ImGui::TextDisabled("%s", current ? current->getClass()->getDisplayName().toCString() : "None");
                return false;
            }

            AssetManager& assetManager = Context::get().getAssetManager();
            Guid guid = current ? current->getGuid() : Guid();
            const Guid guidBefore = guid;
            if (!AssetComboEd("##v", assetManager, static_cast<Class*>(type), true, guid,
                    context.assetBrowser, context.thumbnailProvider) || guid == guidBefore)
                return false;

            Asset* asset = guid.isValid() ? assetManager.getAsset(guid) : nullptr;
            context.pickedObject = asset ? asset->getOrLoadRootObject<Object>() : nullptr;
            context.objectPicked = true;
            context.discrete = true;
            return true;
        }

        bool drawBuiltin(DrawContext& context, const Property& property, Type* type, void* value)
        {
            bool handled = false;
            bool changed = drawScalar(property, type, value, handled);
            if (handled)
                return changed;

            switch (type->getKind())
            {
            case Type::Kind::Fundamental:
                if (type == Reflection::getType<bool>())
                    return ImGui::Checkbox("##v", static_cast<bool*>(value));
                break;
            case Type::Kind::Enumeration:
            {
                context.discrete = true;
                auto* enumeration = static_cast<Enumeration*>(type);
                return enumeration->isBitMask()
                    ? EnumFlagsCombo("##v", enumeration, value)
                    : EnumCombo("##v", enumeration, value);
            }
            case Type::Kind::Structure:
                break;
            case Type::Kind::Class:
                return drawObjectReference(context, property, type, value);
            case Type::Kind::Special:
            {
                switch (static_cast<Special*>(type)->getCase())
                {
                case Special::Case::StdString:
                    return drawText(*static_cast<std::string*>(value));
                case Special::Case::HypHString:
                {
                    HString& hstring = *static_cast<HString*>(value);
                    std::string text(hstring.toStringView());
                    if (!drawText(text))
                        return false;
                    hstring = HString(text);
                    return true;
                }
                case Special::Case::HypObjSoftRef:
                    return drawComponentSoftRef(context, *static_cast<HypObjSoftRef*>(type), value, true);
                default:
                    break;
                }
                break;
            }
            }

            ImGui::TextDisabled("(unsupported: %s)", type->getName().toCString());
            return false;
        }

        bool drawTypeValue(DrawContext& context, const Property& property, Type* type, void* value)
        {
            if (const PropertyDrawFn* drawer = PropertyDrawerRegistry::get().findTypeDrawer(type))
                return (*drawer)(context, value);
            return drawBuiltin(context, property, type, value);
        }

        bool isShown(const PropertyEditContext& context, const Property& property)
        {
            const attr::ShowIf* showIf = property.findAttribute<attr::ShowIf>();
            return !showIf || showIf->condition(context.object);
        }

        bool isEditable(const PropertyEditContext& context, const Property& property)
        {
            if (property.hasAttribute<attr::ReadOnly>())
                return false;

            const attr::EnableIf* enableIf = property.findAttribute<attr::EnableIf>();
            return !enableIf || enableIf->condition(context.object);
        }

        struct LayoutEntry
        {
            Class* declaringClass;
            Property* property;
        };

        struct LayoutUnit
        {
            const HString* category;
            std::vector<LayoutEntry> entries;
            bool hasShowIf = false;
        };

        using Layout = std::vector<LayoutUnit>;

        int getDisplayPriority(const Property& property)
        {
            const attr::DisplayPriority* priority = property.findAttribute<attr::DisplayPriority>();
            return priority ? priority->value : 0;
        }

        Layout buildLayout(std::vector<LayoutEntry> entries)
        {
            std::erase_if(entries, [](const LayoutEntry& entry) { return entry.property->hasAttribute<attr::Hidden>(); });
            std::stable_sort(entries.begin(), entries.end(), [](const LayoutEntry& a, const LayoutEntry& b)
            {
                return getDisplayPriority(*a.property) < getDisplayPriority(*b.property);
            });

            Layout layout;
            std::unordered_map<HString, size_t> groupIndices;
            for (const LayoutEntry& entry : entries)
            {
                const attr::Category* category = entry.property->findAttribute<attr::Category>();
                if (!category)
                {
                    layout.push_back({ nullptr, { entry } });
                    continue;
                }

                auto [it, inserted] = groupIndices.try_emplace(category->name, layout.size());
                if (inserted)
                    layout.push_back({ &category->name, {} });
                layout[it->second].entries.push_back(entry);
                layout[it->second].hasShowIf |= entry.property->hasAttribute<attr::ShowIf>();
            }
            return layout;
        }

        std::unordered_map<const Type*, Layout>& layoutCache()
        {
            static std::unordered_map<const Type*, Layout> cache;
            return cache;
        }

        const Layout& getClassLayout(Class* clazz, const Class* stopBefore)
        {
            auto& cache = layoutCache();
            if (auto it = cache.find(clazz); it != cache.end())
                return it->second;

            std::vector<Class*> chain;
            for (Class* current = clazz; current && current != stopBefore; current = current->getBaseClass())
                chain.push_back(current);

            std::vector<LayoutEntry> entries;
            for (auto it = chain.rbegin(); it != chain.rend(); ++it)
            {
                for (Property* property : (*it)->getProperties())
                    entries.push_back({ *it, property });
            }
            return cache.emplace(clazz, buildLayout(std::move(entries))).first->second;
        }

        const Layout& getStructLayout(Structure* structure)
        {
            auto& cache = layoutCache();
            if (auto it = cache.find(structure); it != cache.end())
                return it->second;

            std::vector<LayoutEntry> entries;
            for (Property* property : structure->getProperties())
                entries.push_back({ nullptr, property });
            return cache.emplace(structure, buildLayout(std::move(entries))).first->second;
        }

        const LayoutEntry& asLayoutEntry(const LayoutEntry& entry)
        {
            return entry;
        }

        const LayoutEntry& asLayoutEntry(const LayoutEntry* entry)
        {
            return *entry;
        }

        template <typename DrawEntry>
        int drawLayout(const PropertyEditContext& context, const Layout& layout, DrawEntry&& drawEntry)
        {
            int drawn = 0;
            for (const LayoutUnit& unit : layout)
            {
                if (!unit.category)
                {
                    const LayoutEntry& entry = unit.entries.front();
                    if (isShown(context, *entry.property))
                    {
                        drawEntry(entry);
                        ++drawn;
                    }
                    continue;
                }

                const auto drawGroup = [&](const auto& entries)
                {
                    ImGui::PushID(unit.category->toCString());
                    if (BeginPropertyGroupRow(unit.category->toCString()))
                    {
                        for (const auto& entry : entries)
                            drawEntry(asLayoutEntry(entry));
                        EndPropertyGroupRow();
                    }
                    ImGui::PopID();
                    drawn += static_cast<int>(entries.size());
                };

                if (!unit.hasShowIf)
                {
                    drawGroup(unit.entries);
                    continue;
                }

                std::vector<const LayoutEntry*> shown;
                shown.reserve(unit.entries.size());
                for (const LayoutEntry& entry : unit.entries)
                {
                    if (isShown(context, *entry.property))
                        shown.push_back(&entry);
                }
                if (!shown.empty())
                    drawGroup(shown);
            }
            return drawn;
        }
    }

    namespace
    {
        std::vector<const Property*> collectEditedProperties(const Object& object, const Property& primary)
        {
            std::vector<const Property*> properties{ &primary };
            const attr::Affects* affects = primary.findAttribute<attr::Affects>();
            if (!affects)
                return properties;

            const void* instance = &object;
            for (const attr::Affects::Resolver& resolve : affects->resolvers)
            {
                const void* address = resolve(object);
                const Property* affected = nullptr;
                for (Class* clazz = object.getClass(); clazz && !affected; clazz = clazz->getBaseClass())
                {
                    for (Property* candidate : clazz->getProperties())
                    {
                        if (candidate->getValuePtr(instance) == address)
                        {
                            affected = candidate;
                            break;
                        }
                    }
                }
                assert(affected && "Affects member is not a registered property");
                if (affected)
                    properties.push_back(affected);
            }
            return properties;
        }

        const std::vector<const Property*>& getEditedProperties(const Object& object, const Property& primary)
        {
            static std::unordered_map<const Class*, std::unordered_map<const Property*, std::vector<const Property*>>> cache;
            auto& perClass = cache[object.getClass()];
            auto it = perClass.find(&primary);
            if (it == perClass.end())
                it = perClass.emplace(&primary, collectEditedProperties(object, primary)).first;
            return it->second;
        }

        struct UndoNames
        {
            std::string change;
            std::string reset;
        };

        const UndoNames& getUndoNames(std::string_view label)
        {
            static std::unordered_map<std::string, UndoNames> cache;
            const std::string key(label);
            auto it = cache.find(key);
            if (it == cache.end())
                it = cache.emplace(key, UndoNames{ "Change " + key, "Reset " + key }).first;
            return it->second;
        }

        PropertyValue& getWorkingValue(const Object& object, const Property& property, PropertyValue& transient)
        {
            if (property.getDeclaredType()->getKind() == Type::Kind::Class)
            {
                transient = PropertyValue::capture(property, &object);
                return transient;
            }

            static std::unordered_map<const Property*, PropertyValue> cache;
            auto it = cache.find(&property);
            if (it == cache.end())
                it = cache.emplace(&property, PropertyValue::capture(property, &object)).first;
            else
                it->second.refresh(&object);
            return it->second;
        }
    }

    namespace
    {
        struct EditSession
        {
            PropertyEditContext& context;
            Property& top;
            const std::vector<const Property*>& editedProperties;
            PropertyValue& working;
            const Object* defaultObject;
            PropertyValueSet before;
            bool beforeCaptured = false;

            void ensureBefore()
            {
                if (beforeCaptured)
                    return;

                before = PropertyValueSet::capture(editedProperties, &context.object);
                beforeCaptured = true;
            }

            void commit()
            {
                working.refreshIdentity();
                working.apply(top, &context.object);
            }
        };

        void pushDelta(const PropertyEditContext& context, std::string_view name,
            const PropertyValueSet& before, const PropertyValueSet& after,
            std::span<const Property* const> properties)
        {
            auto delta = std::make_shared<const PropertyDelta>(PropertyDelta::between(before, after));
            if (delta->empty())
                return;

            std::vector<std::pair<HString, bool>> overrides;
            if (context.isOverridden && context.setOverridden)
            {
                const auto oldValues = before.values();
                const auto newValues = after.values();
                const size_t count = std::min({ properties.size(), oldValues.size(), newValues.size() });
                for (size_t i = 0; i < count; ++i)
                {
                    if (oldValues[i] == newValues[i])
                        continue;
                    HString propertyName = properties[i]->getName();
                    overrides.emplace_back(propertyName, context.isOverridden(propertyName));
                    context.setOverridden(propertyName, true);
                }
            }
            auto applyDelta = [resolve = context.resolveObject, delta,
                setOverridden = context.setOverridden, overrides](bool forward)
            {
                if (Object* target = resolve())
                {
                    delta->apply(target, forward);
                    if (setOverridden)
                        for (const auto& [propertyName, wasOverridden] : overrides)
                            setOverridden(propertyName, forward ? true : wasOverridden);
                }
            };
            context.undoStack.push(name, [applyDelta]() { applyDelta(false); }, [applyDelta]() { applyDelta(true); });
        }

        // UndoStack::trackGesture 会把前后两份完整快照都留在栈里, 而这里要等手势结束才能算出只含变化部分的差异
        void trackGesture(EditSession& session, std::string_view name, const PropertyValueSet& after, bool activated, bool deactivated)
        {
            static std::unordered_map<ImGuiID, PropertyValueSet> gestureBefores;

            const ImGuiID id = ImGui::GetItemID();
            if (activated)
                gestureBefores[id] = session.before;

            if (!deactivated)
                return;

            auto it = gestureBefores.find(id);
            if (it == gestureBefores.end())
                return;

            PropertyValueSet before = std::move(it->second);
            gestureBefores.erase(it);
            pushDelta(session.context, name, before, after, session.editedProperties);
        }

        bool isScalarType(Type* type)
        {
            for (const ScalarInfo& info : scalarInfos())
            {
                if (info.type == type)
                    return true;
            }
            return false;
        }

        bool isExpandable(Type* type)
        {
            return type->getKind() == Type::Kind::Structure
                && !isScalarType(type)
                && !PropertyDrawerRegistry::get().findTypeDrawer(type);
        }

        void applyEdit(EditSession& session, const Property& rowProperty, DrawContext& drawContext, bool changed, bool editable, bool activated, bool deactivated, std::string_view undoLabel, void* owner = nullptr)
        {
            const bool applying = changed && editable;
            const bool recordingDiscrete = applying && drawContext.discrete;
            const bool trackingGesture = !drawContext.discrete && (activated || deactivated);

            // 写回之前真实对象仍是控件调用之前的值。
            if (recordingDiscrete || trackingGesture)
                session.ensureBefore();

            if (applying)
            {
                if (drawContext.objectPicked)
                {
                    Object* picked = drawContext.pickedObject;
                    if (owner && &rowProperty != &session.top)
                    {
                        rowProperty.setRawValue(owner, &picked);
                        session.commit();
                    }
                    else
                    {
                        rowProperty.setValue(&session.context.object, &picked);
                    }
                }
                else
                {
                    session.commit();
                }
            }

            // 没有改动的帧(如拖拽结束帧), 当前值就是 before。
            PropertyValueSet appliedAfter;
            const PropertyValueSet* after = &session.before;
            if (applying && (recordingDiscrete || trackingGesture))
            {
                // setter 可能改动了值, 以对象里实际存下的为准。
                appliedAfter = PropertyValueSet::capture(session.editedProperties, &session.context.object);
                after = &appliedAfter;
            }

            if (!editable)
                return;

            if (recordingDiscrete)
                pushDelta(session.context, getUndoNames(undoLabel).change, session.before, *after, session.editedProperties);
            else if (trackingGesture)
                trackGesture(session, getUndoNames(undoLabel).change, *after, activated, deactivated);
        }

        void drawResetButton(EditSession& session, Property& rowProperty, const void* defaultOwner, void* owner)
        {
            if (!defaultOwner || rowProperty.compare(owner, defaultOwner))
                return;

            ImGui::TableSetColumnIndex(2);
            AlignVerticallyInRow(GetCurrentPropertyRowHeight(), ImGui::GetFrameHeight());
            if (!TextOnlyButton(ICON_MS_REPLY))
                return;

            PropertyValueSet beforeReset = PropertyValueSet::capture(session.editedProperties, &session.context.object);
            if (&rowProperty == &session.top)
            {
                PropertyValue defaultValue = PropertyValue::capture(rowProperty, session.defaultObject);
                if (!defaultValue.isValid())
                    return;

                defaultValue.apply(rowProperty, &session.context.object);
                session.working.refresh(&session.context.object);
            }
            else
            {
                rowProperty.setRawValue(owner, rowProperty.getValuePtr(defaultOwner));
                session.commit();
            }

            PropertyValueSet afterReset = PropertyValueSet::capture(session.editedProperties, &session.context.object);
            pushDelta(session.context, getUndoNames(rowProperty.getName().toStringView()).reset, beforeReset, afterReset, session.editedProperties);
        }

        void drawTooltipMarker(const attr::Tooltip& tooltip)
        {
            ImGui::TextDisabled("(?)");
            if (ImGui::BeginItemTooltip())
            {
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
                ImGui::TextUnformatted(tooltip.text.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
        }

        void drawOverrideMarker(PropertyEditContext& context, const Property& property)
        {
            if (!context.isOverridden || !context.isOverridden(property.getName()))
                return;
            ImGuiTable* table = ImGui::GetCurrentTable();
            if (!table)
                return;
            const float x = table->OuterRect.Min.x;
            const float y = table->RowPosY1;
            const float rowHeight = GetCurrentPropertyRowHeight();
            const ImVec2 clipMin(x, std::max(y, table->InnerClipRect.Min.y));
            const ImVec2 clipMax(x + 3.0f, std::min(y + rowHeight, table->InnerClipRect.Max.y));
            if (clipMax.y > clipMin.y)
            {
                ImDrawList* drawList = ImGui::GetWindowDrawList();
                drawList->PushClipRect(clipMin, clipMax, false);
                drawList->AddRectFilled(ImVec2(x, y), ImVec2(x + 3.0f, y + rowHeight), IM_COL32(102, 179, 255, 255));
                drawList->PopClipRect();
            }
            ImGui::PushID(&property);
            if ((context.revertOverride || context.applyOverride) &&
                ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(x, y),
                    ImVec2(table->OuterRect.Max.x, y + GetCurrentPropertyRowHeight()), false) &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Right))
                ImGui::OpenPopup("PrefabPropertyActions");
            if (ImGui::BeginPopup("PrefabPropertyActions"))
            {
                if (context.revertOverride && ImGui::MenuItem("Revert to Prefab"))
                {
                    auto action = context.revertOverride;
                    HString name = property.getName();
                    context.deferredAction = [action, name]()
                    {
                        if (!action(name))
                            LOG_WARN("Failed to revert Prefab property {}", name.toStringView());
                    };
                }
                if (context.applyOverride && ImGui::MenuItem("Apply to Prefab"))
                {
                    auto action = context.applyOverride;
                    HString name = property.getName();
                    context.deferredAction = [action, name]()
                    {
                        if (!action(name))
                            LOG_WARN("Failed to apply Prefab property {}", name.toStringView());
                    };
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }

        void drawLeafRow(EditSession& session, Property& rowProperty, Class* overrideClass, bool parentEditable, void* valuePtr, const void* defaultOwner, void* owner)
        {
            PropertyEditContext& context = session.context;

            const char* label = rowProperty.getName().toCString();
            Type* type = rowProperty.getDeclaredType();
            const bool drawable = valuePtr != nullptr;
            const bool assetPicker = type->getKind() == Type::Kind::Class && rowProperty.hasAttribute<attr::AssetPicker>();

            BeginPropertyRow(label, assetPicker ? 2.0f : 1.0f);
            if (&rowProperty == &session.top)
                drawOverrideMarker(context, session.top);
            ImGui::PushID(&rowProperty);

            const bool editable = parentEditable && drawable && isEditable(context, rowProperty);

            DrawContext drawContext{ context.object, rowProperty, context.assetBrowser, context.thumbnailProvider };
            bool changed = false;
            ImGui::BeginDisabled(!editable);
            ImGui::BeginGroup();
            if (drawable)
            {
                const PropertyDrawFn* drawer = overrideClass
                    ? PropertyDrawerRegistry::get().findPropertyDrawer(overrideClass, rowProperty.getName())
                    : nullptr;
                changed = drawer
                    ? (*drawer)(drawContext, valuePtr)
                    : drawTypeValue(drawContext, rowProperty, type, valuePtr);
            }
            else
            {
                ImGui::TextDisabled("(not editable)");
            }
            // group 让 drawer 内的多个子控件对 IsItemActivated() 等查询表现为一个 item。
            ImGui::EndGroup();
            const bool activated = editable && ImGui::IsItemActivated();
            const bool deactivated = editable && ImGui::IsItemDeactivatedAfterEdit();
            ImGui::EndDisabled();

            applyEdit(session, rowProperty, drawContext, changed, editable, activated, deactivated, rowProperty.getName().toStringView(), owner);

            // trackGesture() 查的是上一个 item, Reset 按钮必须画在它之后。
            if (editable)
                drawResetButton(session, rowProperty, defaultOwner, owner);

            if (const attr::Tooltip* tooltip = rowProperty.findAttribute<attr::Tooltip>())
            {
                ImGui::TableSetColumnIndex(0);
                ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset = 0.0f;
                AlignVerticallyInRow(GetCurrentPropertyRowHeight(), ImGui::GetTextLineHeight());
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::CalcTextSize(label).x + ImGui::GetStyle().ItemSpacing.x);
                drawTooltipMarker(*tooltip);
            }

            ImGui::PopID();
        }

        void drawStructRows(EditSession& session, Property& rowProperty, bool parentEditable, void* valuePtr, const void* defaultOwner, void* owner);

        void drawArrayRows(EditSession& session, Property& rowProperty, bool parentEditable, void* valuePtr, const void* defaultOwner, void* owner);

        bool isArrayType(Type* type)
        {
            return type->getKind() == Type::Kind::Special
                && static_cast<Special*>(type)->getCase() == Special::Case::StdArray
                && !PropertyDrawerRegistry::get().findTypeDrawer(type);
        }

        void drawStructMembers(EditSession& session, Structure* structure, bool editable, void* structPtr, const void* defaultStructPtr)
        {
            drawLayout(session.context, getStructLayout(structure), [&](const LayoutEntry& entry)
            {
                Property& member = *entry.property;
                void* memberPtr = structPtr ? member.getValuePtr(structPtr) : nullptr;
                const bool isValue = member.getDeclaredType()->getKind() != Type::Kind::Class;
                if (isValue && isExpandable(member.getDeclaredType()))
                    drawStructRows(session, member, editable, memberPtr, defaultStructPtr, structPtr);
                else if (isValue && isArrayType(member.getDeclaredType()))
                    drawArrayRows(session, member, editable, memberPtr, defaultStructPtr, structPtr);
                else
                    drawLeafRow(session, member, nullptr, editable, memberPtr, defaultStructPtr, structPtr);
            });
        }

        void drawElementRow(EditSession& session, Property& arrayProperty, Type* elementType, const char* label, bool editable, void* elementPtr)
        {
            PropertyEditContext& context = session.context;

            BeginPropertyRow(label);
            DrawContext drawContext{ context.object, arrayProperty, context.assetBrowser, context.thumbnailProvider };
            ImGui::BeginDisabled(!editable);
            ImGui::BeginGroup();
            const bool changed = drawTypeValue(drawContext, arrayProperty, elementType, elementPtr);
            ImGui::EndGroup();
            const bool activated = editable && ImGui::IsItemActivated();
            const bool deactivated = editable && ImGui::IsItemDeactivatedAfterEdit();
            ImGui::EndDisabled();

            applyEdit(session, arrayProperty, drawContext, changed, editable, activated, deactivated, arrayProperty.getName().toStringView());
        }

        void drawArrayRows(EditSession& session, Property& rowProperty, bool parentEditable, void* valuePtr, const void* defaultOwner, void* owner)
        {
            PropertyEditContext& context = session.context;

            auto* array = static_cast<StdArray*>(rowProperty.getDeclaredType());
            Type* elementType = array->getElementType();
            const bool editable = parentEditable && valuePtr && isEditable(context, rowProperty);
            const attr::ElementLabel* elementLabel = rowProperty.findAttribute<attr::ElementLabel>();
            const void* defaultArray = defaultOwner ? rowProperty.getValuePtr(defaultOwner) : nullptr;

            ImGui::PushID(&rowProperty);
            const bool open = BeginPropertyGroupRow(rowProperty.getName().toCString());
            if (&rowProperty == &session.top)
                drawOverrideMarker(context, session.top);
            if (const attr::Tooltip* tooltip = rowProperty.findAttribute<attr::Tooltip>())
            {
                ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x);
                drawTooltipMarker(*tooltip);
            }
            if (open)
            {
                if (editable)
                    drawResetButton(session, rowProperty, defaultOwner, owner);

                for (size_t i = 0; valuePtr && i < array->getElementCount(); ++i)
                {
                    void* elementPtr = array->getElementPtr(valuePtr, i);
                    const void* defaultElement = defaultArray ? array->getElementPtr(defaultArray, i) : nullptr;
                    const std::string label = elementLabel ? elementLabel->label(i) : std::to_string(i);

                    ImGui::PushID(static_cast<int>(i));
                    if (isExpandable(elementType))
                    {
                        if (BeginPropertyGroupRow(label.c_str()))
                        {
                            drawStructMembers(session, static_cast<Structure*>(elementType), editable, elementPtr, defaultElement);
                            EndPropertyGroupRow();
                        }
                    }
                    else
                    {
                        drawElementRow(session, rowProperty, elementType, label.c_str(), editable, elementPtr);
                    }
                    ImGui::PopID();
                }

                EndPropertyGroupRow();
            }
            else if (editable)
            {
                drawResetButton(session, rowProperty, defaultOwner, owner);
            }
            ImGui::PopID();
        }

        void drawStructRows(EditSession& session, Property& rowProperty, bool parentEditable, void* valuePtr, const void* defaultOwner, void* owner)
        {
            PropertyEditContext& context = session.context;

            auto* structure = static_cast<Structure*>(rowProperty.getDeclaredType());
            const bool editable = parentEditable && valuePtr && isEditable(context, rowProperty);

            ImGui::PushID(&rowProperty);
            const bool open = BeginPropertyGroupRow(rowProperty.getName().toCString());
            if (&rowProperty == &session.top)
                drawOverrideMarker(context, session.top);
            if (const attr::Tooltip* tooltip = rowProperty.findAttribute<attr::Tooltip>())
            {
                ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x);
                drawTooltipMarker(*tooltip);
            }
            if (open)
            {
                if (editable)
                    drawResetButton(session, rowProperty, defaultOwner, owner);

                const void* defaultStructPtr = defaultOwner ? rowProperty.getValuePtr(defaultOwner) : nullptr;
                drawStructMembers(session, structure, editable, valuePtr, defaultStructPtr);

                EndPropertyGroupRow();
            }
            else if (editable)
            {
                drawResetButton(session, rowProperty, defaultOwner, owner);
            }
            ImGui::PopID();
        }

        struct GroupHost : IGroupRowHost
        {
            EditSession& session;
            PropertyValue& draft;
            bool editable;

            GroupHost(EditSession& session, PropertyValue& draft) :
                session(session), draft(draft), editable(isEditable(session.context, session.top))
            {
            }

            const void* current() override
            {
                return draft.isValid() ? draft.data() : session.top.getValuePtr(static_cast<const void*>(&session.context.object));
            }

            void* edit() override
            {
                if (!draft.isValid())
                    draft = PropertyValue::capture(session.top, &session.context.object);
                return draft.data();
            }

            void row(const RowSpec& spec, const std::function<bool()>& widget, const std::function<void()>& onReset) override
            {
                PropertyEditContext& context = session.context;
                BeginPropertyRow(spec.label, spec.rowMultiplier);
                ImGui::PushID(spec.label);

                DrawContext drawContext{ context.object, session.top, context.assetBrowser, context.thumbnailProvider };
                drawContext.discrete = spec.discrete;

                ImGui::BeginDisabled(!editable);
                ImGui::BeginGroup();
                const bool changed = widget();
                ImGui::EndGroup();
                const bool activated = editable && ImGui::IsItemActivated();
                const bool deactivated = editable && ImGui::IsItemDeactivatedAfterEdit();
                ImGui::EndDisabled();

                applyEdit(session, session.top, drawContext, changed, editable, activated, deactivated, spec.label);

                if (editable && spec.resettable && onReset)
                    drawReset(spec.label, onReset);

                ImGui::PopID();
            }

            void drawReset(std::string_view label, const std::function<void()>& onReset)
            {
                ImGui::TableSetColumnIndex(2);
                AlignVerticallyInRow(GetCurrentPropertyRowHeight(), ImGui::GetFrameHeight());
                if (!TextOnlyButton(ICON_MS_REPLY))
                    return;

                PropertyValueSet beforeReset = PropertyValueSet::capture(session.editedProperties, &session.context.object);
                onReset();
                session.commit();
                PropertyValueSet afterReset = PropertyValueSet::capture(session.editedProperties, &session.context.object);
                pushDelta(session.context, getUndoNames(label).reset, beforeReset, afterReset, session.editedProperties);
            }
        };

        void drawProperty(PropertyEditContext& context, Class* declaringClass, Property& property)
        {
            const std::vector<const Property*>& editedProperties = getEditedProperties(context.object, property);

            if (const GroupDrawFn* groupDrawer = PropertyDrawerRegistry::get().findGroupDrawer(declaringClass, property.getName()))
            {
                PropertyValue draft;
                EditSession groupSession{ context, property, editedProperties, draft, context.object.getClass()->getDefaultObject() };
                GroupHost host(groupSession, draft);
                GroupDrawContext groupContext{ context.object, property, context.assetBrowser, context.thumbnailProvider, host };

                ImGui::PushID(&property);
                const bool open = BeginPropertyGroupRow(property.getName().toCString());
                drawOverrideMarker(context, property);
                if (open)
                {
                    (*groupDrawer)(groupContext);
                    EndPropertyGroupRow();
                }
                ImGui::PopID();
                return;
            }

            const bool pointerSlot = property.getDeclaredType()->getKind() == Type::Kind::Class
                && !PropertyDrawerRegistry::get().findPropertyDrawer(declaringClass, property.getName());
            PropertyValue transientWorking;
            PropertyValue& working = pointerSlot ? transientWorking : getWorkingValue(context.object, property, transientWorking);

            Object* slot = nullptr;
            void* valuePtr = working.data();
            if (pointerSlot)
            {
                slot = *static_cast<Object* const*>(property.getValuePtr(static_cast<const void*>(&context.object)));
                valuePtr = &slot;
            }

            const Object* defaultObject = context.object.getClass()->getDefaultObject();

            EditSession session{ context, property, editedProperties, working, defaultObject };
            const bool overridden = PropertyDrawerRegistry::get().findPropertyDrawer(declaringClass, property.getName()) != nullptr;
            if (!overridden && isExpandable(property.getDeclaredType()))
                drawStructRows(session, property, true, valuePtr, defaultObject, &context.object);
            else if (!overridden && property.getDeclaredType()->getKind() != Type::Kind::Class && isArrayType(property.getDeclaredType()))
                drawArrayRows(session, property, true, valuePtr, defaultObject, &context.object);
            else
                drawLeafRow(session, property, declaringClass, true, valuePtr, defaultObject, &context.object);
        }
    }

    namespace
    {
        bool isClassOrDerived(const Class* clazz, const Class* base)
        {
            return clazz == base || clazz->isDerivedFrom(base);
        }

        std::string makeComponentLabel(Component& component)
        {
            return std::string(component.getEntity()->getName().toStringView()) + " (" + component.getClass()->getName().toCString() + ")";
        }
    }

    bool drawComponentSoftRef(DrawContext& context, const HypObjSoftRef& softRef, void* value, bool allowNone)
    {
        Class* declaredClass = softRef.getDeclaredClass();
        if (!isClassOrDerived(declaredClass, Component::staticClass()) || !isClassOrDerived(context.object.getClass(), Component::staticClass()))
        {
            ImGui::TextDisabled("(unsupported: %s)", softRef.getName().toCString());
            return false;
        }

        Scene* scene = static_cast<Component&>(context.object).getScene();
        if (!scene)
        {
            ImGui::TextDisabled("(not in a scene)");
            return false;
        }

        Guid guid = softRef.getGuid(value);
        Class* clazz = softRef.getClass(value);

        std::string preview = "(None)";
        if (guid.isValid())
        {
            Component* current = scene->findComponent(guid);
            preview = current ? makeComponentLabel(*current) : "(Missing)";
        }

        const Guid guidBefore = guid;
        const bool picked = ObjectRefCombo("##v", preview.c_str(), allowNone,
            [&](std::vector<ObjectRefCandidate>& candidates)
            {
                for (Entity* entity : scene->getEntities())
                {
                    for (Component* component : entity->getAllComponents())
                    {
                        Class* componentClass = component->getClass();
                        if (isClassOrDerived(componentClass, declaredClass))
                            candidates.push_back({ makeComponentLabel(*component), component->getGuid(), componentClass });
                    }
                }
            },
            guid, clazz);
        if (!picked || guid == guidBefore)
            return false;

        softRef.set(value, guid, clazz);
        context.discrete = true;
        return true;
    }

    int drawObjectProperties(PropertyEditContext& context, const char* strId, const Class* stopBefore)
    {
        if (!BeginPropertyTable(strId, ImGuiTableFlags_BordersInnerH))
            return 0;

        const int drawn = drawLayout(context, getClassLayout(context.object.getClass(), stopBefore), [&](const LayoutEntry& entry)
        {
            drawProperty(context, entry.declaringClass, *entry.property);
        });

        EndPropertyTable();
        if (context.deferredAction)
        {
            auto action = std::move(context.deferredAction);
            action();
        }
        return drawn;
    }
}
