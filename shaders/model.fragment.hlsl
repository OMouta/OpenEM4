Texture2D<float4> surface : register(t0, space2);
SamplerState surfaceSampler : register(s0, space2);

// Viewer shading only: one fixed light so shapes read, and texels under half alpha cut out so
// foliage has holes. It does not reproduce the original's lighting or its material flags.
float4 main(float3 normal : TEXCOORD0, float2 uv : TEXCOORD1) : SV_Target0 {
    const float4 color = surface.Sample(surfaceSampler, uv);
    if (color.a < 0.5) discard;
    const float3 toLight = normalize(float3(0.35, -0.5, 0.8));
    const float diffuse = saturate(dot(normalize(normal), toLight));
    return float4(color.rgb * (0.5 + 0.5 * diffuse), 1);
}
