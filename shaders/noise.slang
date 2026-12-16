// Bakes a tiling 3D value-noise texture once at start-up; fog and particle flow sample it.
import common;

float lattice(uint3 c, uint period)
{
    c %= period;
    return hash1(c.x + pcg(c.y + pcg(c.z + period)));
}

float valueNoise(float3 p, uint period)
{
    uint3 i = uint3(floor(p));
    float3 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float x00 = lerp(lattice(i, period), lattice(i + uint3(1, 0, 0), period), f.x);
    float x10 = lerp(lattice(i + uint3(0, 1, 0), period), lattice(i + uint3(1, 1, 0), period), f.x);
    float x01 = lerp(lattice(i + uint3(0, 0, 1), period), lattice(i + uint3(1, 0, 1), period), f.x);
    float x11 = lerp(lattice(i + uint3(0, 1, 1), period), lattice(i + uint3(1, 1, 1), period), f.x);
    return lerp(lerp(x00, x10, f.y), lerp(x01, x11, f.y), f.z);
}

// Divergence-free flow: curl of three offset samples of the noise.
float3 potential(float3 uvw)
{
    return float3(noiseTex.SampleLevel(uvw, 0),
                  noiseTex.SampleLevel(uvw + float3(0.31, 0.71, 0.13), 0),
                  noiseTex.SampleLevel(uvw + float3(0.77, 0.19, 0.53), 0));
}

[shader("compute")]
[numthreads(4, 4, 4)]
void flow(uint3 id: SV_DispatchThreadID)
{
    uint3 size;
    flowStore.GetDimensions(size.x, size.y, size.z);
    float3 uvw = (float3(id) + 0.5) / float3(size);
    const float e = 1.0 / 64.0;
    float3 p0 = potential(uvw);
    float3 dx = potential(uvw + float3(e, 0, 0)) - p0;
    float3 dy = potential(uvw + float3(0, e, 0)) - p0;
    float3 dz = potential(uvw + float3(0, 0, e)) - p0;
    flowStore[id] = float4(float3(dy.z - dz.y, dz.x - dx.z, dx.y - dy.x) / e, 0);
}

[shader("compute")]
[numthreads(4, 4, 4)]
void bake(uint3 id: SV_DispatchThreadID)
{
    uint3 size;
    noiseStore.GetDimensions(size.x, size.y, size.z);
    float3 uvw = (float3(id) + 0.5) / float3(size);
    float sum = 0.0, amp = 0.5;
    for (uint period = 8; period <= 64; period *= 2)
    {
        sum += amp * valueNoise(uvw * period, period);
        amp *= 0.5;
    }
    noiseStore[id] = sum / 0.9375;
}
