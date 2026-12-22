// ue-function: /Engine/Functions/Engine_MaterialFunctions03/Math/RemapValueRange.RemapValueRange
// hash: 4c017c640731
// name: RemapValueRange

float RemapValueRange(float inputValue, float inputLow, float inputHigh, float targetLow, float targetHigh)
{
    float normalized = (inputValue - inputLow) / (inputHigh - inputLow);
    return targetLow + normalized * (targetHigh - targetLow);
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Imperfections.MF_Imperfections
// hash: 71b5a53f0202
// name: MF_Imperfections

struct MF_ImperfectionsResult
{
    float3 dust;
    float3 fingerPrints;
    float3 stains;
};

MF_ImperfectionsResult MF_Imperfections(float3 normalWS, float2 dirtUVs, float2 maskUVs)
{
    MF_ImperfectionsResult result;
    result.dust = float3(0);
    result.fingerPrints = float3(0);
    result.stains = float3(0);
    if (!AddDust && !AddFingerprints && !AddStains)
        return result;

    float wipeMask = MaskTexture.Sample(MaskSampler, maskUVs).r * MaskIntensity;
    if (AddDust)
    {
        float topFacing = saturate(normalWS.z);
        float3 dust = T_Imperfections_Dust_01_MaskTexture.Sample(
            T_Imperfections_Dust_01_MaskSampler, dirtUVs * 8.0).rgb;
        result.dust = dust * (topFacing * DustIntensity * wipeMask);
    }
    if (AddFingerprints)
    {
        float3 fingerprints = T_Imperfections_FingerPrints_Mask2Texture.Sample(
            T_Imperfections_FingerPrints_Mask2Sampler, dirtUVs * 15.0).rgb;
        result.fingerPrints = fingerprints * (FingerprintsIntensity * wipeMask);
    }
    if (AddStains)
    {
        float3 stains = T_Imperfections_Stains_MaskTexture.Sample(
            T_Imperfections_Stains_MaskSampler, dirtUVs * 3.0).rgb;
        result.stains = stains * (StainsIntensity * wipeMask);
    }
    return result;
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Pearlescence.MF_Pearlescence
// hash: c3d2f8b4eca9
// name: MF_Pearlescence

float3 MF_Pearlescence(float3 viewDirWS, float3 inColor, float3 pixelNormalWS)
{
    if (!UsePearl)
        return inColor;
    // UE Fresnel's unconnected Normal input reads PixelNormalWS, not VertexNormalWS.
    float facing = saturate(dot(pixelNormalWS, viewDirWS));
    float fresnel = pow(max(1.0 - facing, 1e-4), PearlFalloff);
    float curveTime = (InvertGradient ? 1.0 - fresnel : fresnel) + PearlPhase;
    // PearlGradient is UE's scalar atlas-row parameter; the default curve is row 0.
    float2 atlasUV = float2((curveTime * 63.0 + 0.5) / 64.0, (PearlGradient + 0.5) / 2.0);
    float3 pearlColor = ATL_PearlAtlasTexture.Sample(ATL_PearlAtlasSampler, atlasUV).rgb;
    return lerp(inColor, pearlColor, fresnel * PearlIntensity);
}

// ue-function: /Game/AutomotiveMaterials/MaterialFunctions/MF_Triplanar_VectorXform.MF_Triplanar_VectorXform
// hash: c7cfca73af2b
// name: MF_Triplanar_VectorXform

float3 MF_Triplanar_VectorXform(float3 normalWS, float3 tpVector, float3 tpTangent, float3 tpBitangent)
{
    return tpTangent * tpVector.x + tpBitangent * tpVector.y + normalWS * tpVector.z;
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

// Material-specific helpers; shared UE functions live in FunctionLibrary.
float3 paintNormalToWorld(MaterialInput mi, MF_UVResult uv, float3 normalTS)
{
    if (UseObjectUVs)
    {
        float3 bitangentWS = normalize(cross(mi.normalWS, mi.tangentWS.xyz)) * mi.tangentWS.w;
        return normalTS.x * mi.tangentWS.xyz
            + normalTS.y * bitangentWS
            + normalTS.z * mi.normalWS;
    }
    return MF_Triplanar_VectorXform(mi.normalWS, normalTS, uv.tpTangent, uv.tpBitangent);
}

void evaluateMaterial(in MaterialInput mi, inout MaterialOutput mo)
{
    MF_UVResult mapping = MF_UV(mi.normalWS, mi.positionRWS, mi.relativeWorldToObject, mi.texCoords[0]);
    float2 uv = mapping.uvs;

    // The root Normal pin is the outer Clear Coat normal. Decode the normal
    // texture before transforming it; its sampled RGB is still in [0, 1].
    float3 coatNormalWS = mi.normalWS;
    if (UseOrangePeel)
    {
        float2 orangePeelUV = uv * OrangePeelSize;
        float3 orangePeelTS = Material::unpackNormal(
            OrangePeelNormalTexture.Sample(OrangePeelNormalSampler, orangePeelUV).xy);
        float3 orangePeelWS = paintNormalToWorld(mi, mapping, orangePeelTS);
        coatNormalWS = normalize(lerp(mi.normalWS, orangePeelWS, OrangePeelIntensity));
    }

    // Flakes influence the bottom-layer normal, Chameleon Fresnel, and tint.
    float binderTransparency = 1.0 - BinderOpacity;
    float3 bottomNormalWS = mi.normalWS;
    float4 flakeData = float4(0);
    float densityFalloff = 0.0;
    if (UseFlakes)
    {
        float2 flakeUV = uv * FlakeSize;
        flakeData = FlakesDataTexture.SampleBias(FlakesDataSampler, flakeUV, -8.0);
        float3 flakeSampleTS = Material::unpackNormal(
            FlakesNormalTexture.SampleBias(FlakesNormalSampler, flakeUV, -8.0).xy);
        densityFalloff = (flakeData.a - 1.0) / FlakeDensity + 1.0;
        float flakeNormalWeight = saturate(max(densityFalloff, FlakeDensityMin));
        float3 flakeNormalTS = normalize(lerp(float3(0, 0, 1), flakeSampleTS, flakeNormalWeight));
        float3 flakeNormalWS = paintNormalToWorld(mi, mapping, flakeNormalTS);
        float flakeOrientationWeight = FlakeOrientation * binderTransparency;
        bottomNormalWS = normalize(lerp(mi.normalWS, flakeNormalWS, flakeOrientationWeight));
    }

    float3 basePaintColor = BaseColor;
    if (UseChameleon)
    {
        float chameleonFacing = saturate(dot(normalize(bottomNormalWS), normalize(mi.viewDirWS)));
        float chameleonFresnel = pow(max(1.0 - chameleonFacing, 1e-4), ChameleonExponent);
        float chameleonWeight = saturate(chameleonFresnel * ChameleonIntensity * binderTransparency);
        basePaintColor = lerp(BaseColor, ChameleonColor, chameleonWeight);
    }

    float3 paintColor = basePaintColor;
    if (UseFlakes)
    {
        float3 flakeTint = lerp(FlakeTintA, FlakeTintB, flakeData.r);
        float tintWeight = saturate(densityFalloff) * FlakeTintWeight;
        float3 tintedPaint = lerp(basePaintColor, flakeTint, tintWeight);
        paintColor = lerp(tintedPaint, basePaintColor, BinderOpacity);
    }

    // The UE graph passes normalized mapping UVs to the imperfections function.
    MF_ImperfectionsResult imperfections = MF_Imperfections(
        mi.normalWS, mapping.normalizedUVs, mapping.normalizedUVs);
    paintColor += imperfections.dust;
    mo.baseColor = MF_Pearlescence(mi.viewDirWS, paintColor, coatNormalWS);

    float2 detailUV = uv * DetailRoughnessSize;
    float detailMask = DetailRoughnessTexture.Sample(DetailRoughnessSampler, detailUV).r;
    float detailRoughness = RemapValueRange(detailMask, 0.0, 1.0, MinRoughness, MaxRoughness);
    mo.clearCoat = ClearcoatIntensity;
    mo.clearCoatRoughness = saturate(detailRoughness
        + imperfections.dust.r + imperfections.fingerPrints.r);
    mo.metallic = binderTransparency;
    mo.roughness = PaintRoughness;

    // UE ClearCoatNormalCustomOutput supplies the bottom normal. HyperEngine's
    // fields are base-layer normal and outer-coat normal respectively.
    mo.normal = bottomNormalWS;
    mo.clearCoatNormal = coatNormalWS;
}

