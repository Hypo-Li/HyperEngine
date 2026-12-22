#include "SplinePanel.h"
#include "../ComponentRef.h"
#include "../UndoStack.h"
#include "ComponentPanelRegistry.h"

#include <Core/Reflection/Class.h>
#include <Engine/Framework/Transform.h>

#include <HypImGui/ImGuiEnumWidgets.h>
#include <HypImGui/ImGuiPropertyWidgets.h>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <type_traits>

namespace hyp::ed
{
    namespace
    {
        ComponentPanelRegistrar<Spline, SplinePanel> gRegistrar;

        constexpr int32_t kNoSelection = -1;

        struct PointSnapshot
        {
            float3 position;
            Quaternion rotation;
            float3 scale;
            InterpCurveMode mode;
            float3 arriveTangent;
            float3 leaveTangent;
        };

        PointSnapshot capturePoint(const Spline& spline, int32_t index)
        {
            return {
                spline.getPointPosition(index),
                spline.getPointRotation(index),
                spline.getPointScale(index),
                spline.getPointMode(index),
                spline.getPointArriveTangent(index),
                spline.getPointLeaveTangent(index),
            };
        }

        bool hasEditableTangents(InterpCurveMode mode)
        {
            return mode == InterpCurveMode::Curve_User || mode == InterpCurveMode::Curve_Break;
        }

        void insertSnapshot(Spline& spline, int32_t index, const PointSnapshot& snapshot)
        {
            spline.insertPoint(index, snapshot.position);
            spline.setPointRotation(index, snapshot.rotation);
            spline.setPointScale(index, snapshot.scale);
            if (hasEditableTangents(snapshot.mode))
                spline.setPointTangents(index, snapshot.arriveTangent, snapshot.leaveTangent);
            spline.setPointMode(index, snapshot.mode);
        }

        float3 computeInsertPosition(const Spline& spline, int32_t insertIndex)
        {
            const int32_t count = spline.getPointCount();
            if (count == 0)
                return float3(0.0f);

            int32_t prev = insertIndex - 1;
            int32_t next = insertIndex;
            if (spline.isClosed())
            {
                prev = (prev + count) % count;
                next = next % count;
            }
            const bool hasPrev = prev >= 0 && prev < count;
            const bool hasNext = next >= 0 && next < count;

            if (hasPrev && hasNext)
                return (spline.getPointPosition(prev) + spline.getPointPosition(next)) * 0.5f;

            if (hasPrev)
            {
                const float3 step = count >= 2 ? spline.getPointPosition(prev) - spline.getPointPosition(prev - 1) : float3(0.0f, 1.0f, 0.0f);
                return spline.getPointPosition(prev) + step;
            }

            const float3 step = count >= 2 ? spline.getPointPosition(1) - spline.getPointPosition(0) : float3(0.0f, 1.0f, 0.0f);
            return spline.getPointPosition(0) - step;
        }

        int32_t clampSelection(int32_t selected, int32_t pointCount)
        {
            return selected >= 0 && selected < pointCount ? selected : kNoSelection;
        }

        template <typename T, typename Widget, typename Setter>
        void drawProperty(UndoStack& undoStack, const char* label, T current, std::type_identity_t<T> defaultValue, Widget widget, Setter setter)
        {
            BeginPropertyRow(label);
            T before = current;
            T value = current;
            bool changed = widget(value);
            undoStack.trackGesture(std::string("Change ") + label, before, value, setter);
            if (changed)
                setter(value);

            T beforeReset = value;
            if (DrawPropertyReset(label, value, defaultValue))
            {
                setter(value);
                undoStack.push(std::string("Reset ") + label,
                    [setter, beforeReset]() mutable { setter(beforeReset); },
                    [setter, value]() mutable { setter(value); });
            }
        }

        bool dragFloat3(const char* strId, float3& value, float speed)
        {
            return ImGui::DragFloat3(strId, &value.x, speed, 0.0f, 0.0f, "%.3f");
        }
    }

    SplinePanel::SplinePanel(Spline& spline) noexcept :
        IComponentPanel(spline),
        mSpline(spline)
    {
    }

    void SplinePanel::onDraw()
    {
        ComponentRef splineRef = ComponentRef::capture(mSpline);

        if (!BeginPropertyTable("SplineProperties", ImGuiTableFlags_BordersInnerH))
            return;

        drawSettings(splineRef);
        drawPoints(splineRef);

        EndPropertyTable();
    }

    void SplinePanel::drawSettings(const ComponentRef& splineRef)
    {
        const auto& defaults = *static_cast<const Spline*>(Spline::staticClass()->getDefaultObject());
        UndoStack& undoStack = getUndoStack();

        drawProperty(undoStack, "Closed", mSpline.isClosed(), defaults.isClosed(),
            [](bool& value) { return ImGui::Checkbox("##Closed", &value); },
            [ref = splineRef](bool v) { ref.resolveAs<Spline>()->setClosed(v); });

        drawProperty(undoStack, "Default Up Vector", mSpline.getDefaultUpVector(), defaults.getDefaultUpVector(),
            [](float3& value) { return dragFloat3("##DefaultUpVector", value, 0.01f); },
            [ref = splineRef](const float3& v) { ref.resolveAs<Spline>()->setDefaultUpVector(v); });

        drawProperty(undoStack, "Reparam Steps Per Segment", static_cast<int>(mSpline.getReparamStepsPerSegment()), static_cast<int>(defaults.getReparamStepsPerSegment()),
            [](int& value) { return ImGui::DragInt("##ReparamSteps", &value, 0.2f, 1, 64); },
            [ref = splineRef](int v) { ref.resolveAs<Spline>()->setReparamStepsPerSegment(v); });

        drawProperty(undoStack, "Bake Samples Per Segment", static_cast<int>(mSpline.getBakeSamplesPerSegment()), static_cast<int>(defaults.getBakeSamplesPerSegment()),
            [](int& value) { return ImGui::DragInt("##BakeSamples", &value, 0.2f, 2, 256); },
            [ref = splineRef](int v) { ref.resolveAs<Spline>()->setBakeSamplesPerSegment(v); });

        BeginPropertyRow("Length");
        ImGui::Text("%.3f", mSpline.getLength());
    }

    void SplinePanel::drawPoints(const ComponentRef& splineRef)
    {
        const int32_t count = mSpline.getPointCount();
        const int32_t selected = clampSelection(mSelectedIndex, count);

        enum class PendingAction { None, Select, Insert_Before, Insert_After, Remove };
        PendingAction pendingAction = PendingAction::None;
        int32_t pendingIndex = kNoSelection;

        char title[32];
        std::snprintf(title, sizeof(title), "Points (%d)", count);

        ImGui::PushID("Points");
        const bool open = BeginPropertyGroupRow(title);

        ImGui::TableSetColumnIndex(1);
        AlignVerticallyInRow(GetCurrentPropertyRowHeight(), ImGui::GetTextLineHeight());
        if (ImGui::SmallButton(ICON_MS_ADD " Add"))
        {
            pendingAction = PendingAction::Insert_Before;
            pendingIndex = count;
        }

        if (open)
        {
            if (count == 0)
            {
                BeginPropertyRow("");
                ImGui::TextDisabled("No points");
            }

            Enumeration* modeEnumeration = Reflection::getEnumeration<InterpCurveMode>();

            for (int32_t i = 0; i < count; ++i)
            {
                ImGui::PushID(i);

                char label[16];
                std::snprintf(label, sizeof(label), "%d", i);
                BeginPropertyRow(label);

                const float3& position = mSpline.getPointPosition(i);
                const char* modeName = modeEnumeration->getNameByValue(static_cast<uint64_t>(mSpline.getPointMode(i))).toCString();
                char summary[128];
                std::snprintf(summary, sizeof(summary), "%s  (%.2f, %.2f, %.2f)", modeName, position.x, position.y, position.z);

                ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
                const bool clicked = ImGui::Selectable(summary, i == selected, ImGuiSelectableFlags_None, ImVec2(0.0f, ImGui::GetFrameHeight()));
                ImGui::PopStyleVar();
                if (clicked)
                {
                    pendingAction = PendingAction::Select;
                    pendingIndex = i;
                }

                if (ImGui::BeginPopupContextItem("##PointMenu"))
                {
                    if (ImGui::MenuItem("Insert Before"))
                    {
                        pendingAction = PendingAction::Insert_Before;
                        pendingIndex = i;
                    }
                    if (ImGui::MenuItem("Insert After"))
                    {
                        pendingAction = PendingAction::Insert_After;
                        pendingIndex = i;
                    }
                    if (ImGui::MenuItem("Delete"))
                    {
                        pendingAction = PendingAction::Remove;
                        pendingIndex = i;
                    }
                    ImGui::EndPopup();
                }

                ImGui::TableSetColumnIndex(2);
                AlignVerticallyInRow(GetCurrentPropertyRowHeight(), ImGui::GetFrameHeight());
                if (TextOnlyButton(ICON_MS_CLOSE))
                {
                    pendingAction = PendingAction::Remove;
                    pendingIndex = i;
                }

                ImGui::PopID();

                if (i == selected)
                    drawPointDetails(splineRef, i);
            }

            EndPropertyGroupRow();
        }
        ImGui::PopID();

        switch (pendingAction)
        {
        case PendingAction::Select:
            mSelectedIndex = pendingIndex;
            break;
        case PendingAction::Insert_Before:
            insertPointWithUndo(splineRef, pendingIndex);
            break;
        case PendingAction::Insert_After:
            insertPointWithUndo(splineRef, pendingIndex + 1);
            break;
        case PendingAction::Remove:
            removePointWithUndo(splineRef, pendingIndex);
            break;
        case PendingAction::None:
            break;
        }
    }

    void SplinePanel::drawPointDetails(const ComponentRef& splineRef, int32_t index)
    {
        char title[64];
        std::snprintf(title, sizeof(title), "Point %d  (Distance %.3f)", index, mSpline.getDistanceAtKey(static_cast<float>(index)));

        ImGui::PushID("Details");
        if (BeginPropertyGroupRow(title))
        {
            ImGui::PushID(index);

            UndoStack& undoStack = getUndoStack();
            const InterpCurveMode mode = mSpline.getPointMode(index);

            drawProperty(undoStack, "Position", mSpline.getPointPosition(index), float3(0.0f),
                [](float3& value) { return dragFloat3("##Position", value, 0.01f); },
                [ref = splineRef, index](const float3& v) { ref.resolveAs<Spline>()->setPointPosition(index, v); });

            const Quaternion& rotation = mSpline.getPointRotation(index);
            const Quaternion cachedRotation = Transform::eulerAnglesZXYToQuaternion(mRotationEulerCache);
            const float alignment = cachedRotation.x * rotation.x + cachedRotation.y * rotation.y + cachedRotation.z * rotation.z + cachedRotation.w * rotation.w;
            if (std::abs(alignment) <= 0.99999f)
                mRotationEulerCache = Transform::quaternionToEulerAnglesZXY(rotation);

            drawProperty(undoStack, "Rotation", mRotationEulerCache, float3(0.0f),
                [this](float3& value)
                {
                    const bool changed = dragFloat3("##Rotation", value, 0.25f);
                    if (changed)
                        mRotationEulerCache = value;
                    return changed;
                },
                [ref = splineRef, index](const float3& v) { ref.resolveAs<Spline>()->setPointRotation(index, Transform::eulerAnglesZXYToQuaternion(v)); });

            drawProperty(undoStack, "Scale", mSpline.getPointScale(index), float3(1.0f),
                [](float3& value) { return dragFloat3("##Scale", value, 0.01f); },
                [ref = splineRef, index](const float3& v) { ref.resolveAs<Spline>()->setPointScale(index, v); });

            BeginPropertyRow("Interp Mode");
            InterpCurveMode newMode = mode;
            bool modeChanged = EnumCombo("##InterpMode", &newMode);
            modeChanged |= DrawPropertyReset("Interp Mode", newMode, InterpCurveMode::Curve_Auto);
            if (modeChanged)
            {
                mSpline.setPointMode(index, newMode);
                undoStack.push("Change Interp Mode",
                    [ref = splineRef, index, mode]() { ref.resolveAs<Spline>()->setPointMode(index, mode); },
                    [ref = splineRef, index, newMode]() { ref.resolveAs<Spline>()->setPointMode(index, newMode); });
            }

            const bool editable = hasEditableTangents(mode);
            const bool mirrored = mode == InterpCurveMode::Curve_User;

            ImGui::BeginDisabled(!editable);
            drawProperty(undoStack, "Arrive Tangent", mSpline.getPointArriveTangent(index), float3(0.0f),
                [](float3& value) { return dragFloat3("##ArriveTangent", value, 0.01f); },
                [ref = splineRef, index, mode, mirrored](const float3& v)
                {
                    Spline* spline = ref.resolveAs<Spline>();
                    spline->setPointTangents(index, v, mirrored ? v : spline->getPointLeaveTangent(index));
                    spline->setPointMode(index, mode);
                });
            ImGui::EndDisabled();

            ImGui::BeginDisabled(!editable || mirrored);
            drawProperty(undoStack, "Leave Tangent", mSpline.getPointLeaveTangent(index), float3(0.0f),
                [](float3& value) { return dragFloat3("##LeaveTangent", value, 0.01f); },
                [ref = splineRef, index, mode](const float3& v)
                {
                    Spline* spline = ref.resolveAs<Spline>();
                    spline->setPointTangents(index, spline->getPointArriveTangent(index), v);
                    spline->setPointMode(index, mode);
                });
            ImGui::EndDisabled();

            ImGui::PopID();
            EndPropertyGroupRow();
        }
        ImGui::PopID();
    }

    void SplinePanel::insertPointWithUndo(const ComponentRef& splineRef, int32_t index)
    {
        mSpline.insertPoint(index, computeInsertPosition(mSpline, index));
        const PointSnapshot snapshot = capturePoint(mSpline, index);

        getUndoStack().push("Insert Spline Point",
            [ref = splineRef, index]() { ref.resolveAs<Spline>()->removePoint(index); },
            [ref = splineRef, index, snapshot]() { insertSnapshot(*ref.resolveAs<Spline>(), index, snapshot); });

        mSelectedIndex = index;
    }

    void SplinePanel::removePointWithUndo(const ComponentRef& splineRef, int32_t index)
    {
        const PointSnapshot snapshot = capturePoint(mSpline, index);
        mSpline.removePoint(index);

        getUndoStack().push("Remove Spline Point",
            [ref = splineRef, index, snapshot]() { insertSnapshot(*ref.resolveAs<Spline>(), index, snapshot); },
            [ref = splineRef, index]() { ref.resolveAs<Spline>()->removePoint(index); });

        const int32_t remaining = mSpline.getPointCount();
        mSelectedIndex = remaining == 0 ? kNoSelection : std::min(index, remaining - 1);
    }
}
