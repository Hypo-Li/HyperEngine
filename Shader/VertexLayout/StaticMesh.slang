#pragma once

#include <Common/Binding.slang>
#include <VertexLayout/VertexInput.slang>

#define DRAW_BINDING_COUNT 3

[ForceInline]
VertexGeometry getVertexGeometry<S : IVertexSource>(S src, uint vertexIndex = 0)
{
    VertexGeometry geo;
    geo.position = src.loadPosition(vertexIndex);
    geo.normal = src.loadNormal(vertexIndex);
    geo.tangent = src.loadTangent(vertexIndex);
    return geo;
}

[ForceInline]
float3 getPrevPosition<S : IVertexSource>(S src, uint vertexIndex = 0)
{
    return src.loadPosition(vertexIndex);
}

MaterialOutput makeMaterialOutput(in MaterialInput mi)
{
    return MaterialOutput();
}
