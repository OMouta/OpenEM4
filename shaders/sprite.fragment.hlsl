Texture2D<float4> sprite : register(t0, space2);
SamplerState spriteSampler : register(s0, space2);

// Unlit: the texture times the vertex colour. The pipeline adds it or mixes it by alpha.
float4 main(float2 uv : TEXCOORD0, float4 colour : TEXCOORD1) : SV_Target0 {
    return sprite.Sample(spriteSampler, uv) * colour;
}
