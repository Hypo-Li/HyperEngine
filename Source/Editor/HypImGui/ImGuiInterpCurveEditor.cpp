#include "ImGuiInterpCurveEditor.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace hyp
{
    namespace
    {
        constexpr int kNone = -1;
        constexpr float kKeyRadius = 5.0f;
        constexpr float kMinKeyDistance = 0.001f;

        struct View
        {
            float x0, x1, y0, y1;
        };

        ImGuiID sid(ImGuiID id, const char* suffix) { return ImHashStr(suffix, 0, id); }
        float span(float a, float b) { return std::max(b - a, std::numeric_limits<float>::epsilon()); }
        float clamp(float value, float lo, float hi) { return std::clamp(value, std::min(lo, hi), std::max(lo, hi)); }
        float distanceSquared(ImVec2 a, ImVec2 b) { const float x = a.x - b.x, y = a.y - b.y; return x * x + y * y; }
        bool manual(InterpCurveMode mode) { return mode == InterpCurveMode::Curve_User || mode == InterpCurveMode::Curve_Break; }

        ImVec2 screen(const ImRect& rect, const View& view, float x, float y)
        {
            return ImVec2(rect.Min.x + (x - view.x0) / span(view.x0, view.x1) * rect.GetWidth(),
                rect.Max.y - (y - view.y0) / span(view.y0, view.y1) * rect.GetHeight());
        }

        float input(const ImRect& rect, const View& view, float x)
        {
            return view.x0 + (x - rect.Min.x) / std::max(rect.GetWidth(), 1.0f) * span(view.x0, view.x1);
        }

        float output(const ImRect& rect, const View& view, float y)
        {
            return view.y0 + (rect.Max.y - y) / std::max(rect.GetHeight(), 1.0f) * span(view.y0, view.y1);
        }

        int nearestKey(const InterpCurveFloat& curve, const ImRect& rect, const View& view, ImVec2 mouse)
        {
            int result = kNone;
            float nearest = kKeyRadius * kKeyRadius;
            for (int index = 0; index < curve.getPointCount(); ++index)
            {
                const auto& point = curve.points[index];
                const float distance = distanceSquared(screen(rect, view, point.inVal, point.outVal), mouse);
                if (distance <= nearest) { result = index; nearest = distance; }
            }
            return result;
        }

        void drawGrid(ImDrawList& list, const ImRect& rect, const View& view)
        {
            constexpr int divisions = 8;
            const ImU32 grid = ImGui::GetColorU32(ImGuiCol_Border, 0.55f);
            const ImU32 axis = ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.85f);
            char label[24];
            for (int i = 0; i <= divisions; ++i)
            {
                const float t = float(i) / float(divisions);
                const float x = rect.Min.x + t * rect.GetWidth();
                const float y = rect.Min.y + t * rect.GetHeight();
                list.AddLine(ImVec2(x, rect.Min.y), ImVec2(x, rect.Max.y), grid);
                list.AddLine(ImVec2(rect.Min.x, y), ImVec2(rect.Max.x, y), grid);
                if (i < divisions)
                {
                    std::snprintf(label, sizeof(label), "%.2g", view.x0 + t * span(view.x0, view.x1));
                    list.AddText(ImVec2(x + 2.0f, rect.Max.y - ImGui::GetTextLineHeight()), axis, label);
                    std::snprintf(label, sizeof(label), "%.2g", view.y1 - t * span(view.y0, view.y1));
                    list.AddText(ImVec2(rect.Min.x + 3.0f, y + 2.0f), axis, label);
                }
            }
            if (view.x0 <= 0.0f && view.x1 >= 0.0f)
            {
                const float x = screen(rect, view, 0.0f, view.y0).x;
                list.AddLine(ImVec2(x, rect.Min.y), ImVec2(x, rect.Max.y), axis, 1.5f);
            }
            if (view.y0 <= 0.0f && view.y1 >= 0.0f)
            {
                const float y = screen(rect, view, view.x0, 0.0f).y;
                list.AddLine(ImVec2(rect.Min.x, y), ImVec2(rect.Max.x, y), axis, 1.5f);
            }
        }

        void drawTangents(ImDrawList& list, const InterpCurveFloat& curve, int selected, const ImRect& rect, const View& view)
        {
            if (selected < 0 || selected >= curve.getPointCount() || !manual(curve.points[selected].interpMode))
                return;
            const auto& point = curve.points[selected];
            const ImVec2 key = screen(rect, view, point.inVal, point.outVal);
            const ImU32 line = ImGui::GetColorU32(ImGuiCol_PlotLinesHovered, 0.8f);
            if (selected > 0)
            {
                const float width = (point.inVal - curve.points[selected - 1].inVal) / 3.0f;
                const ImVec2 handle = screen(rect, view, point.inVal - width, point.outVal - point.arriveTangent * width);
                list.AddLine(key, handle, line); list.AddCircleFilled(handle, 4.0f, IM_COL32(255, 90, 200, 255));
            }
            if (selected + 1 < curve.getPointCount())
            {
                const float width = (curve.points[selected + 1].inVal - point.inVal) / 3.0f;
                const ImVec2 handle = screen(rect, view, point.inVal + width, point.outVal + point.leaveTangent * width);
                list.AddLine(key, handle, line); list.AddCircleFilled(handle, 4.0f, IM_COL32(90, 210, 255, 255));
            }
        }
    }

    bool InterpCurveEditor(const char* label, InterpCurveFloat& curve, const InterpCurveEditorOptions& options)
    {
        ImGui::PushID(label);
        const ImGuiID id = ImGui::GetID("Canvas");
        ImGuiStorage* store = ImGui::GetStateStorage();
        const ImGuiID initialized = sid(id, "Initialized"), selection = sid(id, "Selection"), dragKey = sid(id, "DragKey"), tangentDrag = sid(id, "TangentDrag");
        const ImGuiID x0 = sid(id, "X0"), x1 = sid(id, "X1"), y0 = sid(id, "Y0"), y1 = sid(id, "Y1");
        if (!store->GetInt(initialized, 0))
        {
            store->SetFloat(x0, options.inputMin); store->SetFloat(x1, options.inputMax);
            store->SetFloat(y0, options.outputMin); store->SetFloat(y1, options.outputMax);
            store->SetInt(initialized, 1);
        }
        View view{store->GetFloat(x0), store->GetFloat(x1), store->GetFloat(y0), store->GetFloat(y1)};
        int selected = std::clamp(store->GetInt(selection, kNone), kNone, curve.getPointCount() - 1);
        ImVec2 size = options.size;
        if (size.x <= 0.0f) size.x = ImGui::GetContentRegionAvail().x;
        size.x = std::max(size.x, 96.0f); size.y = std::max(size.y, 96.0f);

        ImGui::TextUnformatted(label);
        ImGui::InvisibleButton("Canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        const ImRect rect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool hovered = ImGui::IsItemHovered();
        bool changed = false;

        if (hovered && ImGui::GetIO().MouseWheel != 0.0f)
        {
            const float factor = std::pow(0.8f, ImGui::GetIO().MouseWheel);
            const float focusX = input(rect, view, mouse.x), focusY = output(rect, view, mouse.y);
            view.x0 = focusX + (view.x0 - focusX) * factor; view.x1 = focusX + (view.x1 - focusX) * factor;
            view.y0 = focusY + (view.y0 - focusY) * factor; view.y1 = focusY + (view.y1 - focusY) * factor;
        }
        if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle))
        {
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            const float dx = -delta.x / std::max(rect.GetWidth(), 1.0f) * span(view.x0, view.x1);
            const float dy = delta.y / std::max(rect.GetHeight(), 1.0f) * span(view.y0, view.y1);
            view.x0 += dx; view.x1 += dx; view.y0 += dy; view.y1 += dy;
        }

        if (hovered && ImGui::IsItemClicked(ImGuiMouseButton_Right))
        {
            const int index = nearestKey(curve, rect, view, mouse);
            if (index != kNone && curve.getPointCount() > 2)
            {
                curve.points.erase(curve.points.begin() + index); curve.recalcTangents();
                selected = std::min(index, curve.getPointCount() - 1); store->SetInt(selection, selected); changed = true;
            }
        }
        if (hovered && ImGui::IsItemClicked(ImGuiMouseButton_Left))
        {
            const int index = nearestKey(curve, rect, view, mouse);
            int tangent = 0;
            if (index == kNone && selected != kNone && manual(curve.points[selected].interpMode))
            {
                const auto& point = curve.points[selected];
                if (selected > 0)
                {
                    const float width = (point.inVal - curve.points[selected - 1].inVal) / 3.0f;
                    if (distanceSquared(screen(rect, view, point.inVal - width, point.outVal - point.arriveTangent * width), mouse) <= 16.0f)
                        tangent = 1;
                }
                if (selected + 1 < curve.getPointCount())
                {
                    const float width = (curve.points[selected + 1].inVal - point.inVal) / 3.0f;
                    if (distanceSquared(screen(rect, view, point.inVal + width, point.outVal + point.leaveTangent * width), mouse) <= 16.0f)
                        tangent = 2;
                }
            }
            if (tangent != 0) store->SetInt(tangentDrag, tangent);
            else if (index != kNone) { selected = index; store->SetInt(selection, selected); store->SetInt(dragKey, index); }
            else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                selected = curve.addPoint(
                    clamp(input(rect, view, mouse.x), options.inputMin, options.inputMax),
                    output(rect, view, mouse.y));
                curve.points[selected].interpMode = InterpCurveMode::Curve_Auto_Clamped; curve.recalcTangents();
                store->SetInt(selection, selected); changed = true;
            }
        }
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && selected != kNone && (store->GetInt(dragKey, kNone) == selected || store->GetInt(tangentDrag, 0) != 0))
        {
            auto& point = curve.points[selected];
            const int tangent = store->GetInt(tangentDrag, 0);
            if (tangent == 1 && selected > 0)
            {
                const float width = (point.inVal - curve.points[selected - 1].inVal) / 3.0f;
                point.arriveTangent = (point.outVal - output(rect, view, mouse.y)) / std::max(width, kMinKeyDistance);
                if (point.interpMode == InterpCurveMode::Curve_User) point.leaveTangent = point.arriveTangent;
                changed = true;
            }
            else if (tangent == 2 && selected + 1 < curve.getPointCount())
            {
                const float width = (curve.points[selected + 1].inVal - point.inVal) / 3.0f;
                point.leaveTangent = (output(rect, view, mouse.y) - point.outVal) / std::max(width, kMinKeyDistance);
                if (point.interpMode == InterpCurveMode::Curve_User) point.arriveTangent = point.leaveTangent;
                changed = true;
            }
            else
            {
                store->SetInt(dragKey, selected);
                const float left = selected > 0
                    ? curve.points[selected - 1].inVal + kMinKeyDistance
                    : options.inputMin;
                const float right = selected + 1 < curve.getPointCount()
                    ? curve.points[selected + 1].inVal - kMinKeyDistance
                    : options.inputMax;
                point.inVal = clamp(input(rect, view, mouse.x), left, right);
                point.outVal = output(rect, view, mouse.y);
                curve.recalcTangents(); changed = true;
            }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { store->SetInt(dragKey, kNone); store->SetInt(tangentDrag, 0); }

        ImDrawList* list = ImGui::GetWindowDrawList();
        list->AddRectFilled(rect.Min, rect.Max, ImGui::GetColorU32(ImGuiCol_FrameBg));
        drawGrid(*list, rect, view); list->PushClipRect(rect.Min, rect.Max, true);
        if (curve.getPointCount() > 0)
        {
            ImVec2 previous = screen(rect, view, view.x0, curve.evaluate(view.x0));
            for (int i = 1; i <= 256; ++i)
            {
                const float x = view.x0 + float(i) / 256.0f * span(view.x0, view.x1);
                const ImVec2 current = screen(rect, view, x, curve.evaluate(x));
                list->AddLine(previous, current, ImGui::GetColorU32(ImGuiCol_PlotLines), 2.0f); previous = current;
            }
        }
        drawTangents(*list, curve, selected, rect, view);
        for (int i = 0; i < curve.getPointCount(); ++i)
        {
            const auto& point = curve.points[i]; const ImVec2 p = screen(rect, view, point.inVal, point.outVal);
            list->AddCircleFilled(p, kKeyRadius, i == selected ? ImGui::GetColorU32(ImGuiCol_PlotLinesHovered) : ImGui::GetColorU32(ImGuiCol_PlotHistogram));
            list->AddCircle(p, kKeyRadius, ImGui::GetColorU32(ImGuiCol_Text));
        }
        list->PopClipRect();
        store->SetFloat(x0, view.x0); store->SetFloat(x1, view.x1); store->SetFloat(y0, view.y0); store->SetFloat(y1, view.y1);

        if (selected != kNone)
        {
            auto& point = curve.points[selected]; float keyX = point.inVal, keyY = point.outVal;
            const bool inputChanged = ImGui::DragFloat("Input (EV100)", &keyX, 0.01f);
            const bool outputChanged = ImGui::DragFloat("Compensation (EV)", &keyY, 0.01f);
            if (inputChanged || outputChanged)
            {
                const float left = selected > 0
                    ? curve.points[selected - 1].inVal + kMinKeyDistance
                    : options.inputMin;
                const float right = selected + 1 < curve.getPointCount()
                    ? curve.points[selected + 1].inVal - kMinKeyDistance
                    : options.inputMax;
                point.inVal = clamp(keyX, left, right); point.outVal = keyY; curve.recalcTangents(); changed = true;
            }
            if (options.showInterpolationMode)
            {
                static const char* modes[] = {"Linear", "Curve Auto", "Constant", "Curve User", "Curve Break", "Curve Auto Clamped"};
                int mode = static_cast<int>(point.interpMode);
                if (ImGui::Combo("Interpolation", &mode, modes, IM_ARRAYSIZE(modes)))
                { point.interpMode = static_cast<InterpCurveMode>(mode); curve.recalcTangents(); changed = true; }
            }
            if (manual(point.interpMode))
            {
                float arrive = point.arriveTangent, leave = point.leaveTangent;
                bool tangentChanged = ImGui::DragFloat("Arrive tangent", &arrive, 0.01f);
                if (point.interpMode == InterpCurveMode::Curve_Break) tangentChanged |= ImGui::DragFloat("Leave tangent", &leave, 0.01f);
                if (tangentChanged) { point.arriveTangent = arrive; point.leaveTangent = point.interpMode == InterpCurveMode::Curve_User ? arrive : leave; changed = true; }
                ImGui::TextDisabled("Handle X is fixed: InterpCurve stores slopes, not Bezier handle distances.");
            }
        }
        ImGui::TextDisabled("Click selects; drag moves; double-click adds; right-click removes; wheel zooms; middle-drag pans.");
        ImGui::PopID();
        return changed;
    }
}
