struct Vertex {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

Vertex main(uint id : SV_VertexID) {
    const float2 positions[3] = {float2(-0.8, -0.7), float2(0.8, -0.7), float2(0, 0.8)};
    const float2 coords[3] = {float2(0, 1), float2(1, 1), float2(0.5, 0)};
    Vertex v;
    v.position = float4(positions[id], 0, 1);
    v.uv = coords[id];
    return v;
}
