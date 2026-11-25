cbuffer Params : register(b0)
{
    uint gWidth;
    uint gHeight;
    uint gPad0;
    uint gPad1;
};

Texture2D<float4> gSrc : register(t0);
RWTexture2D<unorm float> gDst : register(u0);
SamplerState gLinear : register(s0);

[numthreads(16, 4, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gWidth || id.y >= gHeight)
    {
        return;
    }

    float acc = 0.0;
    [unroll]
    for (uint dy = 0; dy < 6; ++dy)
    {
        [unroll]
        for (uint dx = 0; dx < 6; ++dx)
        {
            const float u = (float(id.x) + (float(dx) + 0.5) / 6.0) / float(gWidth);
            const float v = (float(id.y) + (float(dy) + 0.5) / 6.0) / float(gHeight);
            const float3 c = gSrc.SampleLevel(gLinear, float2(u, v), 0.0).rgb;
            acc += dot(c, float3(0.2126, 0.7152, 0.0722));
        }
    }
    gDst[id.xy] = acc / 36.0;
}
