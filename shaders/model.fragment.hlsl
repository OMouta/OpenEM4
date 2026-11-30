Texture2D<float4> surface : register(t0, space2);
SamplerState surfaceSampler : register(s0, space2);

cbuffer Material : register(b0, space3) {
    float alphaCutoff;  // Texels with less alpha are discarded. 0 keeps every texel.
};

// Viewer shading only: one fixed light so shapes read. It does not reproduce the original's
// lighting or reflections. Alpha goes out for blended surfaces; opaque ones do not write it.
float4 main(float3 normal : TEXCOORD0, float2 uv : TEXCOORD1, bool front : SV_IsFrontFace) : SV_Target0 {
    const float4 color = surface.Sample(surfaceSampler, uv);
    if (color.a < alphaCutoff) discard;
    const float3 toLight = normalize(float3(0.35, -0.5, 0.8));
    // The back of a two-sided surface faces away from its normal.
    const float diffuse = saturate(dot(normalize(front ? normal : -normal), toLight));
    return float4(color.rgb * (0.5 + 0.5 * diffuse), color.a);
}
