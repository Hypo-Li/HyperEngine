#ifndef ADD_VERTEX_OFFSET
#if HAS_VPO
#define ADD_VERTEX_OFFSET(positionVS, offsetVS) ((positionVS) + (offsetVS))
#else
#define ADD_VERTEX_OFFSET(positionVS, offsetVS) (positionVS)
#endif
#endif

float3 interpolate3(float3 a, float3 b, float3 c, float3 lambda)
{
    return a * lambda.x + b * lambda.y + c * lambda.z;
}

float2 interpolate2(float2 a, float2 b, float2 c, float3 lambda)
{
    return a * lambda.x + b * lambda.y + c * lambda.z;
}

float4 interpolate4(float4 a, float4 b, float4 c, float3 lambda)
{
    return a * lambda.x + b * lambda.y + c * lambda.z;
}

// 透视正确的重心坐标, 对三角形外的点按所在平面外推
float3 computeBarycentrics(float4 clip0, float4 clip1, float4 clip2, float2 pixelNdc)
{
    float3 invW = rcp(float3(clip0.w, clip1.w, clip2.w));
    float2 ndc0 = clip0.xy * invW.x;
    float2 ndc1 = clip1.xy * invW.y;
    float2 ndc2 = clip2.xy * invW.z;

    float2 a = ndc2 - ndc1;
    float2 b = ndc0 - ndc1;
    float invDet = rcp(a.x * b.y - a.y * b.x);
    float3 slopeX = float3(ndc1.y - ndc2.y, ndc2.y - ndc0.y, ndc0.y - ndc1.y) * invDet * invW;
    float3 slopeY = float3(ndc2.x - ndc1.x, ndc0.x - ndc2.x, ndc1.x - ndc0.x) * invDet * invW;

    float2 delta = pixelNdc - ndc0;
    float interpInvW = invW.x + delta.x * (slopeX.x + slopeX.y + slopeX.z) + delta.y * (slopeY.x + slopeY.y + slopeY.z);
    float interpW = rcp(interpInvW);
    return float3(
        interpW * (invW.x + delta.x * slopeX.x + delta.y * slopeY.x),
        interpW * (delta.x * slopeX.y + delta.y * slopeY.y),
        interpW * (delta.x * slopeX.z + delta.y * slopeY.z));
}

MaterialInput buildMaterialInput(
    float3 lambda,
    GeometryPuller puller,
    uint3 vertexIndices,
    VertexGeometry geo0,
    VertexGeometry geo1,
    VertexGeometry geo2,
    InstanceData instanceData,
    uint instanceIndex,
    uint subInstanceIndex,
    bool isFrontFace,
    float4x4 objectToView,
    float3 offsetVS0,
    float3 offsetVS1,
    float3 offsetVS2
#if MATERIAL_USAGE == MATERIAL_USAGE_SPLINE_MESH
    , float2 usage0, float2 usage1, float2 usage2
#endif
)
{
    const float3 positionOS = interpolate3(geo0.position, geo1.position, geo2.position, lambda);
    const float3 normalOS = interpolate3(geo0.normal, geo1.normal, geo2.normal, lambda);
    const float4 tangentOS = interpolate4(geo0.tangent, geo1.tangent, geo2.tangent, lambda);

    float4 color = float4(1);
    if ((pcAttributeMask() & kHasColor) != 0u)
    {
        color = interpolate4(
            puller.loadColor(vertexIndices.x),
            puller.loadColor(vertexIndices.y),
            puller.loadColor(vertexIndices.z),
            lambda);
    }

    float2 texCoords[4];
    [unroll]
    for (uint texCoordIndex = 0; texCoordIndex < 4; ++texCoordIndex)
    {
        float2 previous = float2(0, 0);
        if (texCoordIndex > 0)
            previous = texCoords[texCoordIndex - 1];

        texCoords[texCoordIndex] = previous;
        if (hasTexCoordStream(texCoordIndex))
        {
            texCoords[texCoordIndex] = interpolate2(
                puller.loadTexCoord(texCoordIndex, vertexIndices.x),
                puller.loadTexCoord(texCoordIndex, vertexIndices.y),
                puller.loadTexCoord(texCoordIndex, vertexIndices.z),
                lambda);
        }
    }

    const float3x3 objectToViewRS = mul(instanceData.objectToWorldRS, uViewData.worldToViewRot);
    const float3x3 objectToViewNormalRot = mul(instanceData.objectToWorldNormalRot, uViewData.worldToViewRot);

    const float3 positionVS = ADD_VERTEX_OFFSET(mul(float4(positionOS, 1), objectToView).xyz, interpolate3(offsetVS0, offsetVS1, offsetVS2, lambda));
    const float3 normalVS = mul(normalOS, objectToViewNormalRot);
    const float4 tangentVS = float4(mul(tangentOS.xyz, objectToViewRS), tangentOS.w);

    MaterialInput mi;
#if MATERIAL_USAGE == MATERIAL_USAGE_SPLINE_MESH
    float2 usageData = interpolate2(usage0, usage1, usage2, lambda);
    mi.splineDistance = usageData.x;
    mi.splineNormalizedDistance = usageData.y;
#endif
    mi.instanceIndex = instanceIndex;
    mi.subInstanceIndex = subInstanceIndex;
    const float facingSign = isFrontFace ? 1.0 : -1.0;
    mi.normalWS = mul(uViewData.worldToViewRot, normalize(normalVS)) * facingSign;
    mi.tangentWS = float4(mul(uViewData.worldToViewRot, normalize(tangentVS.xyz)), tangentVS.w * facingSign);
    mi.color = color;
    [unroll]
    for (uint i = 0; i < 4; ++i)
        mi.texCoords[i] = texCoords[i];
    mi.viewDirWS = mul(uViewData.worldToViewRot, normalize(-positionVS));
    mi.time = uFrameData.wrappedTime;
    mi.frameIndex = uFrameData.frameIndex;
    mi.positionRWS = float4(mul(uViewData.worldToViewRot, positionVS), -positionVS.z);
    const float4 positionCS = mul(float4(positionVS, 1), uViewData.viewToClip);
    const float invW = rcp(positionCS.w);
    mi.pixelPosition = float3(
        (positionCS.x * invW + 1.0) * 0.5 * uViewData.resolution.x,
        (1.0 - positionCS.y * invW) * 0.5 * uViewData.resolution.y,
        positionCS.z * invW);
    mi.viewportSize = float2(uViewData.resolution.x, uViewData.resolution.y);
    mi.positionWS.tile = uViewData.cameraOrigin.tile;
    mi.positionWS.offset = uViewData.cameraOrigin.offset + mi.positionRWS.xyz;
    mi.relativeWorldToObject = calculateRelativeWorldToObject(
        instanceData.worldToObjectRS,
        instanceData.objectToWorld.getTranslation(),
        uViewData.cameraOrigin
    );
    mi.twoSidedSign = facingSign;
    return mi;
}
