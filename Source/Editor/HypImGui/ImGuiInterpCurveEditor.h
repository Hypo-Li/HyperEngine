#pragma once

#include <Core/Math/InterpCurve.h>

#include <imgui.h>

namespace hyp
{
    struct InterpCurveEditorOptions
    {
        ImVec2 size = ImVec2(0.0f, 240.0f);
        // Hard input domain for curve keys. Panning/zooming the view may leave this range,
        // but adding, dragging, and numeric editing of keys may not.
        float inputMin = -12.0f;
        float inputMax = 20.0f;
        float outputMin = -4.0f;
        float outputMax = 4.0f;
        bool showInterpolationMode = true;
    };

    // A multi-segment editor for the engine's InterpCurveFloat. The rendered curve is
    // always sampled through InterpCurveFloat::evaluate(), so its preview matches the
    // curve used by runtime code. Click selects; dragging moves; wheel zooms; middle-drag pans.
    bool InterpCurveEditor(
        const char* label,
        InterpCurveFloat& curve,
        const InterpCurveEditorOptions& options = {});
}
