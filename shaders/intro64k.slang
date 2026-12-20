// SeedLab 64K Intro: compact standalone Slang compute shader (no common.slang import).
// A single deterministic volcanic-island scene with ray-marched fBm terrain, water, sun, clouds and lava.
struct IntroGlobals
{
    float4 timeRes; // x = time (s), y/z = width/height, w = unused
};

[[vk::binding(0)]] ConstantBuffer<IntroGlobals> G;
[[vk::binding(1)]] RWTexture2D<float4> outputImage;

uint pcg(uint v)
{
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float hash1(uint n)
{
    return float(pcg(n) >> 8) / 16777216.0;
}

float vnoise(float x, float z, uint seed)
{
    float fx = floor(x);
    float fz = floor(z);
    int ix = int(fx);
    int iz = int(fz);
    float tx = x - fx;
    float tz = z - fz;
    float ux = tx * tx * tx * (tx * (tx * 6.0 - 15.0) + 10.0);
    float uz = tz * tz * tz * (tz * (tz * 6.0 - 15.0) + 10.0);
    uint base = uint(ix) * 374761393u + uint(iz) * 668265263u + seed * 1442695041u;
    float a = float(pcg(base) >> 8) / 16777216.0;
    float b = float(pcg(base + 374761393u) >> 8) / 16777216.0;
    float c = float(pcg(base + 668265263u) >> 8) / 16777216.0;
    float d = float(pcg(base + 374761393u + 668265263u) >> 8) / 16777216.0;
    return lerp(lerp(a, b, ux), lerp(c, d, ux), uz);
}

float terrainHeight(float x, float z)
{
    float u = x * 0.012;
    float v = z * 0.012;
    float wu = vnoise(u * 0.5 + 11.3, v * 0.5 - 7.1, 37u) - 0.5;
    float wv = vnoise(u * 0.5 - 5.7, v * 0.5 + 3.9, 49u) - 0.5;
    u += 0.4 * wu * 2.0;
    v += 0.4 * wv * 2.0;
    float sum = 0.0;
    float ampSum = 0.0;
    float a = 1.0;
    for (int i = 0; i < 5; ++i)
    {
        float n = vnoise(u, v, 20u + uint(i) * 101u);
        float ridged = 1.0 - abs(2.0 * n - 1.0);
        n = lerp(n, ridged, 0.75);
        sum += a * n;
        ampSum += a;
        u = u * 2.03 + 17.3;
        v = v * 2.03 - 9.1;
        a *= 0.5;
    }
    float h = (sum / ampSum - 0.35) * 55.0;
    float dx = x - 96.0;
    float dz = z + 26.0;
    float r = sqrt(dx * dx + dz * dz);
    float cone = max(0.0, 1.0 - r / 38.0);
    h += 48.0 * cone * cone;
    if (r < 24.0)
        h -= 15.0 * exp(-(r * r) / 160.0);
    return h;
}

float3 terrainNormal(float x, float z)
{
    float e = 0.35;
    float hL = terrainHeight(x - e, z);
    float hR = terrainHeight(x + e, z);
    float hD = terrainHeight(x, z - e);
    float hU = terrainHeight(x, z + e);
    return normalize(float3(hL - hR, 2.0 * e, hD - hU));
}

float3 skyColor(float3 rd, float time)
{
    float up = saturate(rd.y);
    float3 sky = lerp(float3(0.55, 0.66, 0.78), float3(0.03, 0.12, 0.42), pow(up, 0.55));
    float3 sun = normalize(float3(-0.42, 0.30, -0.86));
    float sd = max(dot(rd, sun), 0.0);
    sky += float3(1.0, 0.72, 0.42) * (pow(sd, 24.0) * 0.35 + pow(sd, 220.0) * 0.9);
    sky += float3(1.0, 0.88, 0.65) * (smoothstep(0.9993, 0.99975, sd) * 2.2);
    if (rd.y > 0.02)
    {
        float t = 80.0 / rd.y;
        float2 q = rd.xz * t * 0.006 + float2(time * 0.006, time * 0.003);
        float c = vnoise(q.x, q.y, 91u) * 0.62 + vnoise(q.x * 2.2 + 5.3, q.y * 2.2 - 1.7, 97u) * 0.38;
        c = smoothstep(0.46, 0.78, c) * smoothstep(0.02, 0.14, rd.y);
        sky = lerp(sky, float3(0.93, 0.93, 0.92) + float3(0.22, 0.14, 0.06) * sd, c * 0.78);
    }
    return sky;
}

float shadowAt(float3 p, float3 sun)
{
    float vis = 1.0;
    float t = 1.6;
    for (int i = 0; i < 12; ++i)
    {
        float3 q = p + sun * t;
        float d = q.y - terrainHeight(q.x, q.z);
        if (d < 0.05)
        {
            vis = 0.0;
            break;
        }
        t += clamp(d * 0.55, 0.8, 8.0);
        if (t > 110.0)
            break;
    }
    return vis;
}

bool marchTerrain(float3 ro, float3 rd, out float tHit)
{
    float t = 0.0;
    float prevT = 0.0;
    float prevD = ro.y - terrainHeight(ro.x, ro.z);
    if (prevD <= 0.0)
    {
        tHit = 0.0;
        return true;
    }
    for (int i = 0; i < 110; ++i)
    {
        float step = clamp(prevD * 0.58, 0.32, 32.0);
        t += step;
        if (t > 420.0)
            break;
        float3 p = ro + rd * t;
        float d = p.y - terrainHeight(p.x, p.z);
        if (d <= 0.0)
        {
            float a = prevT;
            float b = t;
            for (int j = 0; j < 6; ++j)
            {
                float m = 0.5 * (a + b);
                float3 q = ro + rd * m;
                if (q.y > terrainHeight(q.x, q.z))
                    a = m;
                else
                    b = m;
            }
            tHit = 0.5 * (a + b);
            return true;
        }
        prevT = t;
        prevD = d;
    }
    return false;
}

float3 shadeTerrain(float3 p, float3 rd, float time)
{
    float3 n = terrainNormal(p.x, p.z);
    float slope = 1.0 - n.y;
    float variation = vnoise(p.x * 0.11, p.z * 0.11, 73u) - 0.5;
    float rockMix = smoothstep(0.16, 0.52, slope + variation * 0.16);
    float3 grass = float3(0.11, 0.28, 0.10);
    float3 rock = float3(0.30, 0.24, 0.18);
    float3 albedo = lerp(grass, rock, rockMix);
    float snowMix = smoothstep(38.0, 52.0, p.y - slope * 10.0 + variation * 3.0);
    albedo = lerp(albedo, float3(0.84, 0.87, 0.90), snowMix);
    if (p.y < 18.0)
        albedo = lerp(albedo, float3(0.56, 0.50, 0.34), 0.55 * (1.0 - smoothstep(15.5, 18.0, p.y)));
    float3 sun = normalize(float3(-0.42, 0.30, -0.86));
    float ndl = max(dot(n, sun), 0.0);
    float vis = ndl > 0.0 ? shadowAt(p + n * 0.05, sun) : 0.0;
    float3 color = albedo * (float3(0.18, 0.21, 0.26) + float3(1.0, 0.74, 0.46) * (1.25 * ndl * vis));
    // lava pool/veins around the crater, animated
    float dx = p.x - 96.0;
    float dz = p.z + 26.0;
    float r = sqrt(dx * dx + dz * dz);
    if (r < 26.0 && p.y > 21.0)
    {
        float nz = vnoise(p.x * 0.22 + time * 0.08, p.z * 0.22 - time * 0.06, 141u);
        float heat = smoothstep(0.24, 0.62, nz) * (1.0 - smoothstep(11.0, 20.0, r)) *
                     smoothstep(21.0, 27.0, p.y);
        float rim = smoothstep(21.0, 27.0, p.y) * (1.0 - smoothstep(19.0, 26.0, r));
        float streak = smoothstep(0.55, 0.80, vnoise(p.x * 0.26 + 3.0, p.z * 0.26 - 2.0, 151u));
        heat = max(heat, rim * streak * 0.75);
        float3 lightTerm = float3(0.18, 0.21, 0.26) + float3(1.0, 0.74, 0.46) * (1.25 * ndl * vis);
        color = lerp(color, lerp(albedo, float3(0.08, 0.06, 0.05), heat * 0.8) * lightTerm, heat * 0.85);
        color += lerp(float3(1.0, 0.20, 0.02), float3(1.0, 0.72, 0.18), nz) * (heat * 3.6);
        color += float3(1.0, 0.35, 0.05) * (heat * heat * 1.2);
    }
    return color;
}

float3 shadeWater(float3 p, float3 rd, float time)
{
    float2 uv = p.xz * 0.17;
    float h0 = vnoise(uv.x + time * 0.16, uv.y - time * 0.11, 201u);
    float hx = vnoise(uv.x + 0.22 + time * 0.16, uv.y - time * 0.11, 201u) - h0;
    float hz = vnoise(uv.x + time * 0.16, uv.y + 0.22 - time * 0.11, 201u) - h0;
    float3 n = normalize(float3(-hx * 3.2, 1.0, -hz * 3.2));
    float3 refl = reflect(rd, n);
    if (refl.y < 0.03)
        refl.y = 0.03;
    float3 reflected = skyColor(normalize(refl), time);
    float cosI = max(-dot(rd, n), 0.0);
    float fresnel = 0.02 + 0.98 * pow(1.0 - cosI, 5.0);
    float depth = max(15.5 - terrainHeight(p.x, p.z), 0.0);
    float3 deep = lerp(float3(0.02, 0.15, 0.17), float3(0.01, 0.06, 0.11), smoothstep(0.0, 7.0, depth));
    float3 color = lerp(deep, reflected * 0.78, fresnel);
    float3 sun = normalize(float3(-0.42, 0.30, -0.86));
    color += float3(1.0, 0.86, 0.62) * (pow(max(dot(refl, sun), 0.0), 220.0) * 2.5);
    return color;
}

float torusSdf(float3 q, float majorR, float minorR)
{
    float2 d = float2(length(q.xz) - majorR, q.y);
    return length(d) - minorR;
}

float ringsSdf(float3 p, float3 c0, float3 c1, float3 c2)
{
    return min(min(torusSdf(p - c0, 4.2, 0.38), torusSdf(p - c1, 5.8, 0.46)), torusSdf(p - c2, 7.4, 0.54));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint w = uint(G.timeRes.y);
    uint h = uint(G.timeRes.z);
    if (id.x >= w || id.y >= h)
        return;
    float time = G.timeRes.x;
    float ndcX = (float(id.x) + 0.5) / float(w) * 2.0 - 1.0;
    float ndcY = 1.0 - (float(id.y) + 0.5) / float(h) * 2.0;
    float ang = time * 0.13;
    float3 ro = float3(72.0 + 32.0 * sin(ang), 23.0 + 4.0 * sin(time * 0.37), 52.0 + 18.0 * cos(ang));
    float3 target = float3(78.0, 22.0 + 2.0 * sin(time * 0.23), -18.0);
    float3 fwd = normalize(target - ro);
    float3 right = normalize(cross(fwd, float3(0.0, 1.0, 0.0)));
    float3 up = cross(right, fwd);
    float3 rd = normalize(fwd + right * (ndcX * 1.0) + up * (ndcY * 0.5625));
    float tHit = 0.0;
    bool hit = marchTerrain(ro, rd, tHit);
    float tWater = 1e9;
    bool waterHit = false;
    if (rd.y < -1e-4)
    {
        float tw = (15.5 - ro.y) / rd.y;
        if (tw > 0.0)
        {
            tWater = tw;
            waterHit = true;
        }
    }
    float3 color;
    float dist;
    if (waterHit && (!hit || tWater < tHit))
    {
        color = shadeWater(ro + rd * tWater, rd, time);
        dist = tWater;
    }
    else if (hit)
    {
        color = shadeTerrain(ro + rd * tHit, rd, time);
        dist = tHit;
    }
    else
    {
        color = skyColor(rd, time);
        dist = 300.0;
    }
    // Three neon rings orbiting the volcano; raymarched only inside their bounding sphere.
    float3 c0 = float3(96.0 + 11.0 * cos(time * 0.55), 31.0 + 2.0 * sin(time * 0.5),
                       -26.0 + 11.0 * sin(time * 0.55));
    float3 c1 = float3(96.0 + 18.0 * cos(-time * 0.35 + 1.7), 36.0 + 2.5 * sin(time * 0.4 + 1.0),
                       -26.0 + 18.0 * sin(-time * 0.35 + 1.7));
    float3 c2 = float3(96.0 + 25.0 * cos(time * 0.25 + 3.1), 41.0 + 2.0 * sin(time * 0.33 + 2.0),
                       -26.0 + 25.0 * sin(time * 0.25 + 3.1));
    float3 bc = float3(96.0, 36.0, -26.0);
    float3 oc = ro - bc;
    float b = dot(oc, rd);
    float cc = dot(oc, oc) - 34.0 * 34.0;
    float hh = b * b - cc;
    if (hh > 0.0)
    {
        float sq = sqrt(hh);
        float t0 = max(-b - sq, 0.0);
        float t1 = min(-b + sq, dist);
        if (t0 < t1)
        {
            float t = t0;
            for (int i = 0; i < 48 && t < t1; ++i)
            {
                float3 p = ro + rd * t;
                float d = ringsSdf(p, c0, c1, c2);
                if (d < 0.025)
                {
                    float hue = 0.5 + 0.5 * sin(p.x * 0.21 + p.z * 0.17 + time * 1.4);
                    float3 ringCol = lerp(float3(0.12, 0.82, 1.0), float3(1.0, 0.42, 0.12), hue);
                    ringCol *= 1.25 + 0.45 * sin(p.x * 0.8 + p.y * 0.5 + time * 3.2);
                    color = ringCol;
                    dist = t;
                    break;
                }
                t += max(d * 0.65, 0.16);
            }
        }
    }
    float fog = 1.0 - exp(-0.00028 * dist * exp(-0.025 * max(ro.y + rd.y * dist, 0.0)));
    color = lerp(color, float3(0.55, 0.65, 0.76), saturate(fog));
    float3 x = color * 1.12;
    float3 mapped = saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
    color = pow(mapped, float3(1.0 / 2.2));
    float2 v = (float2(id.xy) / float2(w, h) - 0.5) * float2(1.15, 1.2);
    color *= 1.0 - dot(v, v) * 0.55;
    outputImage[id.xy] = float4(saturate(color), 1.0);
}
