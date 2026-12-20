// SeedLab 64K Intro: compact standalone Slang compute shader (no common.slang import).
// A single deterministic volcanic-island scene with ray-marched fBm terrain, reflective water,
// atmospheric sky with layered clouds, glowing lava crater, volumetric eruption plume and neon rings.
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

float fbm3(float x, float y, uint seed)
{
    float sum = 0.0;
    float amp = 0.5;
    float norm = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        sum += amp * vnoise(x, y, seed + uint(i) * 37u);
        norm += amp;
        x = x * 2.07 + 13.7;
        y = y * 2.07 - 7.9;
        amp *= 0.5;
    }
    return sum / norm;
}

[noinline]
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

[noinline]
float3 terrainNormal(float x, float z)
{
    float e = 0.35;
    float hL = terrainHeight(x - e, z);
    float hR = terrainHeight(x + e, z);
    float hD = terrainHeight(x, z - e);
    float hU = terrainHeight(x, z + e);
    return normalize(float3(hL - hR, 2.0 * e, hD - hU));
}

[noinline]
float3 skyColor(float3 rd, float time)
{
    float up = saturate(rd.y);
    float3 sun = normalize(float3(-0.42, 0.30, -0.86));
    float sd = max(dot(rd, sun), 0.0);
    float2 hdir = rd.xz / max(length(rd.xz), 1e-4);
    float sunAz = max(dot(hdir, normalize(sun.xz)), 0.0);
    float3 zenith = float3(0.035, 0.12, 0.34);
    float3 horizon = lerp(float3(0.42, 0.56, 0.74), float3(1.0, 0.58, 0.32), pow(sunAz, 3.0) * 0.78);
    float3 sky = lerp(horizon, zenith, pow(up, 0.42));
    sky += float3(1.0, 0.62, 0.32) * (pow(sd, 8.0) * 0.26 + pow(sd, 90.0) * 0.55);
    sky += float3(1.0, 0.86, 0.62) * (smoothstep(0.99935, 0.9998, sd) * 2.4);
    if (rd.y > 0.012)
    {
        float2 w = float2(time * 0.011, time * 0.004);
        float2 q = rd.xz * (1.0 / (rd.y + 0.12)) * 1.9 + w * 10.0;
        float warp = vnoise(q.x * 0.45 + 4.1, q.y * 0.45 - 2.3, 95u) - 0.5;
        float c = fbm3(q.x + warp * 1.4, q.y - warp * 0.8, 97u);
        float cover = smoothstep(0.43, 0.70, c + sunAz * 0.06);
        float lit = saturate(0.42 + (c - 0.44) * 2.6 + sd * 0.45 + (1.0 - cover) * 0.25);
        float3 cloudCol = lerp(float3(0.30, 0.35, 0.47), float3(1.0, 0.84, 0.68), lit);
        cloudCol += float3(1.0, 0.72, 0.40) * (pow(sd, 8.0) * 0.35);
        float fade = smoothstep(0.012, 0.16, rd.y);
        sky = lerp(sky, cloudCol, saturate(cover * fade * 0.88));
        float ci = vnoise(q.x * 0.30 + 8.0 + time * 0.02, q.y * 1.05 - 3.0, 89u);
        ci = smoothstep(0.56, 0.86, ci) * 0.22 * fade;
        sky = lerp(sky, float3(0.99, 0.91, 0.82), ci);
    }
    return sky;
}

[noinline]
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
    tHit = 0.0;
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

[noinline]
float3 shadeTerrain(float3 p, float3 rd, float time)
{
    float3 n = terrainNormal(p.x, p.z);
    float slope = 1.0 - n.y;
    float var = vnoise(p.x * 0.09, p.z * 0.09, 73u) - 0.5;
    float var2 = vnoise(p.x * 0.37, p.z * 0.37, 79u) - 0.5;
    float3 grass = lerp(float3(0.09, 0.26, 0.07), float3(0.33, 0.35, 0.13), saturate(0.45 + var + var2 * 0.45));
    float3 rock = lerp(float3(0.23, 0.19, 0.16), float3(0.43, 0.33, 0.22), saturate(0.5 + var2 * 1.5));
    float rockMix = smoothstep(0.12, 0.46, slope + var * 0.18 + var2 * 0.08);
    float3 albedo = lerp(grass, rock, rockMix);
    float dx = p.x - 96.0;
    float dz = p.z + 26.0;
    float r = sqrt(dx * dx + dz * dz);
    float volcano = (1.0 - smoothstep(26.0, 58.0, r)) * smoothstep(18.0, 25.0, p.y);
    albedo = lerp(albedo, float3(0.14, 0.105, 0.095), volcano * 0.88);
    float snowMix = smoothstep(44.0, 58.0, p.y - slope * 8.0 + var * 5.0 - volcano * 28.0);
    albedo = lerp(albedo, float3(0.86, 0.90, 0.94), snowMix);
    if (p.y < 18.0)
        albedo = lerp(albedo, float3(0.57, 0.50, 0.34), 0.6 * (1.0 - smoothstep(15.5, 18.0, p.y)));
    float3 sun = normalize(float3(-0.42, 0.30, -0.86));
    float ndl = max(dot(n, sun), 0.0);
    float vis = ndl > 0.0 ? shadowAt(p + n * 0.05, sun) : 0.0;
    float3 color = albedo * (float3(0.20, 0.22, 0.27) + float3(1.0, 0.72, 0.44) * (1.30 * ndl * vis));
    // lava pool and glowing veins around the crater, animated
    if (r < 28.0 && p.y > 20.0)
    {
        float nz = vnoise(p.x * 0.24 + time * 0.09, p.z * 0.24 - time * 0.07, 141u);
        float nz2 = vnoise(p.x * 0.62 - time * 0.11, p.z * 0.62 + time * 0.13, 143u);
        float pool = smoothstep(0.30, 0.68, nz * 0.7 + nz2 * 0.3) * (1.0 - smoothstep(5.0, 12.0, r)) *
                     smoothstep(20.0, 24.0, p.y);
        float rim = smoothstep(22.0, 27.0, p.y) * (1.0 - smoothstep(16.0, 27.0, r));
        float streak = smoothstep(0.58, 0.84, vnoise(p.x * 0.28 + 3.0, p.z * 0.28 - 2.0, 151u)) * rim;
        float heat = max(pool, streak * 0.85);
        float3 lavaCol = lerp(float3(1.0, 0.15, 0.012), float3(1.0, 0.58, 0.12), nz);
        color = lerp(color, color * 0.35 + lavaCol * (0.30 * heat), heat * 0.85);
        color += lavaCol * (heat * 2.3 + heat * heat * 1.1);
        color += float3(1.0, 0.30, 0.07) * (0.20 * heat * (1.0 - smoothstep(0.0, 60.0, r)));
    }
    return color;
}

[noinline]
float waterHeight(float x, float z, float time)
{
    float2 uv = float2(x, z) * 0.16;
    float a = vnoise(uv.x + time * 0.27, uv.y - time * 0.19, 201u);
    float b = vnoise(uv.x * 2.3 - time * 0.21 + 3.1, uv.y * 2.3 + time * 0.17 - 1.7, 211u);
    float c = vnoise(uv.x * 5.1 + time * 0.35 - 2.2, uv.y * 5.1 - time * 0.28 + 4.4, 223u);
    return a * 0.55 + b * 0.30 + c * 0.15;
}

[noinline]
float reflectTerrain(float3 p, float3 refl)
{
    if (refl.y <= 0.02)
        return -1.0;
    float t = 0.4;
    float prevD = p.y - terrainHeight(p.x, p.z);
    for (int i = 0; i < 20; ++i)
    {
        float step = clamp(prevD * 0.6, 0.6, 16.0);
        t += step;
        if (t > 150.0)
            break;
        float3 q = p + refl * t;
        if (q.y > 96.0)
            break;
        float d = q.y - terrainHeight(q.x, q.z);
        if (d <= 0.0)
            return t;
        prevD = d;
    }
    return -1.0;
}

[noinline]
float3 shadeWater(float3 p, float3 rd, float time)
{
    float e = 0.18;
    float h0 = waterHeight(p.x, p.z, time);
    float hx = waterHeight(p.x + e, p.z, time) - h0;
    float hz = waterHeight(p.x, p.z + e, time) - h0;
    float3 n = normalize(float3(-hx / e * 1.6, 1.0, -hz / e * 1.6));
    float3 refl = reflect(rd, n);
    if (refl.y < 0.03)
        refl.y = 0.03;
    refl = normalize(refl);
    float rT = reflectTerrain(p, refl);
    float3 reflected;
    if (rT > 0.0)
    {
        float3 c = shadeTerrain(p + refl * rT, refl, time);
        float f = 1.0 - exp(-0.0022 * rT);
        reflected = lerp(c, float3(0.62, 0.66, 0.75), saturate(f) * 0.7);
    }
    else
    {
        reflected = skyColor(refl, time);
    }
    float cosI = saturate(dot(-rd, n));
    float fresnel = 0.02 + 0.98 * pow(1.0 - cosI, 5.0);
    float depth = max(15.5 - terrainHeight(p.x, p.z), 0.0);
    float3 shallowCol = float3(0.10, 0.36, 0.34);
    float3 deepCol = float3(0.015, 0.06, 0.12);
    float3 waterCol = lerp(shallowCol, deepCol, saturate(depth / 9.0));
    float3 color = lerp(waterCol, reflected * 0.80, fresnel);
    float3 sun = normalize(float3(-0.42, 0.30, -0.86));
    float spec = pow(max(dot(refl, sun), 0.0), 140.0);
    float sparkle = vnoise(p.x * 1.7 + time * 0.7, p.z * 1.7 - time * 0.6, 251u);
    color += float3(1.0, 0.86, 0.62) * (spec * (1.5 + sparkle * 1.6));
    float foamNoise = vnoise(p.x * 0.7 + time * 0.35, p.z * 0.7 - time * 0.22, 231u);
    float foamBand = 1.0 - smoothstep(0.0, 1.5 + foamNoise * 0.9, depth);
    float foam = smoothstep(0.55, 0.86, foamBand * (0.72 + 0.5 * foamNoise));
    color = lerp(color, float3(0.82, 0.88, 0.90), saturate(foam) * 0.82);
    return color;
}

float torusSdf(float3 q, float majorR, float minorR)
{
    float2 d = float2(length(q.xz) - majorR, q.y);
    return length(d) - minorR;
}

[noinline]
float ringsSdf(float3 p, float3 c0, float3 c1, float3 c2)
{
    return min(min(torusSdf(p - c0, 5.0, 0.42), torusSdf(p - c1, 6.8, 0.50)), torusSdf(p - c2, 8.4, 0.58));
}

// Analytic volumetric eruption plume: rising ash/smoke column lit by the lava below, with embers.
[noinline]
float4 eruptionPlume(float3 ro, float3 rd, float tMax, float time)
{
    float top = 76.0;
    float base = 30.0;
    float2 oc = ro.xz - float2(96.0, -26.0);
    float a = dot(rd.xz, rd.xz);
    if (a < 1e-5 || tMax <= 0.0)
        return float4(0.0, 0.0, 0.0, 0.0);
    float b = dot(oc, rd.xz);
    float c = dot(oc, oc) - 50.0 * 50.0;
    float h = b * b - a * c;
    if (h < 0.0)
        return float4(0.0, 0.0, 0.0, 0.0);
    h = sqrt(h);
    float t0 = (-b - h) / a;
    float t1 = (-b + h) / a;
    if (abs(rd.y) > 1e-4)
    {
        float ta = (base - ro.y) / rd.y;
        float tb = (top - ro.y) / rd.y;
        t0 = max(t0, min(ta, tb));
        t1 = min(t1, max(ta, tb));
    }
    else if (ro.y < base || ro.y > top)
    {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    t0 = max(t0, 0.0);
    t1 = min(t1, tMax);
    if (t1 <= t0)
        return float4(0.0, 0.0, 0.0, 0.0);
    float acc = 0.0;
    float3 col = float3(0.0, 0.0, 0.0);
    const int N = 16;
    float dt = (t1 - t0) / float(N);
    float jitter = 0.5 + 0.35 * (hash1(uint(ro.x * 13.0) * 7919u + uint(ro.z * 17.0) + 17u) - 0.5);
    for (int i = 0; i < N; ++i)
    {
        float t = t0 + (float(i) + jitter) * dt;
        float3 p = ro + rd * t;
        float hgt = saturate((p.y - base) / (top - base));
        float2 cc = float2(96.0 + hgt * hgt * 28.0 + sin(time * 0.35 + hgt * 3.0) * (1.2 + hgt * 4.5),
                           -26.0 - hgt * hgt * 12.0 + cos(time * 0.3 + hgt * 2.6) * (1.0 + hgt * 3.5));
        float rad = 2.6 + hgt * 16.0;
        float2 d = p.xz - cc;
        float r = dot(d, d) / (rad * rad);
        float dens = exp(-r * 1.7) * smoothstep(0.0, 0.05, hgt) * (1.0 - smoothstep(0.62, 1.0, hgt));
        if (dens <= 0.001)
            continue;
        float n = vnoise(p.x * 0.11 + 4.0 + time * 0.16 * hgt,
                         p.z * 0.11 - time * 0.11 * hgt + p.y * 0.09 - time * 0.45, 161u);
        float n2 = vnoise(p.x * 0.26 - 2.0 + time * 0.20 * hgt,
                          p.z * 0.26 + p.y * 0.19 - time * 0.65, 163u);
        float billow = 0.30 + 1.05 * n * (0.65 + 0.35 * n2);
        dens *= billow;
        float ember = smoothstep(0.74, 0.94, n2) * exp(-hgt * 4.0);
        float3 smoke = lerp(float3(0.026, 0.026, 0.030), float3(0.14, 0.125, 0.115), n);
        float3 lit = smoke * (0.55 + 0.65 * billow) +
                     float3(1.0, 0.30, 0.045) * (exp(-hgt * 5.5) * (1.1 + 1.7 * billow)) +
                     float3(1.0, 0.58, 0.20) * (ember * 1.2);
        float alpha = saturate(dens * dt * 0.11);
        col += (1.0 - acc) * alpha * lit;
        acc += (1.0 - acc) * alpha;
        if (acc > 0.96)
            break;
    }
    return float4(col, acc);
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
    float3 c0 = float3(96.0 + 13.0 * cos(time * 0.55), 32.0 + 2.0 * sin(time * 0.5),
                       -26.0 + 13.0 * sin(time * 0.55));
    float3 c1 = float3(96.0 + 20.0 * cos(-time * 0.35 + 1.7), 37.0 + 2.5 * sin(time * 0.4 + 1.0),
                       -26.0 + 20.0 * sin(-time * 0.35 + 1.7));
    float3 c2 = float3(96.0 + 27.0 * cos(time * 0.25 + 3.1), 42.0 + 2.0 * sin(time * 0.33 + 2.0),
                       -26.0 + 27.0 * sin(time * 0.25 + 3.1));
    float3 bc = float3(96.0, 37.0, -26.0);
    float3 oc = ro - bc;
    float b = dot(oc, rd);
    float cc = dot(oc, oc) - 37.0 * 37.0;
    float hh = b * b - cc;
    float ringT = dist;
    float3 ringCol = float3(0.0, 0.0, 0.0);
    float3 haloCol = float3(0.0, 0.0, 0.0);
    bool ringHit = false;
    if (hh > 0.0)
    {
        float sq = sqrt(hh);
        float t0 = max(-b - sq, 0.0);
        float t1 = min(-b + sq, dist);
        if (t0 < t1)
        {
            float t = t0;
            float halo = 0.0;
            float cycle = 0.5 + 0.5 * sin(time * 0.9);
            float3 cyan = float3(0.04, 0.62, 1.0);
            float3 amber = float3(1.0, 0.30, 0.06);
            for (int i = 0; i < 64 && t < t1; ++i)
            {
                float3 p = ro + rd * t;
                float d = ringsSdf(p, c0, c1, c2);
                if (d < 0.03)
                {
                    float hue = 0.5 + 0.5 * sin(p.x * 0.21 + p.z * 0.17 + time * 1.4);
                    float3 baseCol = lerp(cyan, amber, hue);
                    float stripe = 1.15 + 0.42 * sin(p.x * 0.9 + p.y * 0.7 + p.z * 0.6 + time * 4.0);
                    ringCol = baseCol * (stripe * 1.5);
                    ringT = t;
                    ringHit = true;
                    break;
                }
                halo += exp(-max(d, 0.0) * 2.6) * 0.014;
                t += max(d * 0.55, 0.12);
            }
            if (halo > 0.002)
                haloCol = lerp(cyan, amber, cycle) * (halo * 1.3);
        }
    }

    float fog = 1.0 - exp(-0.00028 * dist * exp(-0.025 * max(ro.y + rd.y * dist, 0.0)));
    float3 fogCol = float3(0.60, 0.64, 0.72);
    color = lerp(color, fogCol, saturate(fog));

    float4 plume = eruptionPlume(ro, rd, dist, time);
    color = color * (1.0 - plume.a) + plume.rgb;

    if (ringHit)
    {
        float ringFog = 1.0 - exp(-0.00028 * ringT * exp(-0.025 * max(ro.y + rd.y * ringT, 0.0)));
        color = lerp(ringCol, fogCol, saturate(ringFog));
    }
    color += haloCol;

    float3 x = color * 1.08;
    float3 mapped = saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
    color = pow(mapped, float3(1.0 / 2.2));
    float2 v = (float2(id.xy) / float2(w, h) - 0.5) * float2(1.15, 1.2);
    color *= 1.0 - dot(v, v) * 0.55;
    color += (hash1(id.x * 1973u + id.y * 9277u + 11u) - 0.5) / 255.0;
    outputImage[id.xy] = float4(saturate(color), 1.0);
}
