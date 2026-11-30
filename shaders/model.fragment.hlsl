Texture2D<float4> surface : register(t0, space2);
SamplerState surfaceSampler : register(s0, space2);

// Viewer shading only: one fixed light so shapes read. It does not reproduce the original's lighting.
float4 main(float3 normal : TEXCOORD0, float2 uv : TEXCOORD1) : SV_Target0 {
    const float3 toLight = normalize(float3(0.35, -0.5, 0.8));
    const float diffuse = saturate(dot(normalize(normal), toLight));
    const float3 color = surface.Sample(surfaceSampler, uv).rgb;
    return float4(color * (0.5 + 0.5 * diffuse), 1);
}
