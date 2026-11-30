cbuffer Frame : register(b0, space1) {
    float4x4 clipFromWorld;
};

struct Input {
    float3 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 colour : TEXCOORD2;
};

struct Output {
    float2 uv : TEXCOORD0;
    float4 colour : TEXCOORD1;
    float4 position : SV_Position;
};

// Coronas, lit polygons and particles, built in world space on the CPU.
Output main(Input input) {
    Output output;
    output.position = mul(clipFromWorld, float4(input.position, 1));
    output.uv = input.uv;
    output.colour = input.colour;
    return output;
}
