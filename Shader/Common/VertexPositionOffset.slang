#pragma once
#include "WorldCoordinate.slang"

// evaluateVertexPositionOffset() 的返回值是世界空间的位移向量, 调用方按 worldToViewRot 转到 view 空间后叠加到 positionVS
struct VertexPositionOffsetInput
{
    float3 positionOS;
    float3 normalOS;
    float4 tangentOS;           // w 是副切线手性
    float4 color;               // 没有顶点色时为 float4(1)
    float2 texCoords[4];        // 缺失通道的取值规则同 MaterialInput.texCoords
    float time;                 // uFrameData.wrappedTime, 和 MaterialInput.time 同一个来源
    WorldMatrix objectToWorld;
    float3 positionRWS;         // 相对相机的世界空间位置
    WorldCoord positionWS;      // 绝对世界位置, 不随相机移动变化
};
