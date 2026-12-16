// Shared by every pass: one descriptor set, one uniform block. Mirrors src/renderer.hpp.
module common;

public struct Globals
{
    public float4 camPos;   // xyz, w = tan(fov/2)
    public float4 camRight; // xyz, w = aspect
    public float4 camUp;    // xyz, w = time (s)
    public float4 camFwd;   // xyz, w = frame delta (s)
    public float4 screen;   // width, height, volumeWidth, volumeHeight
    public float4 audio;    // kick, snare, hat, bass envelopes (0..1)
    public float4 music;    // beat, bar, section (0..3), energy (0..1)
    public uint4 counts;    // particles, frame, volume steps, march steps
};

public struct Particle
{
    public float4 posLife; // xyz, life (s)
    public float4 velSeed; // xyz, seed (0..1)
};

[[vk::binding(0)]] public ConstantBuffer<Globals> G;
[[vk::binding(1)]] public RWStructuredBuffer<Particle> particles;
[[vk::binding(2)]] public RWStructuredBuffer<uint> accum;          // width*height*3, 8.8 fixed point
[[vk::binding(3)]] public RWTexture2D<float4> sceneImage;          // rgb = HDR, a = ray distance
[[vk::binding(4)]] public RWTexture2D<float4> volumeImage;         // rgb = in-scatter, a = transmittance
[[vk::binding(5)]] public RWTexture3D<float> noiseStore;
[[vk::binding(6)]] public Sampler3D<float> noiseTex;
[[vk::binding(7)]] public RWTexture2D<float4> bloomStore[6];
[[vk::binding(8)]] public Sampler2D<float4> bloomTex[6];
[[vk::binding(9)]] public RWTexture2D<float4> outputImage;
[[vk::binding(10)]] public Sampler2D<float4> volumeTex;
[[vk::binding(11)]] public Sampler2D<float4> sceneTex;
[[vk::binding(12)]] public RWTexture2D<float> startImage;           // 1/8 res: safe ray start distance
[[vk::binding(13)]] public RWTexture3D<float4> flowStore;
[[vk::binding(14)]] public Sampler3D<float4> flowTex;              // curl of the noise, baked once

public static const float PI = 3.14159265;
public static const float SHELL_RADIUS = 2.1;

public uint pcg(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

public float hash1(uint v) { return float(pcg(v) >> 8) / 16777216.0; }

public float3 cameraRay(float2 uv)
{
    float2 ndc = uv * 2.0 - 1.0;
    return normalize(G.camFwd.xyz + G.camRight.xyz * (ndc.x * G.camPos.w * G.camRight.w)
                     - G.camUp.xyz * (ndc.y * G.camPos.w));
}

public float3 palette(float t)
{
    return 0.55 + 0.45 * cos(2.0 * PI * (t + float3(0.0, 0.28, 0.55)));
}

// Colour of the core, the key light: it moves through the palette with the song.
public float3 coreColor()
{
    float base = G.music.z < 0.5 ? 0.55 : G.music.z < 1.5 ? 0.72 : G.music.z < 2.5 ? 0.02 : 0.42;
    return palette(base + 0.04 * sin(G.camUp.w * 0.21));
}

public float coreIntensity() { return 0.55 + 1.6 * G.audio.x + 0.5 * G.music.w; }

public float2x2 rot2(float a)
{
    float s = sin(a), c = cos(a);
    return float2x2(c, -s, s, c);
}

public float gyroid(float3 p) { return dot(sin(p), cos(p.yzx)); }

// Openings of the shell: > 0 where there is matter. Used by the SDF and by the light shafts.
public float shellPattern(float3 dir)
{
    float t = G.camUp.w;
    float3 q = dir * SHELL_RADIUS * 3.6;
    q.xz = mul(rot2(t * 0.17), q.xz);
    q.xy = mul(rot2(t * 0.11), q.xy);
    return 0.35 - abs(gyroid(q) + 0.25 * sin(t * 0.4));
}
