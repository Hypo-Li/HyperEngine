#!/usr/bin/env python3
# 生成 Shader/Common/Grad.slang: 带屏幕空间梯度(value, dx, dy)的 float 家族类型、运算符、
# 内建函数的求导规则和纹理包装。ResolveGrad.slang 在材质常量与材质资源之间把
# float/float2/.../Texture2D 等类型整体宏替换成这里的 Grad 类型, 一遍求值同时得到 UV 的
# 屏幕空间导数, 用来替代 quad 差分和 Slang 前向微分。
#
# 求导规则在奇点处(sqrt(0)、log(0)、normalize(0) 等)导数记 0, 避免 inf/NaN 进入 SampleGrad。
# int/uint/bool 不做梯度版本, 它们与 GradFloat 混用靠隐式转换(整数/布尔 -> GradFloat)
# 和显式转换(GradFloat -> 整数/布尔, 在文件末尾的 extension 里)。
#
# RESOLVE_DERIVATIVE_ANALYSIS 只用于导数分析编译(固定输出 SPIR-V, 产物不运行): 把纹理采样类返回值的
# 导数换成隐式导数, 用来观察材质有没有消费它们。
# 用法: python GenerateGrad.py  (在任意目录运行, 输出路径固定)

import itertools
import pathlib

OUTPUT_PATH = pathlib.Path(__file__).resolve().parent.parent / "Shader" / "Common" / "Grad.slang"

FLOAT_TYPES = {1: "float", 2: "float2", 3: "float3", 4: "float4"}
GRAD_TYPES = {1: "GradFloat", 2: "GradFloat2", 3: "GradFloat3", 4: "GradFloat4"}
BOOL_TYPES = {1: "bool", 2: "bool2", 3: "bool3", 4: "bool4"}
UINT_TYPES = {1: "uint", 2: "uint2", 3: "uint3", 4: "uint4"}
INT_TYPES = {1: "int", 2: "int2", 3: "int3", 4: "int4"}
COMPONENTS = "xyzw"

out = []


def emit(text=""):
    out.append(text)


def grad_matrix(rows, cols):
    return f"GradFloat{rows}x{cols}"


def zero(n):
    return f"{FLOAT_TYPES[n]}(0.0)"


def make_zero(n, value_expr):
    return f"{GRAD_TYPES[n]}.make({value_expr}, {zero(n)}, {zero(n)})"


def gen_vector(n):
    g = GRAD_TYPES[n]
    t = FLOAT_TYPES[n]
    z = zero(n)
    emit(f"struct {g}")
    emit("{")
    emit(f"    {t} value;")
    emit(f"    {t} dx;")
    emit(f"    {t} dy;")
    emit("")
    emit(f"    __init() {{ value = {z}; dx = {z}; dy = {z}; }}")
    emit("")
    emit(f"    static {g} make({t} value_, {t} dx_, {t} dy_)")
    emit("    {")
    emit(f"        {g} result;")
    emit("        result.value = value_;")
    emit("        result.dx = dx_;")
    emit("        result.dy = dy_;")
    emit("        return result;")
    emit("    }")
    emit("")
    for scalar in ("float", "int", "uint"):
        convert = "x" if scalar == "float" else f"float(x)"
        emit(f"    __implicit_conversion __init({scalar} x) {{ value = {t}({convert}); dx = {z}; dy = {z}; }}")
    if n == 1:
        emit("    __init(bool x) { value = x ? 1.0 : 0.0; dx = 0.0; dy = 0.0; }")
    else:
        emit(f"    __implicit_conversion __init({t} x) {{ value = x; dx = {z}; dy = {z}; }}")
        emit(f"    __implicit_conversion __init(GradFloat s) {{ value = {t}(s.value); dx = {t}(s.dx); dy = {t}(s.dy); }}")
    for source in range(n + 1, 5):
        sg = GRAD_TYPES[source]
        if n == 1:
            swizzle = ".x"
        else:
            swizzle = "." + COMPONENTS[:n]
        emit(f"    __init({sg} s) {{ value = s.value{swizzle}; dx = s.dx{swizzle}; dy = s.dy{swizzle}; }}")

    if n > 1:
        def compositions(total):
            if total == 0:
                yield ()
                return
            for part in range(1, total + 1):
                for rest in compositions(total - part):
                    yield (part,) + rest

        for parts in compositions(n):
            if len(parts) == 1:
                continue
            params = ", ".join(f"{GRAD_TYPES[p]} a{i}" for i, p in enumerate(parts))
            def join(field):
                return f"{t}(" + ", ".join(f"a{i}.{field}" for i in range(len(parts))) + ")"
            emit(f"    __init({params}) {{ value = {join('value')}; dx = {join('dx')}; dy = {join('dy')}; }}")

        for names in ("xyzw", "rgba"):
            for length in range(1, 5):
                for indices in itertools.product(range(n), repeat=length):
                    swizzle = "".join(names[i] for i in indices)
                    result_type = GRAD_TYPES[length]
                    getter = f"get {{ return {result_type}.make(value.{swizzle}, dx.{swizzle}, dy.{swizzle}); }}"
                    if len(set(indices)) == length:
                        setter = f"set {{ value.{swizzle} = newValue.value; dx.{swizzle} = newValue.dx; dy.{swizzle} = newValue.dy; }}"
                        emit(f"    property {result_type} {swizzle} {{ {getter} {setter} }}")
                    else:
                        emit(f"    property {result_type} {swizzle} {{ {getter} }}")
    else:
        for names in ("x", "r"):
            for length in range(1, 5):
                swizzle = names * length
                result_type = GRAD_TYPES[length]
                if length == 1:
                    emit(f"    property GradFloat {swizzle} {{ get {{ return this; }} set {{ this = newValue; }} }}")
                else:
                    ft = FLOAT_TYPES[length]
                    emit(f"    property {result_type} {swizzle} {{ get {{ return {result_type}.make({ft}(value), {ft}(dx), {ft}(dy)); }} }}")
    emit("};")
    emit("")


def gen_vector_operators(n):
    g = GRAD_TYPES[n]
    t = FLOAT_TYPES[n]
    b = BOOL_TYPES[n]
    emit(f"{g} operator+({g} a, {g} b) {{ return {g}.make(a.value + b.value, a.dx + b.dx, a.dy + b.dy); }}")
    emit(f"{g} operator-({g} a, {g} b) {{ return {g}.make(a.value - b.value, a.dx - b.dx, a.dy - b.dy); }}")
    emit(f"{g} operator*({g} a, {g} b)")
    emit("{")
    emit(f"    return {g}.make(a.value * b.value, a.dx * b.value + a.value * b.dx, a.dy * b.value + a.value * b.dy);")
    emit("}")
    emit(f"{g} operator/({g} a, {g} b)")
    emit("{")
    emit(f"    {t} q = a.value / b.value;")
    emit(f"    {t} inv = 1.0 / b.value;")
    emit(f"    return {g}.make(q, (a.dx - q * b.dx) * inv, (a.dy - q * b.dy) * inv);")
    emit("}")
    emit(f"{g} operator%({g} a, {g} b)")
    emit("{")
    emit(f"    {t} q = trunc(a.value / b.value);")
    emit(f"    return {g}.make(fmod(a.value, b.value), a.dx - b.dx * q, a.dy - b.dy * q);")
    emit("}")
    emit(f"__prefix {g} operator-({g} a) {{ return {g}.make(-a.value, -a.dx, -a.dy); }}")
    emit(f"__prefix {g} operator+({g} a) {{ return a; }}")
    for op in "+-*/":
        emit(f"{g} operator{op}=(in out {g} a, {g} b) {{ a = a {op} b; return a; }}")
    emit(f"{g} operator%=(in out {g} a, {g} b) {{ a = a % b; return a; }}")
    for op in ("<", ">", "<=", ">=", "==", "!="):
        emit(f"{b} operator{op}({g} a, {g} b) {{ return a.value {op} b.value; }}")
    if n == 1:
        emit("__prefix GradFloat operator++(in out GradFloat a) { a = a + 1.0; return a; }")
        emit("__postfix GradFloat operator++(in out GradFloat a) { GradFloat old = a; a = a + 1.0; return old; }")
        emit("__prefix GradFloat operator--(in out GradFloat a) { a = a - 1.0; return a; }")
        emit("__postfix GradFloat operator--(in out GradFloat a) { GradFloat old = a; a = a - 1.0; return old; }")
    emit("")


# (函数名, 值表达式, 导数系数表达式), x 是输入值, r 是结果值, {T}/{Z}/{O} 是同维度的类型/0/1
UNARY_RULES = [
    ("sqrt", "sqrt(x)", "select(r > {Z}, 0.5 / r, {Z})"),
    ("rsqrt", "rsqrt(x)", "select(x > {Z}, -0.5 * r / x, {Z})"),
    ("rcp", "rcp(x)", "select(x != {Z}, -r * r, {Z})"),
    ("sin", "sin(x)", "cos(x)"),
    ("cos", "cos(x)", "-sin(x)"),
    ("tan", "tan(x)", "{O} + r * r"),
    ("asin", "asin(x)", "select(abs(x) < {O}, rsqrt({O} - x * x), {Z})"),
    ("acos", "acos(x)", "select(abs(x) < {O}, -rsqrt({O} - x * x), {Z})"),
    ("atan", "atan(x)", "{O} / ({O} + x * x)"),
    ("sinh", "sinh(x)", "cosh(x)"),
    ("cosh", "cosh(x)", "sinh(x)"),
    ("tanh", "tanh(x)", "{O} - r * r"),
    ("exp", "exp(x)", "r"),
    ("exp2", "exp2(x)", "r * 0.6931471805599453"),
    ("log", "log(x)", "select(x > {Z}, {O} / x, {Z})"),
    ("log2", "log2(x)", "select(x > {Z}, 1.4426950408889634 / x, {Z})"),
    ("log10", "log10(x)", "select(x > {Z}, 0.4342944819032518 / x, {Z})"),
    ("abs", "abs(x)", "{T}(sign(x))"),
    ("saturate", "saturate(x)", "step({Z}, x) * step(x, {O})"),
    ("floor", "floor(x)", "{Z}"),
    ("ceil", "ceil(x)", "{Z}"),
    ("round", "round(x)", "{Z}"),
    ("trunc", "trunc(x)", "{Z}"),
    ("frac", "frac(x)", "{O}"),
    ("sign", "{T}(sign(x))", "{Z}"),
    ("radians", "radians(x)", "{T}(0.017453292519943295)"),
    ("degrees", "degrees(x)", "{T}(57.29577951308232)"),
]


def gen_vector_functions(n):
    g = GRAD_TYPES[n]
    t = FLOAT_TYPES[n]
    b = BOOL_TYPES[n]
    fmt = {"T": t, "Z": f"{t}(0.0)", "O": f"{t}(1.0)"}
    for name, value_rule, factor_rule in UNARY_RULES:
        emit(f"{g} {name}({g} a)")
        emit("{")
        emit(f"    {t} x = a.value;")
        emit(f"    {t} r = {value_rule.format(**fmt)};")
        emit(f"    {t} f = {t}({factor_rule.format(**fmt)});")
        emit(f"    return {g}.make(r, a.dx * f, a.dy * f);")
        emit("}")

    emit(f"{g} pow({g} a, {g} b)")
    emit("{")
    emit(f"    {t} r = pow(a.value, b.value);")
    emit(f"    {t} fa = select(a.value > {t}(0.0), b.value * pow(a.value, b.value - {t}(1.0)), {t}(0.0));")
    emit(f"    {t} fb = select(a.value > {t}(0.0), r * log(a.value), {t}(0.0));")
    emit(f"    return {g}.make(r, a.dx * fa + b.dx * fb, a.dy * fa + b.dy * fb);")
    emit("}")
    emit(f"{g} atan2({g} y, {g} x)")
    emit("{")
    emit(f"    {t} den = x.value * x.value + y.value * y.value;")
    emit(f"    {t} fy = select(den > {t}(0.0), x.value / den, {t}(0.0));")
    emit(f"    {t} fx = select(den > {t}(0.0), -y.value / den, {t}(0.0));")
    emit(f"    return {g}.make(atan2(y.value, x.value), y.dx * fy + x.dx * fx, y.dy * fy + x.dy * fx);")
    emit("}")
    emit(f"{g} fmod({g} a, {g} b) {{ return a % b; }}")
    emit(f"{g} min({g} a, {g} b)")
    emit("{")
    emit(f"    {b} pickA = a.value <= b.value;")
    emit(f"    return {g}.make(min(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));")
    emit("}")
    emit(f"{g} max({g} a, {g} b)")
    emit("{")
    emit(f"    {b} pickA = a.value >= b.value;")
    emit(f"    return {g}.make(max(a.value, b.value), select(pickA, a.dx, b.dx), select(pickA, a.dy, b.dy));")
    emit("}")
    emit(f"{g} step({g} edge, {g} x) {{ return {g}.make(step(edge.value, x.value), {zero(n)}, {zero(n)}); }}")
    emit(f"{g} lerp({g} a, {g} b, {g} s) {{ return a + (b - a) * s; }}")
    emit(f"{g} mad({g} a, {g} b, {g} c) {{ return a * b + c; }}")
    emit(f"{g} clamp({g} x, {g} lo, {g} hi) {{ return min(max(x, lo), hi); }}")
    emit(f"{g} smoothstep({g} lo, {g} hi, {g} x)")
    emit("{")
    emit(f"    {g} s = saturate((x - lo) / (hi - lo));")
    emit("    return s * s * (3.0 - 2.0 * s);")
    emit("}")
    emit(f"GradFloat dot({g} a, {g} b)")
    emit("{")
    emit("    return GradFloat.make(")
    emit("        dot(a.value, b.value),")
    emit("        dot(a.dx, b.value) + dot(a.value, b.dx),")
    emit("        dot(a.dy, b.value) + dot(a.value, b.dy));")
    emit("}")
    emit(f"GradFloat length({g} a)")
    emit("{")
    if n == 1:
        emit("    float s = float(sign(a.value));")
        emit("    return GradFloat.make(abs(a.value), a.dx * s, a.dy * s);")
    else:
        emit("    float r = length(a.value);")
        emit("    float inv = r > 0.0 ? 1.0 / r : 0.0;")
        emit("    return GradFloat.make(r, dot(a.value, a.dx) * inv, dot(a.value, a.dy) * inv);")
    emit("}")
    emit(f"GradFloat distance({g} a, {g} b) {{ return length(a - b); }}")
    if n > 1:
        emit(f"{g} normalize({g} a)")
        emit("{")
        emit(f"    {t} n = normalize(a.value);")
        emit("    float len = length(a.value);")
        emit("    float inv = len > 0.0 ? 1.0 / len : 0.0;")
        emit("    bool valid = len > 0.0;")
        emit(f"    {t} dx = select(valid, (a.dx - n * dot(n, a.dx)) * inv, {zero(n)});")
        emit(f"    {t} dy = select(valid, (a.dy - n * dot(n, a.dy)) * inv, {zero(n)});")
        emit(f"    return {g}.make(n, dx, dy);")
        emit("}")
        emit(f"{g} reflect({g} i, {g} n) {{ return i - 2.0 * dot(n, i) * n; }}")
    emit(f"void sincos({g} a, out {g} s, out {g} c) {{ s = sin(a); c = cos(a); }}")
    emit(f"{g} ddx({g} a) {{ return {g}.make(a.dx, {zero(n)}, {zero(n)}); }}")
    emit(f"{g} ddy({g} a) {{ return {g}.make(a.dy, {zero(n)}, {zero(n)}); }}")
    emit(f"{g} ddx_fine({g} a) {{ return ddx(a); }}")
    emit(f"{g} ddy_fine({g} a) {{ return ddy(a); }}")
    emit(f"{g} ddx_coarse({g} a) {{ return ddx(a); }}")
    emit(f"{g} ddy_coarse({g} a) {{ return ddy(a); }}")
    emit(f"{g} fwidth({g} a) {{ return {g}.make(abs(a.dx) + abs(a.dy), {zero(n)}, {zero(n)}); }}")
    emit(f"{b} isnan({g} a) {{ return isnan(a.value); }}")
    emit(f"{b} isinf({g} a) {{ return isinf(a.value); }}")
    emit(f"{b} isfinite({g} a) {{ return isfinite(a.value); }}")
    emit(f"{UINT_TYPES[n]} asuint({g} a) {{ return asuint(a.value); }}")
    emit(f"{INT_TYPES[n]} asint({g} a) {{ return asint(a.value); }}")
    emit(f"{g} select(bool c, {g} a, {g} b) {{ return c ? a : b; }}")
    if n > 1:
        emit(f"{g} select({b} c, {g} a, {g} b)")
        emit("{")
        emit(f"    return {g}.make(select(c, a.value, b.value), select(c, a.dx, b.dx), select(c, a.dy, b.dy));")
        emit("}")
    emit("")


def gen_cross():
    emit("GradFloat3 cross(GradFloat3 a, GradFloat3 b)")
    emit("{")
    emit("    return GradFloat3.make(")
    emit("        cross(a.value, b.value),")
    emit("        cross(a.dx, b.value) + cross(a.value, b.dx),")
    emit("        cross(a.dy, b.value) + cross(a.value, b.dy));")
    emit("}")
    emit("")


def gen_matrix(rows, cols):
    m = grad_matrix(rows, cols)
    row_type = GRAD_TYPES[cols]
    real = f"float{rows}x{cols}"
    row_names = [f"r{i}" for i in range(rows)]
    emit(f"struct {m}")
    emit("{")
    for name in row_names:
        emit(f"    {row_type} {name};")
    emit("")
    emit("    __init() { " + " ".join(f"{name} = {row_type}();" for name in row_names) + " }")
    emit("    __init(" + ", ".join(f"{row_type} a{i}" for i in range(rows)) + ")")
    emit("    {")
    for i, name in enumerate(row_names):
        emit(f"        {name} = a{i};")
    emit("    }")
    scalars = [f"s{r}{c}" for r in range(rows) for c in range(cols)]
    emit("    __init(" + ", ".join(f"GradFloat {s}" for s in scalars) + ")")
    emit("    {")
    for r, name in enumerate(row_names):
        emit(f"        {name} = {row_type}(" + ", ".join(f"s{r}{c}" for c in range(cols)) + ");")
    emit("    }")
    emit(f"    __implicit_conversion __init({real} x)")
    emit("    {")
    for r, name in enumerate(row_names):
        emit(f"        {name} = {row_type}(x[{r}]);")
    emit("    }")
    for scalar in ("float", "int", "uint"):
        convert = "x" if scalar == "float" else "float(x)"
        emit(f"    __implicit_conversion __init({scalar} x) {{ {row_type} row = {row_type}({convert}); " + " ".join(f"{name} = row;" for name in row_names) + " }")
    for src_rows in range(rows, 5):
        for src_cols in range(cols, 5):
            if (src_rows, src_cols) == (rows, cols):
                continue
            src = grad_matrix(src_rows, src_cols)
            emit(f"    __init({src} x)")
            emit("    {")
            for r, name in enumerate(row_names):
                if src_cols == cols:
                    emit(f"        {name} = x.r{r};")
                else:
                    emit(f"        {name} = {row_type}(x.r{r});")
            emit("    }")
    emit(f"    __subscript(int i) -> {row_type}")
    emit("    {")
    pick = row_names[-1]
    for r in range(rows - 2, -1, -1):
        pick = f"(i == {r} ? r{r} : {pick})"
    emit(f"        get {{ return {pick}; }}")
    emit("        set")
    emit("        {")
    for r, name in enumerate(row_names):
        keyword = "if" if r == 0 else "else if"
        if r == rows - 1:
            emit(f"            else {name} = newValue;")
        else:
            emit(f"            {keyword} (i == {r}) {name} = newValue;")
    emit("        }")
    emit("    }")
    emit("};")
    for op in "+-*/":
        emit(f"{m} operator{op}({m} a, {m} b)")
        emit("{")
        emit(f"    return {m}(" + ", ".join(f"a.r{r} {op} b.r{r}" for r in range(rows)) + ");")
        emit("}")
    emit(f"__prefix {m} operator-({m} a) {{ return {m}(" + ", ".join(f"-a.r{r}" for r in range(rows)) + "); }")
    emit("")


def gen_matrix_functions():
    for rows in range(2, 5):
        for inner in range(2, 5):
            for cols in range(2, 5):
                a = grad_matrix(rows, inner)
                b = grad_matrix(inner, cols)
                c = grad_matrix(rows, cols)
                emit(f"{c} mul({a} a, {b} b) {{ return {c}(" + ", ".join(f"mul(a.r{r}, b)" for r in range(rows)) + "); }")
    for rows in range(2, 5):
        for cols in range(2, 5):
            m = grad_matrix(rows, cols)
            row_vec = GRAD_TYPES[rows]
            col_vec = GRAD_TYPES[cols]
            terms = " + ".join(f"m.r{r} * v.{COMPONENTS[r]}" for r in range(rows))
            emit(f"{col_vec} mul({row_vec} v, {m} m) {{ return {terms}; }}")
            dots = ", ".join(f"dot(m.r{r}, v)" for r in range(rows))
            emit(f"{row_vec} mul({m} m, {col_vec} v) {{ return {row_vec}({dots}); }}")
            transposed = grad_matrix(cols, rows)
            columns = ", ".join(
                f"{row_vec}(" + ", ".join(f"m.r{r}.{COMPONENTS[c]}" for r in range(rows)) + ")" for c in range(cols)
            )
            emit(f"{transposed} transpose({m} m) {{ return {transposed}({columns}); }}")
    emit("")


def gen_scalar_extensions():
    emit("extension int { __init(GradFloat x) { this = int(x.value); } }")
    emit("extension uint { __init(GradFloat x) { this = uint(x.value); } }")
    emit("extension bool { __init(GradFloat x) { this = x.value != 0.0; } }")
    emit("")


def gen_textures():
    emit("struct GradTexture2D")
    emit("{")
    emit("    Texture2D tex;")
    emit("    __implicit_conversion __init(Texture2D t) { tex = t; }")
    emit("    GradFloat4 Sample(SamplerState s, GradFloat2 location)")
    emit("    {")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, location.dx, location.dy));")
    emit("    }")
    emit("    GradFloat4 SampleBias(SamplerState s, GradFloat2 location, GradFloat bias)")
    emit("    {")
    emit("        float scale = exp2(bias.value);")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, location.dx * scale, location.dy * scale));")
    emit("    }")
    emit("    GradFloat4 SampleLevel(SamplerState s, GradFloat2 location, GradFloat lod)")
    emit("    {")
    emit("        return gradSampled(tex.SampleLevel(s, location.value, lod.value));")
    emit("    }")
    emit("    GradFloat4 SampleGrad(SamplerState s, GradFloat2 location, GradFloat2 gradX, GradFloat2 gradY)")
    emit("    {")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, gradX.value, gradY.value));")
    emit("    }")
    emit("    GradFloat4 Load(int3 location) { return gradSampled(tex.Load(location)); }")
    for suffix in ("", "Red", "Green", "Blue", "Alpha"):
        emit(f"    GradFloat4 Gather{suffix}(SamplerState s, GradFloat2 location) {{ return gradSampled(tex.Gather{suffix}(s, location.value)); }}")
    emit("    void GetDimensions(out uint width, out uint height) { tex.GetDimensions(width, height); }")
    emit("    void GetDimensions(uint mip, out uint width, out uint height, out uint levels) { tex.GetDimensions(mip, width, height, levels); }")
    emit("    GradFloat CalculateLevelOfDetailUnclamped(SamplerState s, GradFloat2 location)")
    emit("    {")
    emit("        uint width, height;")
    emit("        tex.GetDimensions(width, height);")
    emit("        float2 size = float2(width, height);")
    emit("        return gradSampledScalar(log2(max(length(location.dx * size), length(location.dy * size))));")
    emit("    }")
    emit("    GradFloat CalculateLevelOfDetail(SamplerState s, GradFloat2 location)")
    emit("    {")
    emit("        uint width, height, levels;")
    emit("        tex.GetDimensions(0, width, height, levels);")
    emit("        return gradSampledScalar(clamp(CalculateLevelOfDetailUnclamped(s, location).value, 0.0, float(levels - 1)));")
    emit("    }")
    emit("};")
    emit("")

    emit("struct GradTexture2DArray")
    emit("{")
    emit("    Texture2DArray tex;")
    emit("    __implicit_conversion __init(Texture2DArray t) { tex = t; }")
    emit("    GradFloat4 Sample(SamplerState s, GradFloat3 location)")
    emit("    {")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, location.dx.xy, location.dy.xy));")
    emit("    }")
    emit("    GradFloat4 SampleBias(SamplerState s, GradFloat3 location, GradFloat bias)")
    emit("    {")
    emit("        float scale = exp2(bias.value);")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, location.dx.xy * scale, location.dy.xy * scale));")
    emit("    }")
    emit("    GradFloat4 SampleLevel(SamplerState s, GradFloat3 location, GradFloat lod)")
    emit("    {")
    emit("        return gradSampled(tex.SampleLevel(s, location.value, lod.value));")
    emit("    }")
    emit("    GradFloat4 SampleGrad(SamplerState s, GradFloat3 location, GradFloat2 gradX, GradFloat2 gradY)")
    emit("    {")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, gradX.value, gradY.value));")
    emit("    }")
    emit("    GradFloat4 Load(int4 location) { return gradSampled(tex.Load(location)); }")
    for suffix in ("", "Red", "Green", "Blue", "Alpha"):
        emit(f"    GradFloat4 Gather{suffix}(SamplerState s, GradFloat3 location) {{ return gradSampled(tex.Gather{suffix}(s, location.value)); }}")
    emit("    void GetDimensions(out uint width, out uint height, out uint elements) { tex.GetDimensions(width, height, elements); }")
    emit("    GradFloat CalculateLevelOfDetailUnclamped(SamplerState s, GradFloat3 location)")
    emit("    {")
    emit("        uint width, height, elements;")
    emit("        tex.GetDimensions(width, height, elements);")
    emit("        float2 size = float2(width, height);")
    emit("        return gradSampledScalar(log2(max(length(location.dx.xy * size), length(location.dy.xy * size))));")
    emit("    }")
    emit("    GradFloat CalculateLevelOfDetail(SamplerState s, GradFloat3 location)")
    emit("    {")
    emit("        uint width, height, elements, levels;")
    emit("        tex.GetDimensions(0, width, height, elements, levels);")
    emit("        return gradSampledScalar(clamp(CalculateLevelOfDetailUnclamped(s, location).value, 0.0, float(levels - 1)));")
    emit("    }")
    emit("};")
    emit("")

    emit("struct GradTexture3D")
    emit("{")
    emit("    Texture3D tex;")
    emit("    __implicit_conversion __init(Texture3D t) { tex = t; }")
    emit("    GradFloat4 Sample(SamplerState s, GradFloat3 location)")
    emit("    {")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, location.dx, location.dy));")
    emit("    }")
    emit("    GradFloat4 SampleBias(SamplerState s, GradFloat3 location, GradFloat bias)")
    emit("    {")
    emit("        float scale = exp2(bias.value);")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, location.dx * scale, location.dy * scale));")
    emit("    }")
    emit("    GradFloat4 SampleLevel(SamplerState s, GradFloat3 location, GradFloat lod)")
    emit("    {")
    emit("        return gradSampled(tex.SampleLevel(s, location.value, lod.value));")
    emit("    }")
    emit("    GradFloat4 SampleGrad(SamplerState s, GradFloat3 location, GradFloat3 gradX, GradFloat3 gradY)")
    emit("    {")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, gradX.value, gradY.value));")
    emit("    }")
    emit("    GradFloat4 Load(int4 location) { return gradSampled(tex.Load(location)); }")
    emit("    void GetDimensions(out uint width, out uint height, out uint depth) { tex.GetDimensions(width, height, depth); }")
    emit("    GradFloat CalculateLevelOfDetailUnclamped(SamplerState s, GradFloat3 location)")
    emit("    {")
    emit("        uint width, height, depth;")
    emit("        tex.GetDimensions(width, height, depth);")
    emit("        float3 size = float3(width, height, depth);")
    emit("        return gradSampledScalar(log2(max(length(location.dx * size), length(location.dy * size))));")
    emit("    }")
    emit("    GradFloat CalculateLevelOfDetail(SamplerState s, GradFloat3 location)")
    emit("    {")
    emit("        uint width, height, depth, levels;")
    emit("        tex.GetDimensions(0, width, height, depth, levels);")
    emit("        return gradSampledScalar(clamp(CalculateLevelOfDetailUnclamped(s, location).value, 0.0, float(levels - 1)));")
    emit("    }")
    emit("};")
    emit("")

    emit("struct GradTextureCube")
    emit("{")
    emit("    TextureCube tex;")
    emit("    __implicit_conversion __init(TextureCube t) { tex = t; }")
    emit("    GradFloat4 Sample(SamplerState s, GradFloat3 location)")
    emit("    {")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, location.dx, location.dy));")
    emit("    }")
    emit("    GradFloat4 SampleBias(SamplerState s, GradFloat3 location, GradFloat bias)")
    emit("    {")
    emit("        float scale = exp2(bias.value);")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, location.dx * scale, location.dy * scale));")
    emit("    }")
    emit("    GradFloat4 SampleLevel(SamplerState s, GradFloat3 location, GradFloat lod)")
    emit("    {")
    emit("        return gradSampled(tex.SampleLevel(s, location.value, lod.value));")
    emit("    }")
    emit("    GradFloat4 SampleGrad(SamplerState s, GradFloat3 location, GradFloat3 gradX, GradFloat3 gradY)")
    emit("    {")
    emit("        return gradSampled(tex.SampleGrad(s, location.value, gradX.value, gradY.value));")
    emit("    }")
    emit("    void GetDimensions(out uint width, out uint height) { tex.GetDimensions(width, height); }")
    emit("};")
    emit("")


def gen_world_coord():
    emit("struct GradWorldCoord")
    emit("{")
    emit("    int3 tile;")
    emit("    GradFloat3 offset;")
    emit("    __implicit_conversion __init(WorldCoord coord) { tile = coord.tile; offset = GradFloat3(coord.offset); }")
    emit("};")
    emit("")


def main():
    emit("#pragma once")
    emit("// 由 Script/GenerateGrad.py 生成, 请勿手改")
    emit("#include <Common/WorldCoordinate.slang>")
    emit("")
    emit("#if RESOLVE_DERIVATIVE_ANALYSIS")
    emit("GradFloat4 gradSampled(float4 value) { return GradFloat4.make(value, ddx(value), ddy(value)); }")
    emit("GradFloat gradSampledScalar(float value) { return GradFloat.make(value, ddx(value), ddy(value)); }")
    emit("#else")
    emit("GradFloat4 gradSampled(float4 value) { return GradFloat4.make(value, float4(0.0), float4(0.0)); }")
    emit("GradFloat gradSampledScalar(float value) { return GradFloat.make(value, 0.0, 0.0); }")
    emit("#endif")
    emit("")
    for n in range(1, 5):
        gen_vector(n)
    for n in range(1, 5):
        gen_vector_operators(n)
    for n in range(1, 5):
        gen_vector_functions(n)
    gen_cross()
    for rows in range(2, 5):
        for cols in range(2, 5):
            gen_matrix(rows, cols)
    gen_matrix_functions()
    gen_scalar_extensions()
    gen_textures()
    gen_world_coord()

    text = "\r\n".join(out) + "\r\n"
    OUTPUT_PATH.write_bytes(text.encode("utf-8"))
    print(f"wrote {OUTPUT_PATH} ({len(out)} lines)")


if __name__ == "__main__":
    main()
