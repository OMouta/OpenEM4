cbuffer Draw : register(b0, space1) {
    float4x4 clipFromModel;
    float4x4 worldFromModel;
};

struct Input {
    float3 position : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
};

struct Output {
    float3 normal : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 position : SV_Position;
};

Output main(Input input) {
    Output output;
    output.position = mul(clipFromModel, float4(input.position, 1));
    output.normal = mul((float3x3)worldFromModel, input.normal);
    output.uv = input.uv;
    return output;
}
