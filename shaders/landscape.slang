// Procedural landscape: ray-marched fBm heightfield, sky, sun, fog and water.
// Every operation mirrors the CPU reference in src/synthesis/landscape.cpp.
import common;

static const float MAX_RAY_DISTANCE = 900.0;
static const float SUN_SHADOW_DISTANCE = 160.0;
static const float NORMAL_EPSILON = 0.2;
static const int MARCH_REFINE_STEPS = 8;

float terrainHeight(float x, float z)
{
    float amp = G.terrainA.x;
    float freq = G.terrainA.y;
    float lac = G.terrainA.z;
    float gain = G.terrainA.w;
    float ridge = G.terrainB.x;
    float warp = G.terrainB.y;
    uint seed = G.info.x;
    int octaves = int(G.info.y);

    float u = x * freq;
    float v = z * freq;
    if (warp > 0.0)
    {
        float wu = valueNoise(u * 0.5 + 11.3, v * 0.5 - 7.1, seed + 17u) - 0.5;
        float wv = valueNoise(u * 0.5 - 5.7, v * 0.5 + 3.9, seed + 29u) - 0.5;
        u += warp * wu * 2.0;
        v += warp * wv * 2.0;
    }

    float sum = 0.0;
    float amplitudeSum = 0.0;
    float a = 1.0;
    for (int i = 0; i < octaves; ++i)
    {
        float n = valueNoise(u, v, seed + uint(i) * 101u);
        float ridged = 1.0 - abs(2.0 * n - 1.0);
        n = lerp(n, ridged, ridge);
        sum += a * n;
        amplitudeSum += a;
        u = u * lac + 17.3;
        v = v * lac - 9.1;
        a *= gain;
    }
    return (sum / amplitudeSum - 0.35) * amp;
}

float3 terrainNormal(float x, float z, float eps)
{
    float hL = terrainHeight(x - eps, z);
    float hR = terrainHeight(x + eps, z);
    float hD = terrainHeight(x, z - eps);
    float hU = terrainHeight(x, z + eps);
    return normalize(float3(hL - hR, 2.0 * eps, hD - hU));
}

float3 skyColor(float3 dir)
{
    float up = saturate(dir.y);
    float3 sky = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, pow(up, 0.35));
    float sd = max(dot(dir, G.sunDir.xyz), 0.0);
    float3 sun = G.sunColor.rgb * G.sunDir.w;
    sky = sky + sun * (pow(sd, 16.0) * 0.14 + pow(sd, 180.0) * 0.38);
    float disk = smoothstep(0.99955, 0.99985, sd);
    sky = sky + sun * (disk * 2.0);
    if (dir.y < 0.0)
    {
        float below = saturate(-dir.y * 4.0);
        sky = lerp(sky, G.skyHorizon.rgb * 0.55, below);
    }
    return sky;
}

float shadowVisibility(float3 p, float3 sunDir, int shadowSteps, float maxHeight)
{
    if (shadowSteps == 0)
        return 1.0;
    if (sunDir.y <= 0.0)
        return 0.0;
    float stepLen = SUN_SHADOW_DISTANCE / float(shadowSteps);
    float dist = 0.75;
    float visibility = 1.0;
    for (int i = 0; i < shadowSteps; ++i)
    {
        float3 q = p + sunDir * dist;
        if (q.y > maxHeight)
            break;
        float h = terrainHeight(q.x, q.z);
        float clearance = q.y - h;
        if (clearance < 0.0)
        {
            visibility = 0.0;
            break;
        }
        visibility = min(visibility, saturate(clearance * 8.0 / dist));
        dist += stepLen;
    }
    return visibility;
}

float3 shadeTerrain(float3 p, float maxHeight)
{
    float3 n = terrainNormal(p.x, p.z, NORMAL_EPSILON);
    float slope = 1.0 - n.y;
    uint seed = G.info.x;
    float variation = valueNoise(p.x * 0.12, p.z * 0.12, seed + 53u) - 0.5;
    float rockMix = smoothstep(0.18, 0.55, slope + 0.15 * variation);
    float snowLine = 0.36 * G.terrainA.x;
    float snowMix = smoothstep(snowLine, snowLine + 6.0, p.y - slope * 10.0 + variation * 2.0);

    float3 albedo = lerp(float3(0.18, 0.26, 0.13), float3(0.27, 0.23, 0.19), rockMix);
    albedo = lerp(albedo, float3(0.86, 0.89, 0.93), snowMix);
    if (G.terrainB.w > 0.5)
    {
        float shore = 1.0 - smoothstep(G.terrainB.z, G.terrainB.z + 2.5, p.y);
        albedo = lerp(albedo, float3(0.45, 0.40, 0.30), 0.6 * shore);
    }

    float3 sunDir = G.sunDir.xyz;
    float ndl = max(dot(n, sunDir), 0.0);
    float visibility = shadowVisibility(p, sunDir, int(G.misc.w), maxHeight);
    float3 ambient = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, 0.5) * G.sunColor.w;
    float3 direct = G.sunColor.rgb * (G.sunDir.w * ndl * visibility);
    return albedo * (ambient + direct);
}

float3 shadeWater(float3 p, float3 rd)
{
    uint seed = G.info.x;
    float rippleScale = 0.35;
    float n0 = valueNoise(p.x * rippleScale, p.z * rippleScale, seed + 91u);
    float nx = valueNoise((p.x + 0.5) * rippleScale, p.z * rippleScale, seed + 91u) - n0;
    float nz = valueNoise(p.x * rippleScale, (p.z + 0.5) * rippleScale, seed + 91u) - n0;
    float3 wn = normalize(float3(-nx * 2.0, 1.0, -nz * 2.0));

    float dn = dot(rd, wn);
    float3 reflDir = rd - wn * (2.0 * dn);
    if (reflDir.y < 0.03)
        reflDir.y = 0.03;
    reflDir = normalize(reflDir);

    float3 reflected = skyColor(reflDir) * float3(0.45, 0.60, 0.78);
    float cosI = max(-dn, 0.0);
    float fresnel = 0.03 + 0.55 * pow(1.0 - cosI, 5.0);
    float3 ambient = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, 0.5) * G.sunColor.w;
    float3 deep = float3(0.012, 0.055, 0.075) * (ambient + G.sunColor.rgb * (G.sunDir.w * 0.35));
    float3 color = lerp(deep, reflected, fresnel);
    float spec = pow(max(dot(reflDir, G.sunDir.xyz), 0.0), 350.0) * 2.5 * G.sunDir.w;
    color = color + G.sunColor.rgb * spec;
    return color;
}

float3 applyFog(float3 color, float3 rd, float dist, float height)
{
    if (G.skyZenith.w <= 0.0)
        return color;
    float optical = G.skyZenith.w * dist * exp(-G.skyHorizon.w * max(height, 0.0));
    float fog = saturate(1.0 - exp(-optical));
    float3 fogDir = normalize(float3(rd.x, 0.03, rd.z));
    float3 fogColor = skyColor(fogDir);
    return lerp(color, fogColor, fog);
}

bool intersectTerrain(float3 ro, float3 rd, int maxSteps, float minH, float maxH, out float tHit)
{
    float tStart = 0.0;
    float tEnd = 0.0;
    if (ro.y > maxH)
    {
        if (rd.y >= -1e-6)
            return false;
        tStart = (maxH - ro.y) / rd.y;
        tEnd = (minH - ro.y) / rd.y;
    }
    else if (ro.y < minH)
    {
        return false;
    }
    else if (rd.y > 1e-6)
    {
        tEnd = (maxH - ro.y) / rd.y;
    }
    else if (rd.y < -1e-6)
    {
        tEnd = (minH - ro.y) / rd.y;
    }
    else
    {
        tEnd = MAX_RAY_DISTANCE;
    }
    if (tStart < 0.0)
        tStart = 0.0;
    if (tEnd > MAX_RAY_DISTANCE)
        tEnd = MAX_RAY_DISTANCE;
    if (tEnd <= tStart)
        return false;

    float span = tEnd - tStart;
    float maxLeap = max(span * 0.06, 1e-4);
    float3 startPoint = ro + rd * tStart;
    float lowerD = startPoint.y - terrainHeight(startPoint.x, startPoint.z);
    if (lowerD <= 0.0)
    {
        tHit = tStart;
        return true;
    }
    float t = tStart;
    // Same adaptive stepping as the CPU reference: bank unused iterations high above
    // the terrain, then spend them on smaller steps near the surface.
    for (int i = 0; i < maxSteps; ++i)
    {
        float remainingSteps = float(maxSteps - i);
        float required = (tEnd - t) / remainingSteps;
        float desired = lowerD * 0.6;
        float dt = max(required, min(desired, maxLeap));
        float nextT = t + dt;
        if (nextT > tEnd)
            nextT = tEnd;
        float3 p = ro + rd * nextT;
        float d = p.y - terrainHeight(p.x, p.z);
        if (d <= 0.0)
        {
            float a = t;
            float b = nextT;
            for (int j = 0; j < MARCH_REFINE_STEPS; ++j)
            {
                float m = 0.5 * (a + b);
                float3 q = ro + rd * m;
                float dm = q.y - terrainHeight(q.x, q.z);
                if (dm > 0.0)
                    a = m;
                else
                    b = m;
            }
            tHit = 0.5 * (a + b);
            return true;
        }
        lowerD = d;
        t = nextT;
        if (t >= tEnd)
            break;
    }
    return false;
}

float acesChannel(float x)
{
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float3 displayColor(float3 linearColor, float exposure)
{
    float3 x = linearColor * exposure;
    float3 mapped = float3(acesChannel(x.x), acesChannel(x.y), acesChannel(x.z));
    float invGamma = 1.0 / 2.2;
    return float3(pow(mapped.x, invGamma), pow(mapped.y, invGamma), pow(mapped.z, invGamma));
}

float3 shadeLinear(float2 pixelPos, uint2 size)
{
    float2 uv = pixelPos / float2(size);
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float3 ro = G.camPos.xyz;
    float3 rd = normalize(G.camFwd.xyz + G.camRight.xyz * (ndc.x * G.camPos.w * G.camRight.w)
                          + G.camUp.xyz * (ndc.y * G.camPos.w));

    float minH = -0.35 * G.terrainA.x - 0.01;
    float maxH = 0.65 * G.terrainA.x + 0.01;
    float tHit = 0.0;
    bool hit = intersectTerrain(ro, rd, int(G.misc.z), minH, maxH, tHit);

    float tWater = 1e30;
    bool waterHit = false;
    if (G.terrainB.w > 0.5 && rd.y < -1e-6)
    {
        float tw = (G.terrainB.z - ro.y) / rd.y;
        if (tw > 0.0 && tw < MAX_RAY_DISTANCE)
        {
            tWater = tw;
            waterHit = true;
        }
    }

    float3 color;
    if (waterHit && (!hit || tWater < tHit))
    {
        float3 p = ro + rd * tWater;
        color = shadeWater(p, rd);
        color = applyFog(color, rd, tWater, p.y);
    }
    else if (hit)
    {
        float3 p = ro + rd * tHit;
        color = shadeTerrain(p, maxH);
        color = applyFog(color, rd, tHit, p.y);
    }
    else
    {
        color = skyColor(rd);
    }
    return color;
}

// Same R2 + per-pixel Cranley-Patterson rotation as synthesis::sampleOffset in C++.
void sampleOffset(uint2 px, uint width, uint sample, uint samples, out float ox, out float oy)
{
    if (samples <= 1)
    {
        ox = 0.5;
        oy = 0.5;
        return;
    }
    uint pixel = px.x + px.y * width;
    float jx = hash1(pixel * 2u + 1u);
    float jy = hash1(pixel * 2u + 2u);
    float rx = frac(0.5 + float(sample) * 0.7548776662466927);
    float ry = frac(0.5 + float(sample) * 0.5698402909980532);
    ox = frac(rx + jx);
    oy = frac(ry + jy);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint2 size = uint2(uint(G.misc.x), uint(G.misc.y));
    if (id.x >= size.x || id.y >= size.y)
        return;

    uint samples = max(G.info.z, 1u);
    float3 sum = float3(0.0);
    for (uint s = 0; s < samples; ++s)
    {
        float ox, oy;
        sampleOffset(id.xy, size.x, s, samples, ox, oy);
        sum += shadeLinear(float2(id.xy) + float2(ox, oy), size);
    }
    float3 color = displayColor(sum / float(samples), G.camUp.w);
    outputImage[id.xy] = float4(color, 1.0);
}
