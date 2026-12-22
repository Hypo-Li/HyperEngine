// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Texturing/ScreenAlignedPixelToPixelUVs.ScreenAlignedPixelToPixelUVs
// hash: d92056e23be5
// name: ScreenAlignedPixelToPixelUVs
float2 ScreenAlignedPixelToPixelUVs(in MaterialInput mi, float2 resolution)
{
    return mi.pixelPosition.xy / resolution;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/DitherTemporalAA.DitherTemporalAA
// hash: db564509cf6a
// name: DitherTemporalAA
float DitherTemporalAA(in MaterialInput mi, float alphaThreshold, float random)
{
    float sampleIndex = float(mi.frameIndex % 8u);
    float2 p = mi.pixelPosition.xy + float2(sampleIndex, sampleIndex);
    float pattern = float((uint(p.x) + 2u * uint(p.y)) % 5u);
    float2 noiseUV = ScreenAlignedPixelToPixelUVs(mi, float2(64, 64));
    float noise = Good64x64TilingNoiseHighFreqTexture.Sample(Good64x64TilingNoiseHighFreqSampler, noiseUV).r;
    return alphaThreshold + (pattern + noise * random) * 0.1666499972;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions03/Math/RemapValueRange.RemapValueRange
// hash: 4c017c640731
// name: RemapValueRange
float RemapValueRange(float x, float inputLow, float inputHigh, float targetLow, float targetHigh)
{
    return (x - inputLow) / (inputHigh - inputLow) * (targetHigh - targetLow) + targetLow;
}

// ue-function: /Game/TwinmotionMaterials/MaterialFunctions/MF_Bounce_Rough.MF_Bounce_Rough
// hash: 0a1693f7878c
// name: MF_Bounce_Rough
// RayTracingQualitySwitch chooses Normal for HyperEngine; this function is a pass-through.
 // Inline the incoming MaterialOutput at its call site.

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/BreakOutFloat3Components.BreakOutFloat3Components
// hash: febee4907d32
// name: BreakOutFloat3Components
// Trivial swizzle: inline .x, .y and .z at each call site.

// ue-function: /Game/TwinmotionMaterials/MaterialFunctions/MF_NormalStrength.MF_NormalStrength
// hash: 4141264f5e3f
// name: MF_NormalStrength
float3 MF_NormalStrength(float3 normal, float strength)
{
    return float3(normal.xy * strength, normal.z);
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Math/Transform3x3Matrix.Transform3x3Matrix
// hash: 79d1c7a89704
// name: Transform3x3Matrix
float3 Transform3x3Matrix(float3 value, float3 basisX, float3 basisY, float3 basisZ, float3 basisPosition)
{
    return basisX * value.x + basisY * value.y + basisZ * value.z + basisPosition;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/MakeFloat3.MakeFloat3
// hash: 5c34d667c776
// name: MakeFloat3
float3 MakeFloat3(float x, float y, float z) { return float3(x, y, z); }

// ue-function: /Game/TwinmotionMaterials/MaterialFunctions/MF_Normals_Rotation.MF_Normals_Rotation
// hash: 61894bc57c6d
// name: MF_Normals_Rotation
float3 MF_Normals_Rotation(float3 normal, float rotationTurns)
{
    // UE graph uses sine and cosine of turns. Negate for opposite handedness.
    float angle = -rotationTurns * 6.28318530718;
    float c = cos(angle);
    float s = sin(angle);
    return float3(c * normal.x - s * normal.y, s * normal.x + c * normal.y, normal.z);
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/SafeNormalize.SafeNormalize
// hash: 1fdc92666fea
// name: SafeNormalize
struct SafeNormalizeResult { float3 result; float lengthIsZero; };
SafeNormalizeResult SafeNormalize(float3 value, float3 fallback)
{
    SafeNormalizeResult r;
    float len2 = dot(value, value);
    r.lengthIsZero = len2 <= 0.000001 ? 1.0 : 0.0;
    r.result = r.lengthIsZero != 0.0 ? fallback : normalize(value);
    return r;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Math/CreateThirdOrthogonalVector.CreateThirdOrthogonalVector
// hash: 4f6910859dd5
// name: CreateThirdOrthogonalVector
struct CreateThirdOrthogonalVectorResult { float3 vector1; float3 vector2; float3 vector3; };
CreateThirdOrthogonalVectorResult CreateThirdOrthogonalVector(float3 vector1, float3 vector2)
{
    CreateThirdOrthogonalVectorResult r;
    r.vector1 = normalize(vector1);
    float3 n2 = normalize(vector2);
    float3 v3 = cross(r.vector1, n2);
    r.vector3 = SafeNormalize(v3, float3(0)).result;
    r.vector2 = SafeNormalize(cross(v3, r.vector1), float3(0)).result;
    return r;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Math/InverseTransformMatrix.InverseTransformMatrix
// hash: af04f8f7e18f
// name: InverseTransformMatrix
float3 InverseTransformMatrix(float3 value, float3 basisX, float3 basisY, float3 basisZ)
{
    return float3(dot(basisX, value), dot(basisY, value), dot(basisZ, value));
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Math/TransformToZVector.TransformToZVector
// hash: a767c6160d4b
// name: TransformToZVector
float3 TransformToZVector(float3 value, float3 center, float3 zVector)
{
    CreateThirdOrthogonalVectorResult basis = CreateThirdOrthogonalVector(normalize(zVector), float3(1, 0, 0));
    return InverseTransformMatrix(value - center, basis.vector2, basis.vector3, basis.vector1);
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Texturing/CustomRotator.CustomRotator
// hash: 91df5830092b
// name: CustomRotator
float2 CustomRotator(float2 uv, float2 center, float rotationTurns)
{
    // UE rotates in a left-handed world; negate the angle for HyperEngine.
    float angle = -rotationTurns * 6.28318530718;
    float c = cos(angle);
    float s = sin(angle);
    float2 d = uv - center;
    return center + float2(dot(d, float2(c, -s)), dot(d, float2(s, c)));
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/CameraDirectionVector.CameraDirectionVector
// hash: 0b50d830b91c
// name: CameraDirectionVector
// This UE function returns the camera view +Z axis in world space.
// MaterialInput has no camera orientation; mi.viewDirWS is per-pixel and is not equivalent.
// M_Opaque_POM_Master does not consume this function output (MF_POM uses only parallaxUVs).
// Leave it undefined until MaterialInput exposes camera orientation, if a port needs it.

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/VectorLength.VectorLength
// hash: f7b13fa2bc4b
// name: VectorLength
struct VectorLengthResult { float v3Length; float v2Length; };
VectorLengthResult VectorLength(float3 v3, float2 v2)
{
    VectorLengthResult r; r.v3Length = length(v3); r.v2Length = length(v2); return r;
}

// ue-function: /Game/TwinmotionMaterials/MaterialFunctions/MF_POM.MF_POM
// hash: 17430d5d6d7a
// name: MF_POM
struct MF_POM_Result
{
    float2 parallaxUVs;
    float2 offsetOnly;
    float shadow;
    float pixelDepthOffset;
    float3 worldPosition;
    float3 tangentLightVector;
    float3 materialComplexityStepsDebug;
};
MF_POM_Result MF_POM(
    in MaterialInput mi, Texture2D heightTexture, SamplerState heightSampler,
    float2 uv, float heightRatio, float minSteps, float maxSteps,
    float4 heightmapChannel, float referencePlane, float rotationTurns)
{
    // The only call site chooses the default false branches for world coordinates,
    // manual texture size and occlusion shadows. Only parallaxUVs reaches the root.
    float3 n = normalize(mi.normalWS);
    float3 t = normalize(mi.tangentWS.xyz);
    float3 b = cross(n, t) * mi.tangentWS.w;
    float3 viewTS = float3(dot(mi.viewDirWS, t), dot(mi.viewDirWS, b), dot(mi.viewDirWS, n));
    float2 rotatedUV = CustomRotator(uv, float2(0.5, 0.5), rotationTurns);
    float2 traceDir = CustomRotator(-viewTS.xy / viewTS.z, float2(0), rotationTurns);
    float2 baseUV = rotatedUV - heightRatio * traceDir * (1.0 - referencePlane);
    float stepCount = lerp(maxSteps, minSteps, saturate(abs(dot(mi.viewDirWS, n))));
    float stepSize = 1.0 / stepCount;
    float2 uvDist = heightRatio * traceDir * stepSize;
    float2 gradX = ddx(baseUV);
    float2 gradY = ddy(baseUV);
    float rayHeight = 1.0;
    float oldRay = 1.0;
    float oldTex = 1.0;
    float2 offset = float2(0);
    float intersection = 1.0;
    for (int i = 0; i < int(floor(stepCount)) + 2; ++i)
    {
        float texAtRay = dot(heightmapChannel,
            heightTexture.SampleGrad(heightSampler, baseUV + offset, gradX, gradY));
        if (rayHeight < texAtRay)
        {
            float x = (texAtRay - rayHeight) / ((oldRay - oldTex) + (texAtRay - rayHeight));
            intersection = oldRay * x + rayHeight * (1.0 - x);
            offset -= x * uvDist;
            break;
        }
        oldRay = rayHeight;
        rayHeight -= stepSize;
        offset += uvDist;
        oldTex = texAtRay;
    }
    MF_POM_Result r;
    r.parallaxUVs = baseUV + offset;
    r.offsetOnly = offset;
    r.shadow = 1.0;
    // These outputs are never consumed by M_Opaque_POM_Master.
    r.pixelDepthOffset = 0.0;
    r.worldPosition = mi.positionRWS.xyz;
    r.tangentLightVector = float3(0);
    r.materialComplexityStepsDebug = float3(0);
    return r;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/BreakOutFloat2Components.BreakOutFloat2Components
// hash: 226887549f76
// name: BreakOutFloat2Components
// Trivial swizzle: inline .x and .y at each call site.

// ue-function: /Engine/Functions/Engine_MaterialFunctions01/Texturing/DeriveTangentBasis.DeriveTangentBasis
// hash: ab9c102a5b04
// name: DeriveTangentBasis
struct DeriveTangentBasisResult { float3 worldSpaceNormal; float3 tangent; float3 binormal; };
DeriveTangentBasisResult DeriveTangentBasis(in MaterialInput mi, float2 uv, float3 normal)
{
    // UE computes this from derivatives of world position and UV.
    float3 dpdx = ddx(mi.positionRWS.xyz);
    float3 dpdy = ddy(mi.positionRWS.xyz);
    float2 duvdx = ddx(uv);
    float2 duvdy = ddy(uv);
    float3 perp1 = cross(dpdy, mi.normalWS);
    float3 perp2 = cross(mi.normalWS, dpdx);
    float3 t = perp1 * duvdx.x + perp2 * duvdy.x;
    float3 b = perp1 * duvdx.y + perp2 * duvdy.y;
    float invLen = rsqrt(max(dot(t, t), dot(b, b)));
    DeriveTangentBasisResult r;
    // The UE cross-product construction is handedness-sensitive. HyperEngine
    // uses the opposite world-space handedness, so both in-plane axes reverse.
    r.tangent = -t * invLen;
    r.binormal = -b * invLen;
    r.worldSpaceNormal = Transform3x3Matrix(normal, r.tangent, r.binormal, mi.normalWS, float3(0));
    return r;
}

// ue-function: /Game/TwinmotionMaterials/MaterialFunctions/MF_Switch_Tangent_Basis.MF_Switch_Tangent_Basis
// hash: 8068524c9e78
// name: MF_Switch_Tangent_Basis
float3 MF_Switch_Tangent_Basis(in MaterialInput mi, float3 normalTS, float2 uv)
{
    float3 n = normalize(mi.normalWS);
    float3 t = normalize(mi.tangentWS.xyz);
    float3 b = cross(n, t) * mi.tangentWS.w;
    float3 normalWS = t * normalTS.x + b * normalTS.y + n * normalTS.z;
    DeriveTangentBasisResult basis = DeriveTangentBasis(mi, uv, float3(0, 0, 1));
    return InverseTransformMatrix(normalWS, basis.tangent, basis.binormal, n);
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/Swizzle.Swizzle
// hash: 616ba33f47e2
// name: Swizzle
// Trivial swizzle: inline input.yx or input.yxz at each call site.

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/WorldPositionOffset/LocalPosition.LocalPosition
// hash: e8c79c5301d6
// name: LocalPosition
struct LocalPositionResult { float3 instanceLocalPositionExcludingOffsets; float3 instanceLocalPosition; float3 localPosition; float3 localPositionExcludingOffsets; };
LocalPositionResult LocalPosition(in MaterialInput mi)
{
    float3x3 w2o = (float3x3)mi.relativeWorldToObject;
    float3 p = mul(mi.positionRWS.xyz, w2o)
        + float3(mi.relativeWorldToObject[0].w, mi.relativeWorldToObject[1].w, mi.relativeWorldToObject[2].w);
    LocalPositionResult r;
    r.instanceLocalPositionExcludingOffsets = p;
    r.instanceLocalPosition = p;
    r.localPosition = p;
    r.localPositionExcludingOffsets = p;
    return r;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/WorldPositionOffset/ObjectScale.ObjectScale
// hash: 592a6ff951f5
// name: ObjectScale
struct ObjectScaleResult { float3 scaleXYZ; float scaleX; float scaleY; float scaleZ; };
ObjectScaleResult ObjectScale(in MaterialInput mi)
{
    // Columns of world-to-object are inverse object-axis scales.
    float3x3 columns = transpose((float3x3)mi.relativeWorldToObject);
    ObjectScaleResult r;
    r.scaleXYZ = float3(rsqrt(dot(columns[0], columns[0])), rsqrt(dot(columns[1], columns[1])), rsqrt(dot(columns[2], columns[2])));
    r.scaleX = r.scaleXYZ.x; r.scaleY = r.scaleXYZ.y; r.scaleZ = r.scaleXYZ.z;
    return r;
}

// ue-function: /Game/TwinmotionMaterials/MaterialFunctions/MF_Triplanar_Mask.MF_Triplanar_Mask
// hash: ad2688b465bd
// name: MF_Triplanar_Mask
float3 MF_Triplanar_Mask(in MaterialInput mi)
{
    ObjectScaleResult scale = ObjectScale(mi);
    float3 localNormal = mul(mi.normalWS, (float3x3)mi.relativeWorldToObject);
    float3 a = abs(localNormal * scale.scaleXYZ);
    float3 selected = saturate(ceil(max(a - a.yzx, float3(0))));
    return max(float3(selected.x - selected.z, selected.y - selected.x, selected.z - selected.y), float3(0));
}

// ue-function: /Game/TwinmotionMaterials/MaterialFunctions/MF_Triplanar_POM_UVs.MF_Triplanar_POM_UVs
// hash: b58943e59720
// name: MF_Triplanar_POM_UVs
float2 MF_Triplanar_POM_UVs(
    in MaterialInput mi, float rotationTurns, float offsetU, float offsetV,
    float physicalSizeUcm, float tileU, float tileV, float physicalSizeVcm, float heightRatio)
{
    float3 localPos = LocalPosition(mi).localPosition;
    float3 p = localPos * ObjectScale(mi).scaleXYZ;
    float3 mask = MF_Triplanar_Mask(mi);
    float2 projected = p.xy.yx * mask.z + p.yz * mask.x + p.xz * mask.y;

    // UE's physical dimensions are centimeters; the local position is meters.
    float2 uv = projected / (float2(physicalSizeUcm, physicalSizeVcm) * 0.01);
    uv = uv * float2(tileU, tileV) + float2(offsetU, offsetV);

    float3 localNormal = mul(mi.normalWS, (float3x3)mi.relativeWorldToObject);
    float2 xSign = localNormal.x >= 0 ? float2(1, -1) : float2(-1, -1);
    float2 ySign = localNormal.y >= 0 ? float2(-1, -1) : float2(1, -1);
    float2 zSign = localNormal.z >= 0 ? float2(1, 1) : float2(-1, 1);
    uv = lerp(lerp(uv * xSign, uv * ySign, 1.0 - mask.x), uv * zSign, mask.z);
    float2 rotatedUV = CustomRotator(uv, float2(0), rotationTurns);

    float dither = DitherTemporalAA(mi, 0.5, 1.0);
    float steps = lerp(32.0 * lerp(0.0, 1.2, dither), 16.0,
        saturate(abs(dot(mi.viewDirWS, mi.normalWS))));
    float maxSteps = floor(steps);
    float stepSize = 1.0 / steps;
    DeriveTangentBasisResult basis = DeriveTangentBasis(mi, uv, float3(0, 0, 1));
    float3 viewTS = InverseTransformMatrix(mi.viewDirWS, basis.tangent, basis.binormal, mi.normalWS);
    float2 viewTrace = -viewTS.xy / viewTS.z;
    float2 uvDist = heightRatio * CustomRotator(viewTrace, float2(0), rotationTurns) * stepSize;
    float2 gradX = ddx(rotatedUV);
    float2 gradY = ddy(rotatedUV);

    float rayHeight = 1.0;
    float oldRay = 1.0;
    float oldTex = 1.0;
    float2 offset = float2(0);
    for (int i = 0; i < int(maxSteps) + 2; ++i)
    {
        float texAtRay = HeightMapTexture.SampleGrad(HeightMapSampler, rotatedUV + offset, gradX, gradY).r;
        if (rayHeight < texAtRay)
        {
            float x = (texAtRay - rayHeight) / ((oldRay - oldTex) + (texAtRay - rayHeight));
            offset -= x * uvDist;
            break;
        }
        oldRay = rayHeight;
        rayHeight -= stepSize;
        offset += uvDist;
        oldTex = texAtRay;
    }
    return rotatedUV + offset;
}

float3 portTriplanarNormal(in MaterialInput mi, float3 normalTS, float2 uv)
{
    float3 n = normalize(mi.normalWS);
    float3 dpdx = ddx(mi.positionRWS.xyz);
    float3 dpdy = ddy(mi.positionRWS.xyz);
    float2 duvdx = ddx(uv);
    float2 duvdy = ddy(uv);
    float det = duvdx.x * duvdy.y - duvdy.x * duvdx.y;
    if (abs(det) < 1e-8)
        return normalTS;

    // Reconstruct the tangent frame from the UV actually used to sample the map.
    // The determinant keeps mirrored cube faces oriented correctly.
    float3 uvT = (dpdx * duvdy.y - dpdy * duvdx.y) / det;
    float3 uvB = (dpdy * duvdx.x - dpdx * duvdy.x) / det;
    uvT = normalize(uvT - n * dot(uvT, n));
    uvB = normalize(uvB - n * dot(uvB, n) - uvT * dot(uvB, uvT));
    float3 mappedNormalWS = uvT * normalTS.x + uvB * normalTS.y + n * normalTS.z;

    // The template consumes tangent-space normals, so convert back through the
    // mesh frame; its final transform recovers mappedNormalWS.
    float3 meshT = normalize(mi.tangentWS.xyz);
    float3 meshB = normalize(cross(n, meshT)) * mi.tangentWS.w;
    return InverseTransformMatrix(mappedNormalWS, meshT, meshB, n);
}

void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo)
{
    float heightRatio = 0.0149999996647 * HeightIntensity;
    float rotationTurns = UVRotation / 360.0;
    float2 uv;
    if (UseObjectUVs)
    {
        float2 objectUV = mi.texCoords[0] * float2(UVTileU, UVTileV)
            + float2(UVOffsetU, UVOffsetV);
        float maxSteps = 24.0 * lerp(0.0, 1.2000000477,
            DitherTemporalAA(mi, 0.5, 1.0));
        uv = MF_POM(mi, HeightMapTexture, HeightMapSampler, objectUV,
            heightRatio, 8.0, maxSteps, float4(1, 0, 0, 0),
            1.0, rotationTurns).parallaxUVs;
    }
    else
    {
        uv = MF_Triplanar_POM_UVs(mi, rotationTurns, UVOffsetU, UVOffsetV,
            PhysicalWidth, UVTileU, UVTileV, PhysicalHeight, heightRatio);
    }

    float3 color = ColorMapTexture.Sample(ColorMapSampler, uv).rgb;
    float3 mask = TintMaskTexture.Sample(TintMaskSampler, uv).rgb;
    mo.baseColor = lerp(color, saturate(color * Tint), mask);

    mo.metallic = 0.0;
    if (IsMetallic)
        mo.metallic = MetallicMapTexture.Sample(MetallicMapSampler, uv).r;

    float roughnessValue = RoughnessMapTexture.Sample(RoughnessMapSampler, uv).r;
    mo.roughness = RemapValueRange(roughnessValue, 0.0, 1.0,
        RoughnessMin, RoughnessMax);

    float3 normalTS = Material::unpackNormal(
        NormalMapTexture.Sample(NormalMapSampler, uv).xy);
    if (UseObjectUVs)
        normalTS = MF_Normals_Rotation(normalTS, rotationTurns);
    else
        normalTS = portTriplanarNormal(mi, normalTS, uv);
    mo.normal = MF_NormalStrength(normalTS, NormalIntensity);
}

