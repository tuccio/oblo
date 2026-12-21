// NOTE: Not wired in visibility_pass.cpp yet — Slang 2026.23.1 emits `Flat` without
// `PerPrimitiveEXT` on fragment inputs (https://github.com/shader-slang/slang/issues/7019).
// visibility_pass.cpp currently pairs visibility_pass.mesh.slang with visibility_pass.frag (GLSL).
struct mesh_primitive
{
    nointerpolation [[vk::location(0)]] uint2 visibilityBufferData;
};

[shader("fragment")]
uint2 main(mesh_primitive prim) : SV_Target0
{
    return prim.visibilityBufferData;
}
