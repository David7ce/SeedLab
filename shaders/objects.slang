// Deterministic charged-object step in the unified effective-field model (seed v6).
// Mirrors synthesis::updateObjects in src/synthesis/shallow.cpp.
struct ObjectParams
{
    float4 p0; // dt, gravity, water level, object count
    float4 p1; // wind x, wind y, wind z, wind gust
    float4 p2; // wind period, electric xyz
    float4 p3; // magnetic xyz, object drag
    float4 p4; // shallow grid, domain size, center x, center z
    float4 p5; // boundary (0 periodic / 1 closed), reserved...
};

struct SimObject
{
    float4 a; // position xyz, radius
    float4 b; // velocity xyz, charge
    float4 c; // mass, active, splash, reserved
};

struct SimCell
{
    float eta;
    float u;
    float v;
    float pad;
    float height;
    float sediment;
    float pad1;
    float pad2;
};

[[vk::binding(0)]] ConstantBuffer<ObjectParams> P;
[[vk::binding(1)]] StructuredBuffer<SimObject> objectsIn;
[[vk::binding(2)]] RWStructuredBuffer<SimObject> objectsOut;
[[vk::binding(3)]] StructuredBuffer<SimCell> shallowState;

struct Push
{
    float time;
};
[[vk::push_constant]] Push push;

int wrapIndex(int x, int n, bool periodic)
{
    if (periodic)
    {
        x = x % n;
        if (x < 0)
            x += n;
        return x;
    }
    return clamp(x, 0, n - 1);
}

float sampleEta(float x, float z)
{
    int n = int(P.p4.x + 0.5);
    if (n <= 0)
        return 0.0;
    float domain = P.p4.y;
    float halfDomain = domain * 0.5;
    float cx = P.p4.z;
    float cz = P.p4.w;
    bool periodic = P.p5.x < 0.5;
    if (!periodic)
    {
        if (x < cx - halfDomain || x > cx + halfDomain || z < cz - halfDomain || z > cz + halfDomain)
            return 0.0;
    }
    float invDx = float(n) / domain;
    float gx = (x - (cx - halfDomain)) * invDx - 0.5;
    float gz = (z - (cz - halfDomain)) * invDx - 0.5;
    float fx0 = floor(gx);
    float fz0 = floor(gz);
    int i0 = int(fx0);
    int j0 = int(fz0);
    float fx = gx - fx0;
    float fz = gz - fz0;
    int iA = wrapIndex(i0, n, periodic);
    int iB = wrapIndex(i0 + 1, n, periodic);
    int jA = wrapIndex(j0, n, periodic);
    int jB = wrapIndex(j0 + 1, n, periodic);
    float e00 = shallowState[jA * n + iA].eta;
    float e10 = shallowState[jA * n + iB].eta;
    float e01 = shallowState[jB * n + iA].eta;
    float e11 = shallowState[jB * n + iB].eta;
    return lerp(lerp(e00, e10, fx), lerp(e01, e11, fx), fz);
}

[shader("compute")]
[numthreads(8, 1, 1)]
void simulate(uint3 tid : SV_DispatchThreadID)
{
    uint i = tid.x;
    uint count = uint(P.p0.w + 0.5);
    if (i >= count)
        return;

    SimObject src = objectsIn[i];
    SimObject dst = src;
    dst.c.z = 0.0; // splash only for the current step
    if (src.c.y < 0.5)
    {
        objectsOut[i] = dst;
        return;
    }

    float dt = P.p0.x;
    float gravity = P.p0.y;
    float waterLevel = P.p0.z;
    float gust = 1.0 + P.p1.w * sin(6.2831853 * push.time / P.p2.x);
    float3 windEff = P.p1.xyz * gust;
    float3 eField = P.p2.yzw;
    float3 bField = P.p3.xyz;
    float objectDrag = P.p3.w;

    float3 pos = src.a.xyz;
    float radius = src.a.w;
    float3 vel = src.b.xyz;
    float charge = src.b.w;
    float mass = src.c.x;

    float3 accel = float3(0.0, -gravity, 0.0);
    accel += (windEff - vel) * objectDrag;
    float3 lorentz = eField + cross(vel, bField);
    accel += lorentz * (charge / mass);

    for (uint j = 0; j < count; ++j)
    {
        if (j == i)
            continue;
        SimObject other = objectsIn[j];
        if (other.c.y < 0.5)
            continue;
        float3 diff = pos - other.a.xyz;
        float soft = radius + other.a.w + 0.5;
        float r2 = dot(diff, diff) + soft * soft;
        float inv = 1.0 / (r2 * sqrt(r2));
        accel += diff * (1.0 * charge * other.b.w * inv / mass);
    }

    float3 vNew = vel + accel * dt;
    float3 pNew = pos + vNew * dt;
    float surface = waterLevel + sampleEta(pNew.x, pNew.z);
    if (pNew.y - radius <= surface)
    {
        float speedH = sqrt(vNew.x * vNew.x + vNew.z * vNew.z);
        float impact = max(0.0, -vNew.y) + 0.25 * speedH;
        dst.a = float4(pNew.x, surface + radius, pNew.z, radius);
        dst.b = float4(0.0, 0.0, 0.0, charge);
        dst.c = float4(mass, 0.0, clamp(mass * impact * 0.12, 0.0, 8.0), 0.0);
    }
    else
    {
        dst.a = float4(pNew, radius);
        dst.b = float4(vNew, charge);
        dst.c = float4(mass, 1.0, 0.0, 0.0);
    }
    objectsOut[i] = dst;
}
