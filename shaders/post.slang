// Composite (scene + fog + particles), bloom pyramid and tone mapping.
import common;

struct Push { uint level; };
[[vk::push_constant]] Push push;

float3 combined(uint2 px)
{
    float2 uv = (float2(px) + 0.5) / G.screen.xy;
    float4 fog = volumeTex.SampleLevel(uv, 0);
    uint base = (px.y * uint(G.screen.x) + px.x) * 3u;
    float3 dust = float3(accum[base], accum[base + 1], accum[base + 2]) / 256.0;
    return sceneImage[px].rgb * fog.a + fog.rgb + dust;
}

// Level 0: bright parts of the full image at half size. Level n: 2x2 box of the level above.
[shader("compute")]
[numthreads(8, 8, 1)]
void down(uint3 id: SV_DispatchThreadID)
{
    uint2 size;
    bloomStore[push.level].GetDimensions(size.x, size.y);
    if (any(id.xy >= size))
        return;
    float3 sum = float3(0);
    if (push.level == 0)
    {
        uint2 limit = uint2(G.screen.xy) - 1;
        for (uint i = 0; i < 4; ++i)
        {
            float3 c = combined(min(id.xy * 2 + uint2(i & 1, i >> 1), limit));
            sum += c * smoothstep(0.55, 1.6, max(c.r, max(c.g, c.b)));
        }
        sum *= 0.25;
    }
    else
    {
        float2 uv = (float2(id.xy) + 0.5) / float2(size);
        float2 texel = 0.5 / float2(size);
        for (uint i = 0; i < 4; ++i)
            sum += bloomTex[push.level - 1].SampleLevel(uv + texel * (float2(i & 1, i >> 1) * 2.0 - 1.0), 0).rgb;
        sum *= 0.25;
    }
    bloomStore[push.level][id.xy] = float4(sum, 1);
}

// Adds the next smaller level, blurred by a tent filter, onto this one.
[shader("compute")]
[numthreads(8, 8, 1)]
void up(uint3 id: SV_DispatchThreadID)
{
    uint2 size;
    bloomStore[push.level].GetDimensions(size.x, size.y);
    if (any(id.xy >= size))
        return;
    float2 uv = (float2(id.xy) + 0.5) / float2(size);
    float2 o = 1.0 / float2(size);
    float3 sum = float3(0);
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            sum += bloomTex[push.level + 1].SampleLevel(uv + o * float2(x, y), 0).rgb * float((2 - abs(x)) * (2 - abs(y)));
    bloomStore[push.level][id.xy] += float4(sum / 16.0, 0);
}

float3 aces(float3 x) { return saturate(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14)); }

[shader("compute")]
[numthreads(8, 8, 1)]
void composite(uint3 id: SV_DispatchThreadID)
{
    if (any(id.xy >= uint2(G.screen.xy)))
        return;
    float2 uv = (float2(id.xy) + 0.5) / G.screen.xy;
    float3 color = combined(id.xy) + bloomTex[0].SampleLevel(uv, 0).rgb * 0.22;
    float2 centred = uv - 0.5;
    color *= 1.0 - 0.55 * dot(centred, centred);
    color = aces(color * (0.9 + 0.12 * G.audio.x));
    color = pow(color, float3(1.0 / 2.2));
    color += (hash1(id.x + pcg(id.y + pcg(G.counts.y))) - 0.5) / 255.0; // dither
    outputImage[id.xy] = float4(color, 1);
}
