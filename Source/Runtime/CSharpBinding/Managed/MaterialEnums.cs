namespace HyperEngine;

// 成员顺序与原生 BlendMode 一一对应
public enum BlendMode : byte
{
    Opaque,
    Masked,
    Translucent,
    Additive,
    Multiply,
}

// 成员顺序与原生 ShadingModel 一一对应
public enum ShadingModel : byte
{
    Unlit,
    Standard,
    ClearCoat,
    Sheen,
    FromMaterial,
}
