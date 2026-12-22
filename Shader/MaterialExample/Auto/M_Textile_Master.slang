// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Math/InverseTransformMatrix.InverseTransformMatrix
// hash: af04f8f7e18f
// name: InverseTransformMatrix

float3 InverseTransformMatrix(float3 vectorToTransform, float3 basisX, float3 basisY, float3 basisZ)
{
    return float3(dot(basisX, vectorToTransform), dot(basisY, vectorToTransform), dot(basisZ, vectorToTransform));
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/BumpOffset_Advanced.BumpOffset_advanced
// hash: 9c22d963eb2b
// name: BumpOffset_Advanced

struct BumpOffset_AdvancedResult
{
    float2 undeformedUVs;
    float2 uvs;
    float2 distortion;
};

BumpOffset_AdvancedResult BumpOffset_Advanced(float heightTexture, float2 textureCoordinates, float referencePlane, float heightRatioInput, float3 cameraVector)
{
    BumpOffset_AdvancedResult result;
    result.undeformedUVs = textureCoordinates;
    result.distortion = cameraVector.xy * (heightTexture - referencePlane) * heightRatioInput;
    result.uvs = textureCoordinates + result.distortion;
    return result;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions03/Math/RemapValueRange.RemapValueRange
// hash: 4c017c640731
// name: RemapValueRange

float RemapValueRange(float inputValue, float inputLow, float inputHigh, float targetLow, float targetHigh)
{
    float normalized = (inputValue - inputLow) / (inputHigh - inputLow);
    return targetLow + normalized * (targetHigh - targetLow);
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions01/Coordinates/WorldPosition-XY.WorldPosition-XY
// hash: a5492b15de0e
// name: WorldPosition_XY

float2 WorldPosition_XY(float4 positionRWS, float scale)
{
    return positionRWS.xy / scale;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Texturing/ScreenAlignedPixelToPixelUVs.ScreenAlignedPixelToPixelUVs
// hash: d92056e23be5
// name: ScreenAlignedPixelToPixelUVs

float2 ScreenAlignedPixelToPixelUVs(float3 pixelPosition, float2 textureResolution)
{
    return pixelPosition.xy / textureResolution;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/DitherTemporalAA.DitherTemporalAA
// hash: db564509cf6a
// name: DitherTemporalAA

float DitherTemporalAA(uint frameIndex, float3 pixelPosition, float alphaThreshold, float random)
{
    float temporalSampleIndex = float(frameIndex % 8u);
    uint2 jitteredPixel = uint2(pixelPosition.xy + temporalSampleIndex);
    float fiveStepPattern = float((jitteredPixel.x + 2u * jitteredPixel.y) % 5u);
    float2 noiseUV = ScreenAlignedPixelToPixelUVs(pixelPosition, float2(64.0, 64.0));
    float noise = Good64x64TilingNoiseHighFreqTexture.Sample(Good64x64TilingNoiseHighFreqSampler, noiseUV).r * random;
    // Divide by 6 avoiding a precision problem where an Alpha Threshold of 0 still leaves some remaining pixels.
    return alphaThreshold + (fiveStepPattern + noise) * 0.16665 - 0.5;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/BreakOutFloat2Components.BreakOutFloat2Components
// hash: 226887549f76
// name: BreakOutFloat2Components

struct BreakOutFloat2ComponentsResult
{
    float r;
    float g;
};

BreakOutFloat2ComponentsResult BreakOutFloat2Components(float2 value)
{
    BreakOutFloat2ComponentsResult result;
    result.r = value.x;
    result.g = value.y;
    return result;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions03/Texturing/TextureVariation_RotateUV.TextureVariation_RotateUV
// hash: 3385078bf861
// name: TextureVariation_RotateUV

float2 TextureVariation_RotateUV(float2 uvs, float2 offset, float2 rotationVector)
{
    float2 perpendicular = float2(-rotationVector.y, rotationVector.x);
    return offset + rotationVector * uvs.x + perpendicular * uvs.y;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions03/Texturing/TextureVariation.TextureVariation
// hash: 86affa5e2fd3
// name: TextureVariation
// Random Rotation and Scale is not ported: its two Random Scale Variation parameters share a name but have different defaults.
// The vertex shader height path is not ported: materials use this function in the pixel stage.

struct TextureVariationResult
{
    float2 shiftedUVs;
    float2 rawUVs;
    float2 ddx;
    float2 ddy;
    float2 randomOffset;
};

TextureVariationResult TextureVariation(uint frameIndex, float3 pixelPosition, Texture2D<float4> heightmap, SamplerState heightmapSampler, float2 uvs, float variationScale, float variationLevels, float heightmapInfluence, float4 maskChannel, bool useDither, bool hqEdgeComparison)
{
    float stripeCoord = LowResBlurredNoiseTexture.Sample(LowResBlurredNoiseSampler, uvs / variationScale).r * variationLevels;
    float stripeU = (floor(stripeCoord) + RandomStripeOffset + 0.5) / 32.0;
    float4 randomVectors = RandomVectors_WithXNeighborTexture.Sample(RandomVectors_WithXNeighborSampler, float2(stripeU, 0.5));
    float2 leftRandom = randomVectors.rg;
    float2 rightRandom = randomVectors.ba;
    float2 leftUV = uvs + leftRandom * RandomOffsetVariation;
    float2 rightUV = uvs + rightRandom * RandomOffsetVariation;

    float stripePhase = frac(stripeCoord);
    if (useDither)
        stripePhase += DitherTemporalAA(frameIndex, pixelPosition, 0.0, 1.0) * TextureVariationDithering * 0.5;

    float2 rawDDX = ddx(uvs);
    float2 rawDDY = ddy(uvs);
    float4 leftHeight = heightmap.SampleGrad(heightmapSampler, leftUV, rawDDX, rawDDY);
    float4 heightDelta;
    if (hqEdgeComparison)
        heightDelta = heightmap.SampleGrad(heightmapSampler, rightUV, rawDDX, rawDDY) - leftHeight;
    else
        heightDelta = 0.5 - leftHeight;

    float rightWeight = saturate(floor(stripePhase + heightmapInfluence * dot(heightDelta, maskChannel) + 0.5));

    TextureVariationResult result;
    result.shiftedUVs = lerp(leftUV, rightUV, rightWeight);
    result.rawUVs = uvs;
    result.ddx = rawDDX;
    result.ddy = rawDDY;
    result.randomOffset = lerp(leftRandom, rightRandom, rightWeight);
    return result;
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Fuzzy_WS.MF_Fuzzy_WS
// hash: 8ca7d76247b1
// name: MF_Fuzzy_WS

float3 MF_Fuzzy_WS(float3 viewDirWS, float3 baseColor, float3 normal, float coreDarkness, float edgeBrightness, float falloffPower)
{
    float facing = saturate(dot(viewDirWS, normal));
    float edgeGlow = pow(1.0 - facing, falloffPower) * edgeBrightness;
    float coreShade = 1.0 - facing * coreDarkness;
    return baseColor * (edgeGlow + coreShade);
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_NormalStrength_WS.MF_NormalStrength_WS
// hash: 2597ac3ba922
// name: MF_NormalStrength_WS

float3 MF_NormalStrength_WS(float3 vertexNormalWS, float3 normalWS, float strength)
{
    return normalize(lerp(vertexNormalWS, normalWS, strength));
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_RTOptims.MF_RTOptims
// hash: f2b6c49047ce
// name: MF_RTOptims
// Trivial: the Ray Tracing Quality Switch resolves to its Normal input, which is In, so both values of "Enable Raytracing Optims" return In unchanged.
// Pseudocode: Result = In

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Triplanar_VectorXform.MF_Triplanar_VectorXform
// hash: c7cfca73af2b
// name: MF_Triplanar_VectorXform

float3 MF_Triplanar_VectorXform(float3 normalWS, float3 tpVector, float3 tpTangent, float3 tpBitangent)
{
    return tpTangent * tpVector.x + tpBitangent * tpVector.y + normalWS * tpVector.z;
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Object_UVs.MF_Object_UVs
// hash: f716eb943e6b
// name: MF_Object_UVs

struct MF_Object_UVsResult
{
    float2 uvs;
    float2 normalizedUVs;
};

MF_Object_UVsResult MF_Object_UVs(float2 uvs, float offsetU, float offsetV, float tileU, float tileV)
{
    MF_Object_UVsResult result;
    result.uvs = uvs * float2(tileU, tileV) + float2(offsetU, offsetV);
    result.normalizedUVs = uvs;
    return result;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/Utility/VectorLength.VectorLength
// hash: f7b13fa2bc4b
// name: VectorLength

struct VectorLengthResult
{
    float v3Length;
    float v2Length;
};

VectorLengthResult VectorLength(float3 vector3, float2 vector2)
{
    VectorLengthResult result;
    result.v3Length = length(vector3);
    result.v2Length = length(vector2);
    return result;
}

// ue-function: /Engine/Functions/Engine_MaterialFunctions02/WorldPositionOffset/ObjectScale.ObjectScale
// hash: 592a6ff951f5
// name: ObjectScale

struct ObjectScaleResult
{
    float3 scaleXYZ;
    float scaleX;
    float scaleY;
    float scaleZ;
};

ObjectScaleResult ObjectScale(float3x4 relativeWorldToObject)
{
    // Columns of the inverse matrix contain reciprocal object-axis scales.
    float3x3 columns = transpose((float3x3)relativeWorldToObject);
    float3 scale = float3(
        rsqrt(dot(columns[0], columns[0])),
        rsqrt(dot(columns[1], columns[1])),
        rsqrt(dot(columns[2], columns[2])));
    ObjectScaleResult result;
    result.scaleXYZ = scale;
    result.scaleX = scale.x;
    result.scaleY = scale.y;
    result.scaleZ = scale.z;
    return result;
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Triplanar_Mask.MF_Triplanar_Mask
// hash: 56367b847eb7
// name: MF_Triplanar_Mask

struct MF_Triplanar_MaskResult
{
    float3 result;
    float3 resultSigned;
};

MF_Triplanar_MaskResult MF_Triplanar_Mask(float3 normal)
{
    float3 magnitude = abs(normal);
    // UEENT-3557: bias ties so exactly one projection axis wins.
    float3 competitor = magnitude.yzx + float3(0.0, 1e-6, -1e-6);
    float3 dominant = saturate(ceil(magnitude - competitor));
    float3 axisMask = max(float3(
        dominant.x - dominant.z,
        dominant.y - dominant.x,
        dominant.z - dominant.y), float3(0));
    MF_Triplanar_MaskResult result;
    result.result = axisMask;
    result.resultSigned = sign(normal) * axisMask;
    return result;
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Triplanar_UVs.MF_Triplanar_UVs
// hash: 601d9198acde
// name: MF_Triplanar_UVs

struct MF_Triplanar_UVsResult
{
    float2 uvs;
    float2 normalizedUVs;
    float3 tpTangent;
    float3 tpBitangent;
};

MF_Triplanar_UVsResult MF_Triplanar_UVs(float3 normalWS, float4 positionRWS, float3x4 relativeWorldToObject, float offsetU, float offsetV, float tileU, float tileV, float3 tpPivot, float3 tpRotation)
{
    float3x3 w2o = (float3x3)relativeWorldToObject;
    float3 localPos = mul(positionRWS.xyz, w2o)
        + float3(relativeWorldToObject[0].w, relativeWorldToObject[1].w, relativeWorldToObject[2].w);
    // UE's 200 cm physical coverage is 2 m in HyperEngine coordinates.
    float3 p = localPos * ObjectScale(relativeWorldToObject).scaleXYZ / 2.0;

    // UE's left-handed rotation angles reverse in HyperEngine.
    float3 angle = radians(-tpRotation);
    float3 sx = sin(angle);
    float3 cx = cos(angle);
    float3x3 rx = float3x3(1, 0, 0, 0, cx.x, sx.x, 0, -sx.x, cx.x);
    float3x3 ry = float3x3(cx.y, 0, -sx.y, 0, 1, 0, sx.y, 0, cx.y);
    float3x3 rz = float3x3(cx.z, -sx.z, 0, sx.z, cx.z, 0, 0, 0, 1);
    float3x3 rotation = mul(mul(rz, ry), rx);
    float3 rotated = mul(p, rotation) - tpPivot;
    float3 localNormal = mul(normalWS, w2o);
    float3 rotatedNormal = mul(localNormal, rotation);
    float3 mask = MF_Triplanar_Mask(rotatedNormal).resultSigned;

    float2 projected = rotated.xy * mask.z
        + (-rotated.yz) * mask.x
        + float2(rotated.x, -rotated.z) * mask.y;
    float2 normalizedUV = projected * float2(1.0, mask.x + mask.y + mask.z);

    // Custom nodes used mul(RM, axis), the inverse of mul(position, RM).
    float3 tangentA = mul(float3(1, 0, 0), transpose(rotation));
    float3 tangentB = mul(float3(0, -1, 0), transpose(rotation));
    // Transform local vectors with the exact inverse of world-to-object.
    float3x3 cofactors = float3x3(
        cross(w2o[1], w2o[2]),
        cross(w2o[2], w2o[0]),
        cross(w2o[0], w2o[1]));
    float determinant = dot(w2o[0], cross(w2o[1], w2o[2]));
    float3x3 o2w = transpose(cofactors) / determinant;
    float3 worldA = mul(tangentA, o2w);
    float3 worldB = mul(tangentB, o2w);
    float3 tangent = worldA * (mask.z + mask.y) + worldB * mask.x;
    tangent = normalize(tangent - normalWS * dot(tangent, normalWS));

    MF_Triplanar_UVsResult result;
    result.uvs = normalizedUV * float2(tileU, tileV) + float2(offsetU, offsetV);
    result.normalizedUVs = normalizedUV;
    result.tpTangent = tangent;
    result.tpBitangent = normalize(cross(normalWS, tangent));
    return result;
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_UV.MF_UV
// hash: 4ad4b733a5f5
// name: MF_UV

struct MF_UVResult
{
    float2 uvs;
    float2 normalizedUVs;
    float3 tpTangent;
    float3 tpBitangent;
};

MF_UVResult MF_UV(float3 normalWS, float4 positionRWS, float3x4 relativeWorldToObject, float2 texCoord0)
{
    MF_UVResult result;
    if (UseObjectUVs)
    {
        MF_Object_UVsResult objectUV = MF_Object_UVs(texCoord0, UVOffsetU, UVOffsetV, UVTileU, UVTileV);
        result.uvs = objectUV.uvs;
        result.normalizedUVs = objectUV.normalizedUVs;
        // The tangent outputs are only consumed by the triplanar path.
        result.tpTangent = float3(1, 0, 0);
        result.tpBitangent = float3(0, 1, 0);
    }
    else
    {
        MF_Triplanar_UVsResult triplanar = MF_Triplanar_UVs(normalWS, positionRWS, relativeWorldToObject, UVOffsetU, UVOffsetV, UVTileU, UVTileV, TriPlanarPivot.rgb, TriPlanarRotation.rgb);
        result.uvs = triplanar.uvs;
        result.normalizedUVs = triplanar.normalizedUVs;
        result.tpTangent = triplanar.tpTangent;
        result.tpBitangent = triplanar.tpBitangent;
    }
    return result;
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Wear.MF_Wear
// hash: 6d5a51ef32f6
// name: MF_Wear

float3 MF_Wear(float2 uvs)
{
    return T_Imperfections_Wipe_MaskTexture.Sample(T_Imperfections_Wipe_MaskSampler, uvs * WearScale).rgb * WearIntensity;
}

float3 textileNormalToWorld(MaterialInput mi, float3 normalTS, float3 triplanarTangent, float3 triplanarBitangent)
{
    if (UseObjectUVs)
    {
        float3 bitangentWS = normalize(cross(mi.normalWS, mi.tangentWS.xyz)) * mi.tangentWS.w;
        return mul(normalTS, float3x3(mi.tangentWS.xyz, bitangentWS, mi.normalWS));
    }
    return MF_Triplanar_VectorXform(mi.normalWS, normalTS, triplanarTangent, triplanarBitangent);
}

float3 textileViewDirTS(MaterialInput mi, float3 triplanarTangent, float3 triplanarBitangent)
{
    float3 tangentWS = triplanarTangent;
    float3 bitangentWS = triplanarBitangent;
    if (UseObjectUVs)
    {
        tangentWS = mi.tangentWS.xyz;
        bitangentWS = normalize(cross(mi.normalWS, mi.tangentWS.xyz)) * mi.tangentWS.w;
    }
    return InverseTransformMatrix(mi.viewDirWS, tangentWS, bitangentWS, mi.normalWS);
}

void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo)
{
    MF_UVResult uvSet = MF_UV(mi.normalWS, mi.positionRWS, mi.relativeWorldToObject, mi.texCoords[0]);

    float2 uv = uvSet.uvs;
    if (UseVariation)
        uv = TextureVariation(mi.frameIndex, mi.pixelPosition, _127greyTexture, _127greySampler, uvSet.uvs, 3.236, 6.0, 0.5, float4(1.0, 0.0, 0.0, 0.0), false, false).shiftedUVs;

    float3 albedo = ColorMapTexture.Sample(ColorMapSampler, uv).rgb;
    if (UseTint)
        albedo = saturate(albedo * Tint);

    float3 detailNormalTS = Material::unpackNormal(NormalMapTexture.Sample(NormalMapSampler, uv).xy);
    float3 normalWS = MF_NormalStrength_WS(mi.normalWS, textileNormalToWorld(mi, detailNormalTS, uvSet.tpTangent, uvSet.tpBitangent), NormalIntensity);

    float2 perforationUV = uvSet.uvs * PerforationScale;
    float4 perforationMask = float4(0.0, 0.0, 0.0, 0.0);
    if (UsePerforation)
    {
        perforationMask = T_PerforationMaskTexture.Sample(T_PerforationMaskSampler, perforationUV);
        float3 perforationNormalTS = Material::unpackNormal(T_Perforation_NTexture.Sample(T_Perforation_NSampler, perforationUV).xy);
        float3 perforationNormalWS = MF_NormalStrength_WS(mi.normalWS, textileNormalToWorld(mi, perforationNormalTS, uvSet.tpTangent, uvSet.tpBitangent), PerforationNormalIntensity);
        normalWS = lerp(normalWS, perforationNormalWS, perforationMask.g);
    }

    float3 shadedAlbedo = albedo;
    if (!IsLeather)
        shadedAlbedo = MF_Fuzzy_WS(mi.viewDirWS, albedo, normalWS, CoreDarkness, EdgeBrightness, Power);

    float roughness = RemapValueRange(RoughnessMapTexture.Sample(RoughnessMapSampler, uv).r, 0.0, 1.0, RoughnessMin, RoughnessMax);
    if (AddWear)
        roughness += MF_Wear(uvSet.normalizedUVs).r;

    float3 baseColor = shadedAlbedo;
    float specular = 0.5;
    float occlusion = 1.0;
    if (UsePerforation)
    {
        float3 viewDirTS = textileViewDirTS(mi, uvSet.tpTangent, uvSet.tpBitangent);
        float parallaxScale = lerp(0.0, 0.15, PerforationDepth);
        float2 holeUV = BumpOffset_Advanced(0.0, perforationUV, 0.5, parallaxScale, viewDirTS).uvs;
        float holeDepthMask = T_PerforationMaskTexture.Sample(T_PerforationMaskSampler, holeUV).g;
        float3 holeColor = lerp(PerforationColor, albedo * (1.0 - saturate(PerforationDarken)), holeDepthMask);
        baseColor = lerp(shadedAlbedo, holeColor, perforationMask.b);

        float holeFactor = 1.0 - perforationMask.g * 0.9;
        specular = 0.5 * holeFactor;
        occlusion = holeFactor;
        roughness = lerp(roughness, 0.9, perforationMask.g);
    }

    mo.baseColor = baseColor;
    mo.metallic = 0.0;
    mo.specular = specular;
    mo.roughness = saturate(roughness);
    mo.normal = normalWS;
    mo.occlusion = occlusion;
    mo.opacity = 1.0;

    mo.shadingModel = IsLeather ? ShadingModel::Standard : ShadingModel::Sheen;
    if (!IsLeather)
    {
        float3 fuzzColor = SubsurfaceColor;
        if (UsePerforation)
            fuzzColor = lerp(fuzzColor, fuzzColor * 0.2, perforationMask.b);
        mo.sheenColor = fuzzColor;
        mo.sheenRoughness = mo.roughness;
    }
}

