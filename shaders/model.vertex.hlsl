struct Input {
    float3 position : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    // Per instance, by columns: clip from model, multiplied on the CPU, and world from model's rotation.
    float4 clip0 : TEXCOORD3;
    float4 clip1 : TEXCOORD4;
    float4 clip2 : TEXCOORD5;
    float4 clip3 : TEXCOORD6;
    float3 world0 : TEXCOORD7;
    float3 world1 : TEXCOORD8;
    float3 world2 : TEXCOORD9;
};

struct Output {
    float3 normal : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 position : SV_Position;
};

Output main(Input input) {
    Output output;
    // Matrices are built from rows, so these take the columns back.
    const float4x4 clipFromModel = transpose(float4x4(input.clip0, input.clip1, input.clip2, input.clip3));
    const float3x3 worldFromModel = transpose(float3x3(input.world0, input.world1, input.world2));
    output.position = mul(clipFromModel, float4(input.position, 1));
    output.normal = mul(worldFromModel, input.normal);
    output.uv = input.uv;
    return output;
}
