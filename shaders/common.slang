// Shared state and deterministic hashing. Mirrors synthesis::SceneUniforms in src/synthesis/landscape.hpp.
module common;

public struct Globals
{
    public float4 camPos;     // xyz = eye, w = tan(fov / 2)
    public float4 camRight;   // xyz = right, w = aspect
    public float4 camUp;      // xyz = up, w = exposure
    public float4 camFwd;     // xyz = forward, w = time (seconds)
    public float4 sunDir;     // xyz = direction to sun, w = intensity
    public float4 sunColor;   // rgb, w = ambient
    public float4 skyZenith;  // rgb, w = fog density
    public float4 skyHorizon; // rgb, w = fog height falloff
    public float4 terrainA;   // amplitude, base frequency, lacunarity, gain
    public float4 terrainB;   // ridge mix, warp, water level, water enabled
    public float4 cloudsA;    // clouds enabled, coverage, scale, speed
    public float4 cloudsB;    // clouds height, opacity, water speed, object count (v6)
    public float4 waterA;     // water model (0 flat/1 spectral/2 shallow), wave count, amplitude, wavelength min
    public float4 waterB;     // wavelength max, wind direction deg, spread deg, depth
    public float4 shallowA;   // grid, domain_size, center_x, center_z
    public float4 shallowB;   // depth, damping, boundary (0 periodic/1 closed), v11 erosion render flag
    public float4 misc;       // width, height, max steps, shadow steps
    public uint4 info;        // seed, octaves, AA samples, ecosystem id
    public float4 opticsA;    // v7 optics enabled (0/1), absorption.r, absorption.g, absorption.b
    public float4 opticsB;    // v7 ior, fresnel F0, reserved, reserved
    public float4 worldA;     // v8 op count, cloud darkness, precipitation kind (0 none/1 rain/2 hail/3 snow), intensity
    public float4 worldB;     // v8 precipitation rate, slant, fall speed, reserved
    public float4 geomA;      // v9 geometry count, bounds center xyz
    public float4 geomB;      // v9 bounds radius, reserved xyz
#if SEEDLAB_HEIGHT_CACHE
    public float4 heightCache; // v13 fast cache: originX, originZ, cellSize, enabled (0/1)
#endif
};

#if SEEDLAB_WORLD
public struct WorldOp
{
    public float4 a; // type (0 valley, 1 volcano, 2 river, 3 snow, 4 glacier, 5 clouds, 6 precip), params...
    public float4 b; // params...
    public float4 c; // reserved
};
#endif

#if SEEDLAB_GEOMETRY
public struct GeomShape
{
    public float4 a; // kind, combine, sides, reserved
    public float4 b; // center xyz, radius
    public float4 c; // radii/size/top_radius/height/minorRadius/thickness...
    public float4 d; // v12 rotation xyz (deg), orbit radius
    public float4 e; // v12 spin xyz (deg/s), orbit speed (deg/s)
    public float4 f; // v12 orbit center xyz, orbit phase (deg)
};
#endif

public struct SimObject
{
    public float4 a; // position xyz, radius
    public float4 b; // velocity xyz, charge
    public float4 c; // mass, active, splash, reserved
};

public struct Wave
{
    public float kx;
    public float kz;
    public float amplitude;
    public float omega;
    public float phase;
    public float pad0;
    public float pad1;
    public float pad2;
};

public struct SimCell
{
    public float eta;
    public float u;
    public float v;
    public float pad;
    public float height;   // v11 erosion terrain height delta
    public float sediment; // v11 suspended sediment equivalent height
    public float pad1;
    public float pad2;
};

[[vk::binding(0)]] public ConstantBuffer<Globals> G;
[[vk::binding(1)]] public RWTexture2D<float4> outputImage;
[[vk::binding(2)]] public StructuredBuffer<Wave> waves;
[[vk::binding(3)]] public StructuredBuffer<SimCell> simState;
[[vk::binding(4)]] public StructuredBuffer<SimObject> simObjects;
#if SEEDLAB_WORLD
[[vk::binding(5)]] public StructuredBuffer<WorldOp> worldOps;
#endif
#if SEEDLAB_GEOMETRY
[[vk::binding(6)]] public StructuredBuffer<GeomShape> geomShapes;
#endif
#if SEEDLAB_HEIGHT_CACHE
[[vk::binding(7)]] public StructuredBuffer<float> heightCache;
#endif

public uint pcg(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

public float hash1(uint n)
{
    return float(pcg(n) >> 8) / 16777216.0;
}

public float hash2(int x, int z, uint seed)
{
    uint h = uint(x) * 374761393u + uint(z) * 668265263u + seed * 1442695041u;
    return float(pcg(h) >> 8) / 16777216.0;
}

// Value noise with quintic interpolation, identical to synthesis::valueNoise in C++.
public float valueNoise(float x, float z, uint seed)
{
    float fx = floor(x);
    float fz = floor(z);
    int ix = int(fx);
    int iz = int(fz);
    float tx = x - fx;
    float tz = z - fz;
    float ux = tx * tx * tx * (tx * (tx * 6.0 - 15.0) + 10.0);
    float uz = tz * tz * tz * (tz * (tz * 6.0 - 15.0) + 10.0);
    // Compute the hash base once; corner hashes are bit-identical wrapping-uint additions.
    uint base = uint(ix) * 374761393u + uint(iz) * 668265263u + seed * 1442695041u;
    float a = float(pcg(base) >> 8) / 16777216.0;
    float b = float(pcg(base + 374761393u) >> 8) / 16777216.0;
    float c = float(pcg(base + 668265263u) >> 8) / 16777216.0;
    float d = float(pcg(base + 374761393u + 668265263u) >> 8) / 16777216.0;
    return lerp(lerp(a, b, ux), lerp(c, d, ux), uz);
}
