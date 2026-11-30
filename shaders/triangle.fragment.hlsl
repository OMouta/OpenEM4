Texture2D<float4> surface : register(t0, space2);
SamplerState nearestSampler : register(s0, space2);

float4 main(float2 uv : TEXCOORD0) : SV_Target0 {
    return surface.Sample(nearestSampler, uv);
}
