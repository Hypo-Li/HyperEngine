using System.Runtime.InteropServices;

namespace HyperEngine;

[StructLayout(LayoutKind.Sequential)]
public readonly struct Quaternion
{
    // Matches GLM_FORCE_QUAT_DATA_WXYZ in the native Quaternion definition.
    public readonly float w, x, y, z;

    public Quaternion(float w, float x, float y, float z) =>
        (this.w, this.x, this.y, this.z) = (w, x, y, z);
}
