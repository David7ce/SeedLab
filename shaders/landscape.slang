// Procedural landscape: ray-marched fBm heightfield, sky, sun, fog and water.
// Every operation mirrors the CPU reference in src/synthesis/landscape.cpp.
import common;

static const float MAX_RAY_DISTANCE = 900.0;
static const float SUN_SHADOW_DISTANCE = 160.0;
static const float NORMAL_EPSILON = 0.2;
static const int MARCH_REFINE_STEPS = 8;
static const float CLOUD_LACUNARITY = 2.07;
static const float CLOUD_GAIN = 0.5;
static const int CLOUD_OCTAVES = 5;

#if SEEDLAB_WORLD
float worldTerrainOffset(float x, float z)
{
    float offset = 0.0;
    uint count = uint(G.worldA.x + 0.5);
    for (uint i = 0; i < count; ++i)
    {
        WorldOp op = worldOps[i];
        uint type = uint(op.a.x + 0.5);
        if (type == 0 || type == 2)
        {
            float pathX = op.a.y + op.b.x * sin(6.2831853 * z / op.b.y);
            float d = (x - pathX) / op.a.z;
            float d2 = d * d;
            // exp(-80) is below float ulp for any terrain-height sum; skip the SFU exp far from the path.
            if (d2 < 80.0)
                offset -= op.a.w * exp(-d2);
        }
        else if (type == 1)
        {
            float dx = x - op.a.y;
            float dz = z - op.a.z;
            float r = sqrt(dx * dx + dz * dz);
            float cone = max(0.0, 1.0 - r / op.b.x);
            offset += op.a.w * cone * cone;
            if (op.b.y > 0.0)
            {
                float q = r / op.b.y;
                float q2 = q * q;
                if (q2 < 80.0)
                    offset -= op.b.z * exp(-q2);
            }
        }
    }
    return offset;
}

float3 applyWorldMaterials(float3 albedo, float3 p, float3 n)
{
    uint count = uint(G.worldA.x + 0.5);
    for (uint i = 0; i < count; ++i)
    {
        WorldOp op = worldOps[i];
        uint type = uint(op.a.x + 0.5);
        if (type == 3 || type == 4)
        {
            float minH = op.a.y;
            float maxH = op.a.z;
            float span = maxH - minH;
            float fade = max(0.5, min(4.0, span * 0.25));
            float altitude = smoothstep(minH, minH + fade, p.y) * (1.0 - smoothstep(maxH - fade, maxH, p.y));
            float steepness = 1.0 - n.y;
            float slopeFactor = 1.0 - smoothstep(op.a.w, op.a.w + 0.15, steepness);
            float mask = altitude * slopeFactor * op.b.x;
            float3 tint = type == 3 ? float3(0.88, 0.91, 0.95) : float3(0.55, 0.72, 0.80);
            albedo = lerp(albedo, tint, mask);
        }
        else if (type == 2)
        {
            float pathX = op.a.y + op.b.x * sin(6.2831853 * p.z / op.b.y);
            float d = (p.x - pathX) / op.a.z;
            float d2 = d * d;
            if (d2 < 80.0)
            {
                float wet = exp(-d2) * op.b.z;
                albedo = albedo * (1.0 - 0.35 * wet);
            }
        }
    }
    return albedo;
}

#if SEEDLAB_NEXT
void applyNextMaterials(inout float3 albedo, float3 p, float3 n, out float3 emission)
{
    emission = float3(0.0, 0.0, 0.0);
    uint count = uint(G.worldA.x + 0.5);
    for (uint i = 0; i < count; ++i)
    {
        WorldOp op = worldOps[i];
        uint type = uint(op.a.x + 0.5);
        if (type == 8u)
        {
            float dx = p.x - op.a.y;
            float dz = p.z - op.a.z;
            float edgeNoise = valueNoise(p.x * 0.045 + 1.3, p.z * 0.045 - 4.2, G.info.x + 347u);
            float effectiveRadius = op.a.w * (0.86 + 0.26 * edgeNoise);
            float dist = sqrt(dx * dx + dz * dz);
            if (dist >= effectiveRadius)
                continue;
            float region = 1.0 - smoothstep(0.80, 1.0, dist / effectiveRadius);
            float span = op.b.z - op.b.y;
            float fade = max(0.5, min(4.0, span * 0.25));
            float altitude = smoothstep(op.b.y, op.b.y + fade, p.y) * (1.0 - smoothstep(op.b.z - fade, op.b.z, p.y));
            float n1 = valueNoise(p.x * op.b.w, p.z * op.b.w, G.info.x + 331u);
            float n2 = valueNoise(p.x * op.b.w * 2.1 + 7.3, p.z * op.b.w * 2.1 - 3.1, G.info.x + 337u);
            float crown = n1 * 0.65 + n2 * 0.35;
            float mask = region * altitude * smoothstep(0.34, 0.62, crown + (op.b.x - 0.5) * 0.5) * op.c.x;
            float slopeShade = clamp(0.55 + 0.45 * n.y, 0.45, 1.0);
            float3 canopy = lerp(float3(0.05, 0.14, 0.045), float3(0.14, 0.30, 0.09), smoothstep(0.35, 0.75, crown)) * slopeShade;
            albedo = lerp(albedo, canopy, mask);
        }
        else if (type == 9u)
        {
            float dx = p.x - op.a.y;
            float dz = p.z - op.a.z;
            float dist = sqrt(dx * dx + dz * dz);
            if (dist >= op.a.w * 1.9)
                continue;
            float edgeNoise = valueNoise(p.x * 0.11 + 3.1, p.z * 0.11 - 1.7, G.info.x + 409u);
            float outer = op.a.w * (0.82 + 0.30 * edgeNoise);
            float innerR = op.b.x * (0.75 + 0.25 * edgeNoise);
            float halo = 1.0 - smoothstep(outer * 0.95, outer * 1.85, dist);
            if (halo > 0.0)
                albedo = lerp(albedo, float3(0.14, 0.11, 0.10), halo * 0.55);
            float mask = dist < outer ? (innerR >= outer ? 1.0 : (1.0 - smoothstep(innerR, outer, dist))) : 0.0;
            if (mask <= 0.0)
                continue;
            float n = valueNoise(p.x * 0.18 + G.camFwd.w * 0.07, p.z * 0.18 - G.camFwd.w * 0.05, G.info.x + 401u);
            float heat = mask * op.b.y * smoothstep(0.32, 0.72, n);
            albedo = lerp(albedo, float3(0.10, 0.075, 0.065), mask * 0.88);
            float3 hot = lerp(float3(1.0, 0.22, 0.02), float3(1.0, 0.68, 0.16), smoothstep(0.55, 0.85, n));
            emission += hot * (heat * 2.4);
        }
    }
}
#endif

#if SEEDLAB_NEXT
float erosionHeightAt(float x, float z);
#endif

#if SEEDLAB_HEIGHT_CACHE
static const float HEIGHT_CACHE_N = 1024.0;
static const uint HEIGHT_CACHE_U = 1024u;

float terrainHeight(float x, float z)
{
    float fx = (x - G.heightCache.x) / G.heightCache.z;
    float fz = (z - G.heightCache.y) / G.heightCache.z;
    float height;
    if (fx >= 0.0 && fz >= 0.0 && fx < HEIGHT_CACHE_N - 1.0 && fz < HEIGHT_CACHE_N - 1.0)
    {
        float flx = floor(fx);
        float flz = floor(fz);
        int ix = int(flx);
        int iz = int(flz);
        float tx = fx - flx;
        float tz = fz - flz;
        uint base = uint(iz) * HEIGHT_CACHE_U + uint(ix);
        float h00 = heightCache[base];
        float h10 = heightCache[base + 1u];
        float h01 = heightCache[base + HEIGHT_CACHE_U];
        float h11 = heightCache[base + HEIGHT_CACHE_U + 1u];
        height = lerp(lerp(h00, h10, tx), lerp(h01, h11, tx), tz);
    }
    else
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
        height = (sum / amplitudeSum - 0.35) * amp + worldTerrainOffset(x, z);
    }
#if SEEDLAB_NEXT
    if (G.shallowB.w > 0.5)
        height += erosionHeightAt(x, z);
#endif
    return height;
}
#else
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
    float height = (sum / amplitudeSum - 0.35) * amp + worldTerrainOffset(x, z);
#if SEEDLAB_NEXT
    if (G.shallowB.w > 0.5)
        height += erosionHeightAt(x, z);
#endif
    return height;
}
#endif
#else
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
#endif

float3 terrainNormal(float x, float z, float eps)
{
    float hL = terrainHeight(x - eps, z);
    float hR = terrainHeight(x + eps, z);
    float hD = terrainHeight(x, z - eps);
    float hU = terrainHeight(x, z + eps);
    return normalize(float3(hL - hR, 2.0 * eps, hD - hU));
}

// 5-octave unridged fBm used by the cloud layer; mirrors synthesis::cloudNoise in C++.
float cloudNoise(float x, float z, uint noiseSeed)
{
    float sum = 0.0;
    float amplitudeSum = 0.0;
    float amplitude = 1.0;
    for (int i = 0; i < CLOUD_OCTAVES; ++i)
    {
        sum += amplitude * valueNoise(x, z, noiseSeed + uint(i) * 67u);
        amplitudeSum += amplitude;
        x = x * CLOUD_LACUNARITY + 13.1;
        z = z * CLOUD_LACUNARITY - 7.7;
        amplitude *= CLOUD_GAIN;
    }
    return sum / amplitudeSum;
}

// Mirrors ecosystemPalette() in C++; the id arrives in Globals.info.w.
void ecosystemPalette(uint id, out float3 grass, out float3 rock, out float3 snow, out float3 shore,
                      out float3 deepWater, out float3 reflectionTint, out float snowLineFactor)
{
    if (id == 1)
    {
        grass = float3(0.10, 0.30, 0.10);
        rock = float3(0.30, 0.24, 0.18);
        snow = float3(0.82, 0.84, 0.80);
        shore = float3(0.62, 0.53, 0.36);
        deepWater = float3(0.010, 0.11, 0.13);
        reflectionTint = float3(0.35, 0.75, 0.85);
        snowLineFactor = 0.58;
    }
    else if (id == 2)
    {
        grass = float3(0.16, 0.24, 0.11);
        rock = float3(0.25, 0.24, 0.21);
        snow = float3(0.84, 0.87, 0.90);
        shore = float3(0.42, 0.39, 0.31);
        deepWater = float3(0.012, 0.06, 0.07);
        reflectionTint = float3(0.42, 0.58, 0.72);
        snowLineFactor = 0.44;
    }
    else if (id == 3)
    {
        grass = float3(0.12, 0.10, 0.09);
        rock = float3(0.17, 0.15, 0.15);
        snow = float3(0.55, 0.48, 0.44);
        shore = float3(0.18, 0.15, 0.13);
        deepWater = float3(0.02, 0.075, 0.085);
        reflectionTint = float3(0.50, 0.48, 0.52);
        snowLineFactor = 0.50;
    }
    else
    {
        grass = float3(0.18, 0.26, 0.13);
        rock = float3(0.27, 0.23, 0.19);
        snow = float3(0.86, 0.89, 0.93);
        shore = float3(0.45, 0.40, 0.30);
        deepWater = float3(0.012, 0.055, 0.075);
        reflectionTint = float3(0.45, 0.60, 0.78);
        snowLineFactor = 0.36;
    }
}

float3 skyColor(float3 dir)
{
    float up = saturate(dir.y);
    float3 sky = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, pow(up, 0.35));
    float sd = max(dot(dir, G.sunDir.xyz), 0.0);
    float3 sun = G.sunColor.rgb * G.sunDir.w;
    if (G.cloudsA.x <= 0.5)
    {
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

    float3 cameraPos = G.camPos.xyz;
    float time = G.camFwd.w;
    float coverage = G.cloudsA.y;
    float scale = G.cloudsA.z;
    float speed = G.cloudsA.w;
    float height = G.cloudsB.x;
    float opacity = G.cloudsB.y;
    float cloudAlpha = 0.0;
    float3 cloud = float3(0.0, 0.0, 0.0);
    if (dir.y > 0.03)
    {
        float t = height / max(dir.y, 0.05);
        float wx = cameraPos.x + dir.x * t;
        float wz = cameraPos.z + dir.z * t;
        float u = wx * scale + time * speed;
        float v = wz * scale + time * speed * 0.6;
        float n = cloudNoise(u, v, G.info.x + 211u);
        float threshold = 1.0 - coverage;
        float density = smoothstep(threshold, threshold + 0.22, n);
        float fade = smoothstep(0.03, 0.14, dir.y);
        cloudAlpha = saturate(density * opacity * fade);
        float thickness = smoothstep(threshold, threshold + 0.45, n);
        float3 cloudShadow = G.skyHorizon.rgb * 0.50 + float3(0.035, 0.045, 0.065);
        float3 cloudLit = G.sunColor.rgb * (0.55 * G.sunDir.w) + float3(0.35, 0.37, 0.42) * (G.sunColor.w + 0.35);
#if SEEDLAB_WORLD
        cloudShadow *= (1.0 - 0.5 * G.worldA.y);
        cloudLit *= (1.0 - 0.65 * G.worldA.y);
#endif
        cloud = lerp(cloudLit, cloudShadow, thickness * 0.8) + sun * (pow(sd, 8.0) * 0.22);
    }
    float glow = pow(sd, 16.0) * 0.14 + pow(sd, 180.0) * 0.38;
    sky = sky + sun * (glow * (1.0 - 0.7 * cloudAlpha));
    sky = lerp(sky, cloud, cloudAlpha);
    float disk = smoothstep(0.99955, 0.99985, sd);
    sky = sky + sun * (disk * 2.0 * (1.0 - 0.9 * cloudAlpha));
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

bool intersectObjects(float3 ro, float3 rd, out float tHit, out float3 center, out float radius, out float charge)
{
    tHit = 1e30;
    center = float3(0.0, 0.0, 0.0);
    radius = 0.0;
    charge = 0.0;
    uint count = uint(G.cloudsB.w + 0.5);
    bool found = false;
    for (uint k = 0; k < count; ++k)
    {
        SimObject obj = simObjects[k];
        float3 c = obj.a.xyz;
        float r = obj.a.w;
        float3 oc = ro - c;
        float b = dot(oc, rd);
        float cc = dot(oc, oc) - r * r;
        float disc = b * b - cc;
        if (disc < 0.0)
            continue;
        float sq = sqrt(disc);
        float t = -b - sq;
        if (t < 0.01)
            t = -b + sq;
        if (t > 0.01 && t < tHit)
        {
            tHit = t;
            center = c;
            radius = r;
            charge = obj.b.w;
            found = true;
        }
    }
    return found;
}

float3 shadeObject(float3 p, float3 rd, float3 center, float radius, float charge, float maxHeight)
{
    float3 n = (p - center) / radius;
    float3 albedo = float3(0.62, 0.64, 0.68);
    if (charge > 0.0)
        albedo = float3(1.0, 0.42, 0.22);
    else if (charge < 0.0)
        albedo = float3(0.20, 0.52, 1.0);
    float ndl = max(dot(n, G.sunDir.xyz), 0.0);
    float visibility = 0.0;
    if (ndl > 0.0)
        visibility = shadowVisibility(p, G.sunDir.xyz, int(G.misc.w), maxHeight);
    float3 ambient = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, 0.5) * G.sunColor.w;
    float3 direct = G.sunColor.rgb * (G.sunDir.w * ndl * visibility);
    float3 color = albedo * (ambient + direct);
    float rim = pow(1.0 - max(dot(n, -rd), 0.0), 3.0);
    float chargeGlow = 0.15 + min(abs(charge), 4.0) * 0.05;
    color = color + albedo * (rim * chargeGlow);
    return color;
}

float3 shadeTerrain(float3 p, float maxHeight)
{
    float3 n = terrainNormal(p.x, p.z, NORMAL_EPSILON);
    float slope = 1.0 - n.y;
    uint seed = G.info.x;
    float variation = valueNoise(p.x * 0.12, p.z * 0.12, seed + 53u) - 0.5;
    float rockMix = smoothstep(0.18, 0.55, slope + 0.15 * variation);
    float3 grass, rock, snow, shore, deepWater, reflectionTint;
    float snowLineFactor;
    ecosystemPalette(G.info.w, grass, rock, snow, shore, deepWater, reflectionTint, snowLineFactor);
    float snowLine = snowLineFactor * G.terrainA.x;
    float snowMix = smoothstep(snowLine, snowLine + 6.0, p.y - slope * 10.0 + variation * 2.0);

    float3 albedo = lerp(grass, rock, rockMix);
    albedo = lerp(albedo, snow, snowMix);
    if (G.terrainB.w > 0.5)
    {
        float shoreMix = 1.0 - smoothstep(G.terrainB.z, G.terrainB.z + 2.5, p.y);
        albedo = lerp(albedo, shore, 0.6 * shoreMix);
    }
#if SEEDLAB_WORLD
    albedo = applyWorldMaterials(albedo, p, n);
#endif
#if SEEDLAB_NEXT
    float3 emission = float3(0.0, 0.0, 0.0);
    applyNextMaterials(albedo, p, n, emission);
#endif

    float3 sunDir = G.sunDir.xyz;
    float ndl = max(dot(n, sunDir), 0.0);
    float visibility = 0.0;
    if (ndl > 0.0)
        visibility = shadowVisibility(p, sunDir, int(G.misc.w), maxHeight);
    float3 ambient = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, 0.5) * G.sunColor.w;
    float3 direct = G.sunColor.rgb * (G.sunDir.w * ndl * visibility);
#if SEEDLAB_NEXT
    return albedo * (ambient + direct) + emission;
#else
    return albedo * (ambient + direct);
#endif
}

// Spectral water sample: height and surface gradient (d/dx, d/dz).
float3 waterSample(float x, float z)
{
    float3 result = float3(G.terrainB.z, 0.0, 0.0);
    uint count = uint(G.waterA.y + 0.5);
    float t = G.camFwd.w;
    for (uint i = 0; i < count; ++i)
    {
        Wave w = waves[i];
        float theta = w.kx * x + w.kz * z - w.omega * t + w.phase;
        float s = sin(theta);
        float c = cos(theta);
        result.x += w.amplitude * c;
        result.y -= w.amplitude * w.kx * s;
        result.z -= w.amplitude * w.kz * s;
    }
    return result;
}

// --- Shallow-water surface sampling from the simulated grid (model id 2) --------------------------------------
int shallowWrap(int x, int n)
{
    if (G.shallowB.z < 0.5)
    {
        x = x % n;
        if (x < 0)
            x += n;
        return x;
    }
    return clamp(x, 0, n - 1);
}

float shallowEtaAt(float x, float z)
{
    int n = int(G.shallowA.x + 0.5);
    float domain = G.shallowA.y;
    float halfDomain = domain * 0.5;
    float cx = G.shallowA.z;
    float cz = G.shallowA.w;
    if (G.shallowB.z > 0.5)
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
    int iA = shallowWrap(i0, n);
    int iB = shallowWrap(i0 + 1, n);
    int jA = shallowWrap(j0, n);
    int jB = shallowWrap(j0 + 1, n);
    float e00 = simState[jA * n + iA].eta;
    float e10 = simState[jA * n + iB].eta;
    float e01 = simState[jB * n + iA].eta;
    float e11 = simState[jB * n + iB].eta;
    return lerp(lerp(e00, e10, fx), lerp(e01, e11, fx), fz);
}

float shallowSurfaceHeight(float x, float z) { return G.terrainB.z + shallowEtaAt(x, z); }

#if SEEDLAB_NEXT
// v11 bilinear erosion height delta; same grid wrapping as shallowEtaAt, reads SimCell.height.
float erosionHeightAt(float x, float z)
{
    if (G.shallowB.w <= 0.5)
        return 0.0;
    int n = int(G.shallowA.x + 0.5);
    if (n <= 0)
        return 0.0;
    float domain = G.shallowA.y;
    float halfDomain = domain * 0.5;
    float cx = G.shallowA.z;
    float cz = G.shallowA.w;
    bool closed = G.shallowB.z > 0.5;
    if (closed)
    {
        if (x < cx - halfDomain || x > cx + halfDomain || z < cz - halfDomain || z > cz + halfDomain)
            return 0.0;
    }
    float invDx = float(n) / domain;
    float gx = (x - (cx - halfDomain)) * invDx - 0.5;
    float gz = (z - (cz - halfDomain)) * invDx - 0.5;
    int i0 = int(floor(gx + 0.5));
    int j0 = int(floor(gz + 0.5));
    // Power-of-two grids (default 128) avoid signed integer modulo per terrainHeight call.
    int mask = n - 1;
    bool fastWrap = !closed && (n & mask) == 0;
    int i = fastWrap ? (i0 & mask) : shallowWrap(i0, n);
    int j = fastWrap ? (j0 & mask) : shallowWrap(j0, n);
    // Nearest-cell sample: one load per terrainHeight call instead of four (v11 erosion is smooth/slow).
    return simState[j * n + i].height;
}
#endif

// Returns (height, gradient x, gradient z), mirroring synthesis::shallowWaterSample.
float3 shallowWaterSample(float x, float z)
{
    float h = shallowSurfaceHeight(x, z);
    float n = float(int(G.shallowA.x + 0.5));
    float dx = G.shallowA.y / n;
    float eps = dx * 0.75;
    float eL = shallowEtaAt(x - eps, z);
    float eR = shallowEtaAt(x + eps, z);
    float eD = shallowEtaAt(x, z - eps);
    float eU = shallowEtaAt(x, z + eps);
    return float3(h, (eR - eL) / (2.0 * eps), (eU - eD) / (2.0 * eps));
}

bool intersectTerrain(float3 ro, float3 rd, int maxSteps, float minH, float maxH, out float tHit);

// Snell refraction from air (n=1) into water; ior=1 leaves the direction unchanged.
float3 refractRay(float3 incident, float3 normal, float ior)
{
    float eta = 1.0 / ior;
    float cosI = max(-dot(incident, normal), 0.0);
    float k = max(0.0, 1.0 - eta * eta * (1.0 - cosI * cosI));
    float3 r = incident * eta + normal * (eta * cosI - sqrt(k));
    return normalize(r);
}

float3 shadeWater(float3 p, float3 rd)
{
    uint seed = G.info.x;
    float3 grass, rock, snow, shore, deepWater, reflectionTint;
    float snowLineFactor;
    ecosystemPalette(G.info.w, grass, rock, snow, shore, deepWater, reflectionTint, snowLineFactor);
    float3 wn;
    if (G.waterA.x > 1.5)
    {
        float3 ws = shallowWaterSample(p.x, p.z);
        wn = normalize(float3(-ws.y, 1.0, -ws.z));
    }
    else if (G.waterA.x > 0.5)
    {
        float3 ws = waterSample(p.x, p.z);
        wn = normalize(float3(-ws.y, 1.0, -ws.z));
    }
    else
    {
        float rippleScale = 0.35;
        float animate = G.camFwd.w * G.cloudsB.z;
        float px = p.x + animate * 2.0;
        float pz = p.z - animate * 1.1;
        float n0 = valueNoise(px * rippleScale, pz * rippleScale, seed + 91u);
        float nx = valueNoise((px + 0.5) * rippleScale, pz * rippleScale, seed + 91u) - n0;
        float nz = valueNoise(px * rippleScale, (pz + 0.5) * rippleScale, seed + 91u) - n0;
        wn = normalize(float3(-nx * 2.0, 1.0, -nz * 2.0));
    }

    float dn = dot(rd, wn);
    float3 reflDir = rd - wn * (2.0 * dn);
    if (reflDir.y < 0.03)
        reflDir.y = 0.03;
    reflDir = normalize(reflDir);

    float3 reflected = skyColor(reflDir) * reflectionTint;
    float cosI = max(-dn, 0.0);
    float fresnel = 0.03 + 0.55 * pow(1.0 - cosI, 5.0);
    float3 ambient = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, 0.5) * G.sunColor.w;
    float3 deep = deepWater * (ambient + G.sunColor.rgb * (G.sunDir.w * 0.35));
    float3 color = lerp(deep, reflected, fresnel);
    float spec = pow(max(dot(reflDir, G.sunDir.xyz), 0.0), 350.0) * 2.5 * G.sunDir.w;
    color = color + G.sunColor.rgb * spec;
    return color;
}

#if SEEDLAB_NEXT
void resolveCaveHit(float3 ro, float3 rd, int maxSteps, float minH, float maxH, inout bool hit, inout float tHit,
                    out bool caveWall, out float3 caveNormal);
float3 shadeCaveWall(float3 p, float3 rd, float3 n);
#endif

float3 shadeWaterOptics(float3 p, float3 rd, float maxH)
{
    uint seed = G.info.x;
    float3 grass, rock, snow, shore, deepWater, reflectionTint;
    float snowLineFactor;
    ecosystemPalette(G.info.w, grass, rock, snow, shore, deepWater, reflectionTint, snowLineFactor);
    float3 wn;
    if (G.waterA.x > 1.5)
    {
        float3 ws = shallowWaterSample(p.x, p.z);
        wn = normalize(float3(-ws.y, 1.0, -ws.z));
    }
    else if (G.waterA.x > 0.5)
    {
        float3 ws = waterSample(p.x, p.z);
        wn = normalize(float3(-ws.y, 1.0, -ws.z));
    }
    else
    {
        float rippleScale = 0.35;
        float animate = G.camFwd.w * G.cloudsB.z;
        float px = p.x + animate * 2.0;
        float pz = p.z - animate * 1.1;
        float n0 = valueNoise(px * rippleScale, pz * rippleScale, seed + 91u);
        float nx = valueNoise((px + 0.5) * rippleScale, pz * rippleScale, seed + 91u) - n0;
        float nz = valueNoise(px * rippleScale, (pz + 0.5) * rippleScale, seed + 91u) - n0;
        wn = normalize(float3(-nx * 2.0, 1.0, -nz * 2.0));
    }

    float dn = dot(rd, wn);
    float3 reflDir = rd - wn * (2.0 * dn);
    if (reflDir.y < 0.03)
        reflDir.y = 0.03;
    reflDir = normalize(reflDir);

    float3 reflected = skyColor(reflDir) * reflectionTint;
    float cosI = max(-dn, 0.0);
    float3 ambient = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, 0.5) * G.sunColor.w;
    float3 deep = deepWater * (ambient + G.sunColor.rgb * (G.sunDir.w * 0.35));
    float3 refracted = deep;
    float3 rt = refractRay(rd, wn, G.opticsB.x);
    float offset = 0.05;
    float3 underwaterOrigin = p + rt * offset;
    float tSeabed = 0.0;
    float minH = -0.35 * G.terrainA.x - 0.01;
    bool seabedHit = intersectTerrain(underwaterOrigin, rt, int(G.misc.z), minH, maxH, tSeabed);
#if SEEDLAB_NEXT
    bool seabedCaveWall = false;
    float3 seabedCaveNormal = float3(0.0, 1.0, 0.0);
    if (seabedHit && G.worldA.x > 0.5)
        resolveCaveHit(underwaterOrigin, rt, int(G.misc.z), minH, maxH, seabedHit, tSeabed, seabedCaveWall,
                       seabedCaveNormal);
#endif
    if (seabedHit)
    {
        float3 q = underwaterOrigin + rt * tSeabed;
        float3 seabed;
#if SEEDLAB_NEXT
        if (seabedCaveWall)
            seabed = shadeCaveWall(q, rt, seabedCaveNormal);
        else
            seabed = shadeTerrain(q, maxH);
#else
        seabed = shadeTerrain(q, maxH);
#endif
        float dist = offset + tSeabed;
        float3 transmittance = float3(exp(-G.opticsA.y * dist), exp(-G.opticsA.z * dist), exp(-G.opticsA.w * dist));
        refracted = seabed * transmittance + deep * (float3(1.0, 1.0, 1.0) - transmittance);
    }
    float f0 = saturate(G.opticsB.y);
    float fresnel = f0 + (1.0 - f0) * pow(1.0 - cosI, 5.0);
    float3 color = lerp(refracted, reflected, fresnel);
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

#if SEEDLAB_GEOMETRY
static const float3 TETRA_NORMALS[4] = {
    float3(-0.577350269, -0.577350269, -0.577350269),
    float3(-0.577350269, 0.577350269, 0.577350269),
    float3(0.577350269, -0.577350269, 0.577350269),
    float3(0.577350269, 0.577350269, -0.577350269),
};
static const float3 DODECA_NORMALS[12] = {
    float3(0.0, -0.525731112, -0.850650808), float3(-0.525731112, -0.850650808, 0.0),
    float3(-0.850650808, 0.0, -0.525731112), float3(0.0, -0.525731112, 0.850650808),
    float3(-0.525731112, 0.850650808, 0.0),  float3(0.850650808, 0.0, -0.525731112),
    float3(0.0, 0.525731112, -0.850650808),  float3(0.525731112, -0.850650808, 0.0),
    float3(-0.850650808, 0.0, 0.525731112),  float3(0.0, 0.525731112, 0.850650808),
    float3(0.525731112, 0.850650808, 0.0),   float3(0.850650808, 0.0, 0.525731112),
};
static const float3 ICOSA_NORMALS[20] = {
    float3(-0.577350269, -0.577350269, -0.577350269), float3(0.0, -0.934172359, -0.356822090),
    float3(-0.356822090, 0.0, -0.934172359),          float3(0.356822090, 0.0, -0.934172359),
    float3(0.577350269, -0.577350269, -0.577350269),  float3(-0.934172359, -0.356822090, 0.0),
    float3(0.0, -0.934172359, 0.356822090),           float3(-0.577350269, -0.577350269, 0.577350269),
    float3(-0.577350269, 0.577350269, -0.577350269),  float3(-0.934172359, 0.356822090, 0.0),
    float3(0.577350269, -0.577350269, 0.577350269),   float3(-0.356822090, 0.0, 0.934172359),
    float3(0.356822090, 0.0, 0.934172359),            float3(0.0, 0.934172359, -0.356822090),
    float3(-0.577350269, 0.577350269, 0.577350269),   float3(0.0, 0.934172359, 0.356822090),
    float3(0.577350269, 0.577350269, -0.577350269),   float3(0.934172359, -0.356822090, 0.0),
    float3(0.934172359, 0.356822090, 0.0),            float3(0.577350269, 0.577350269, 0.577350269),
};

float sdSphere(float3 p, float r) { return length(p) - r; }

float sdEllipsoid(float3 p, float3 r)
{
    float k0 = length(p / r);
    float k1 = length(p / (r * r));
    return k0 * (k0 - 1.0) / max(k1, 1e-6);
}

float sdBox(float3 p, float3 size)
{
    float3 q = abs(p) - size * 0.5;
    float3 qp = max(q, float3(0.0, 0.0, 0.0));
    return length(qp) + min(max(q.x, max(q.y, q.z)), 0.0);
}

float sdTorus(float3 p, float majorRadius, float minorRadius)
{
    float q = sqrt(p.x * p.x + p.z * p.z) - majorRadius;
    return sqrt(q * q + p.y * p.y) - minorRadius;
}

float sdCapsule(float3 p, float radius, float height)
{
    float halfSegment = max(0.0, height * 0.5 - radius);
    float y = p.y - clamp(p.y, -halfSegment, halfSegment);
    return sqrt(p.x * p.x + p.z * p.z + y * y) - radius;
}

float sdRegularPolygon2D(float px, float pz, float sides, float radius)
{
    float len = sqrt(px * px + pz * pz);
    float an = 3.14159265358979 / sides;
    float apothem = radius * cos(an);
    if (len < 1e-6)
        return -apothem;
    float seg = 6.28318530717959 / sides;
    float a = atan2(pz, px);
    float wrapped = a - seg * floor(a / seg + 0.5);
    float qx = len * cos(wrapped);
    float qy = len * sin(wrapped);
    float halfEdge = radius * sin(an);
    float dx = qx - apothem;
    float dy = abs(qy) - halfEdge;
    float ox = max(dx, 0.0);
    float oy = max(dy, 0.0);
    return sqrt(ox * ox + oy * oy) + min(max(dx, dy), 0.0);
}

float sdPrism(float3 p, uint sides, float height, float rBottom, float rTop)
{
    float halfH = height * 0.5;
    float t = clamp((p.y + halfH) / height, 0.0, 1.0);
    float rAt = rBottom + (rTop - rBottom) * t;
    float d2 = sdRegularPolygon2D(p.x, p.z, float(sides), rAt);
    float slope = (rTop - rBottom) / height;
    float cosSlope = 1.0 / sqrt(1.0 + slope * slope);
    return max(d2 * cosSlope, abs(p.y) - halfH);
}

float sdHyperboloid(float3 p, float radius, float topRadius, float height)
{
    float halfH = height * 0.5;
    float k = (topRadius * topRadius - radius * radius) / (halfH * halfH);
    float y = clamp(p.y, -halfH, halfH);
    float rAt = sqrt(max(0.0, radius * radius + k * y * y));
    float radial = sqrt(p.x * p.x + p.z * p.z) - rAt;
    float slope = (k * y) / max(rAt, 1e-4);
    float dSide = radial / sqrt(1.0 + slope * slope);
    return max(dSide * 0.7, abs(p.y) - halfH);
}

float sdTetra(float3 p)
{
    float d = -1e30;
    for (int i = 0; i < 4; ++i)
        d = max(d, dot(p, TETRA_NORMALS[i]) - 1.0 / 3.0);
    return d;
}

float sdDodeca(float3 p)
{
    float d = -1e30;
    for (int i = 0; i < 12; ++i)
        d = max(d, dot(p, DODECA_NORMALS[i]) - 0.982246946);
    return d;
}

float sdIcosa(float3 p)
{
    float d = -1e30;
    for (int i = 0; i < 20; ++i)
        d = max(d, dot(p, ICOSA_NORMALS[i]) - 0.794654472);
    return d;
}

float geometryShapeSdf(GeomShape shape, float3 local)
{
    uint kind = uint(shape.a.x + 0.5);
    uint sides = uint(shape.a.z + 0.5);
    if (kind == 0u)
        return sdSphere(local, shape.b.w);
    if (kind == 1u)
        return sdEllipsoid(local, shape.c.xyz);
    if (kind == 2u)
        return sdBox(local, shape.c.xyz);
    if (kind == 3u)
        return sdPrism(local, sides, shape.c.y, shape.b.w, shape.c.x);
    if (kind == 4u)
        return sdPrism(local, sides, shape.c.y, shape.b.w, 0.0);
    if (kind == 5u)
        return sdPrism(local, sides, shape.c.y, shape.b.w, shape.b.w);
    if (kind == 6u)
        return sdTorus(local, shape.b.w, shape.c.x);
    if (kind == 7u)
        return sdCapsule(local, shape.b.w, shape.c.x);
    if (kind == 8u)
        return sdHyperboloid(local, shape.b.w, shape.c.x, shape.c.y);
    if (kind == 9u)
    {
        float3 q = local / shape.b.w;
        return sdTetra(q) * shape.b.w;
    }
    if (kind == 10u)
    {
        float3 q = local / shape.b.w;
        return (abs(q.x) + abs(q.y) + abs(q.z) - 1.0) * (shape.b.w / sqrt(3.0));
    }
    if (kind == 11u)
    {
        float3 q = local / shape.b.w;
        return sdDodeca(q) * shape.b.w;
    }
    {
        float3 q = local / shape.b.w;
        return sdIcosa(q) * shape.b.w;
    }
}

float3 gcdRotateX(float3 v, float a)
{
    float c = cos(a), s = sin(a);
    return float3(v.x, c * v.y - s * v.z, s * v.y + c * v.z);
}
float3 gcdRotateY(float3 v, float a)
{
    float c = cos(a), s = sin(a);
    return float3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}
float3 gcdRotateZ(float3 v, float a)
{
    float c = cos(a), s = sin(a);
    return float3(c * v.x - s * v.y, s * v.x + c * v.y, v.z);
}
float3 geometryInverseRotate(float3 v, float3 deg)
{
    const float deg2rad = 0.017453292519943295;
    v = gcdRotateZ(v, -deg.z * deg2rad);
    v = gcdRotateY(v, -deg.y * deg2rad);
    v = gcdRotateX(v, -deg.x * deg2rad);
    return v;
}
float3 geometryShapeCenterAt(GeomShape shape, float time)
{
    if (shape.d.w > 0.0)
    {
        float angle = (shape.f.w + shape.e.w * time) * 0.017453292519943295;
        return float3(shape.f.x + cos(angle) * shape.d.w, shape.f.y, shape.f.z + sin(angle) * shape.d.w);
    }
    return shape.b.xyz;
}

float geometrySdf(float3 p)
{
    float acc = 0.0;
    bool first = true;
    uint count = uint(G.geomA.x + 0.5);
    for (uint i = 0; i < count; ++i)
    {
        GeomShape shape = geomShapes[i];
        float3 local = p - shape.b.xyz;
        if (G.geomB.y > 0.5)
        {
            float3 ang = shape.d.xyz + shape.e.xyz * G.camFwd.w;
            local = geometryInverseRotate(p - geometryShapeCenterAt(shape, G.camFwd.w), ang);
        }
        float d = geometryShapeSdf(shape, local);
        uint combine = uint(shape.a.y + 0.5);
        if (combine == 0u)
            acc = first ? d : min(acc, d);
        else if (combine == 1u)
            acc = max(acc, -d);
        else
            acc = max(acc, d);
        first = false;
    }
    return acc;
}

bool intersectGeometry(float3 ro, float3 rd, out float tHit, out float3 normal)
{
    tHit = 0.0;
    normal = float3(0.0, 1.0, 0.0);
    if (G.geomA.x < 0.5)
        return false;
    float3 center = G.geomA.yzw;
    float boundsRadius = G.geomB.x;
    float3 oc = ro - center;
    float b = dot(oc, rd);
    float c = dot(oc, oc) - boundsRadius * boundsRadius;
    float disc = b * b - c;
    if (disc < 0.0)
        return false;
    float sq = sqrt(disc);
    float t = max(-b - sq, 0.0);
    float tEnd = -b + sq;
    if (tEnd < t)
        return false;
    bool hit = false;
    for (int i = 0; i < 80; ++i)
    {
        float3 p = ro + rd * t;
        float d = geometrySdf(p);
        if (d < 0.002)
        {
            hit = true;
            break;
        }
        t += max(d * 0.75, 0.004);
        if (t > tEnd)
            break;
    }
    if (!hit)
        return false;
    float3 p = ro + rd * t;
    float e = 0.01;
    float3 grad = float3(geometrySdf(p + float3(e, 0.0, 0.0)) - geometrySdf(p - float3(e, 0.0, 0.0)),
                         geometrySdf(p + float3(0.0, e, 0.0)) - geometrySdf(p - float3(0.0, e, 0.0)),
                         geometrySdf(p + float3(0.0, 0.0, e)) - geometrySdf(p - float3(0.0, 0.0, e)));
    normal = normalize(grad);
    tHit = t;
    return true;
}

float3 shadeGeometry(float3 p, float3 rd, float3 n, float maxH)
{
    float3 albedo = float3(0.82, 0.79, 0.73);
    float ndl = max(dot(n, G.sunDir.xyz), 0.0);
    float visibility = 0.0;
    if (ndl > 0.0)
        visibility = shadowVisibility(p, G.sunDir.xyz, int(G.misc.w), maxH);
    float3 ambient = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, 0.5) * G.sunColor.w;
    float3 direct = G.sunColor.rgb * (G.sunDir.w * ndl * visibility);
    float3 color = albedo * (ambient + direct);
    float rim = pow(1.0 - max(dot(n, -rd), 0.0), 3.0);
    color = color + albedo * (rim * 0.28);
    return color;
}
#endif

#if SEEDLAB_NEXT
bool caveContains(float3 p)
{
    uint count = uint(G.worldA.x + 0.5);
    for (uint i = 0; i < count; ++i)
    {
        WorldOp op = worldOps[i];
        if (uint(op.a.x + 0.5) != 7u)
            continue;
        float3 center = float3(op.a.y, op.a.z, op.a.w);
        float3 q = (p - center) / op.b.xyz;
        if (dot(q, q) < 1.0)
            return true;
    }
    return false;
}

bool caveExitAt(float3 ro, float3 rd, float tInside, out float tExit, out float3 caveNormal)
{
    tExit = 0.0;
    caveNormal = float3(0.0, 1.0, 0.0);
    float bestT = 0.0;
    int bestIndex = -1;
    uint count = uint(G.worldA.x + 0.5);
    for (uint i = 0; i < count; ++i)
    {
        WorldOp op = worldOps[i];
        if (uint(op.a.x + 0.5) != 7u)
            continue;
        float3 center = float3(op.a.y, op.a.z, op.a.w);
        float3 radii = op.b.xyz;
        float3 pIn = ro + rd * tInside;
        float3 q = (pIn - center) / radii;
        if (dot(q, q) >= 1.0)
            continue;
        float3 o = (ro - center) / radii;
        float3 d = rd / radii;
        float A = dot(d, d);
        float B = 2.0 * dot(o, d);
        float C = dot(o, o) - 1.0;
        float disc = B * B - 4.0 * A * C;
        if (disc < 0.0)
            continue;
        float tOut = (-B + sqrt(disc)) / (2.0 * A);
        if (tOut > bestT)
        {
            bestT = tOut;
            bestIndex = int(i);
        }
    }
    if (bestIndex < 0)
        return false;
    WorldOp op = worldOps[uint(bestIndex)];
    float3 center = float3(op.a.y, op.a.z, op.a.w);
    float3 radii = op.b.xyz;
    float3 pOut = ro + rd * bestT;
    float3 outward = (pOut - center) / (radii * radii);
    caveNormal = -normalize(outward);
    tExit = bestT;
    return true;
}

void resolveCaveHit(float3 ro, float3 rd, int maxSteps, float minH, float maxH, inout bool hit, inout float tHit,
                    out bool caveWall, out float3 caveNormal)
{
    caveWall = false;
    caveNormal = float3(0.0, 1.0, 0.0);
    if (G.worldA.x < 0.5)
        return;
    for (int guard = 0; guard < 4; ++guard)
    {
        if (!hit || !caveContains(ro + rd * tHit))
            break;
        float tOut = 0.0;
        float3 nOut = float3(0.0, 1.0, 0.0);
        if (!caveExitAt(ro, rd, tHit, tOut, nOut))
            break;
        float3 q = ro + rd * tOut;
        if (q.y <= terrainHeight(q.x, q.z))
        {
            tHit = tOut;
            caveWall = true;
            caveNormal = nOut;
            break;
        }
        float offset = 0.02;
        float3 resumed = q + rd * offset;
        float t2 = 0.0;
        if (intersectTerrain(resumed, rd, maxSteps, minH, maxH, t2))
        {
            hit = true;
            tHit = tOut + offset + t2;
        }
        else
        {
            hit = false;
            break;
        }
    }
}

float3 shadeCaveWall(float3 p, float3 rd, float3 n)
{
    float rock = valueNoise(p.x * 0.22 + p.y * 0.13, p.z * 0.22 - p.y * 0.11, G.info.x + 601u);
    float3 albedo = lerp(float3(0.15, 0.13, 0.12), float3(0.32, 0.27, 0.23), rock);
    float3 ambient = lerp(G.skyHorizon.rgb, G.skyZenith.rgb, 0.5) * G.sunColor.w;
    float ndl = max(dot(n, G.sunDir.xyz), 0.0);
    float3 direct = G.sunColor.rgb * (G.sunDir.w * ndl * 0.25);
    float3 color = albedo * (ambient * 0.55 + direct);
    float rim = pow(1.0 - max(dot(n, -rd), 0.0), 3.0);
    color = color + float3(0.10, 0.11, 0.14) * (rim * 0.35);
    return color;
}

float3 applyEruptions(float3 color, float3 ro, float3 rd, float sceneDist)
{
    uint count = uint(G.worldA.x + 0.5);
    for (uint i = 0; i < count; ++i)
    {
        WorldOp op = worldOps[i];
        if (uint(op.a.x + 0.5) != 10u)
            continue;
        float cx = op.a.y;
        float cz = op.a.z;
        float baseY = op.a.w;
        float radius = op.b.x;
        float height = op.b.y;
        float intensity = op.b.z;
        if (intensity <= 0.0)
            continue;
        float maxRadius = radius * 1.25;
        float a = rd.x * rd.x + rd.z * rd.z;
        if (a <= 1e-8)
            continue;
        float ox = ro.x - cx;
        float oz = ro.z - cz;
        float b = 2.0 * (ox * rd.x + oz * rd.z);
        float c = ox * ox + oz * oz - maxRadius * maxRadius;
        float disc = b * b - 4.0 * a * c;
        if (disc < 0.0)
            continue;
        float sq = sqrt(disc);
        float t0 = (-b - sq) / (2.0 * a);
        float t1 = (-b + sq) / (2.0 * a);
        float yMin = baseY;
        float yMax = baseY + height;
        if (abs(rd.y) < 1e-5)
        {
            if (ro.y < yMin || ro.y > yMax)
                continue;
        }
        else
        {
            float ty0 = (yMin - ro.y) / rd.y;
            float ty1 = (yMax - ro.y) / rd.y;
            t0 = max(t0, min(ty0, ty1));
            t1 = min(t1, max(ty0, ty1));
        }
        if (t1 <= t0 || t1 <= 0.01)
            continue;
        float tEnter = max(t0, 0.01);
        if (tEnter > sceneDist)
            continue;
        float tEnd = min(t1, sceneDist);
        if (tEnd <= tEnter)
            continue;
        float tMid = 0.5 * (tEnter + tEnd);
        float3 p = ro + rd * tMid;
        float hFrac = clamp((p.y - baseY) / max(height, 0.01), 0.0, 1.0);
        float spread = radius * (0.30 + 0.85 * hFrac);
        float radial = sqrt((p.x - cx) * (p.x - cx) + (p.z - cz) * (p.z - cz)) / max(spread, 0.001);
        float radialFall = saturate(1.0 - radial * radial);
        float n1 = valueNoise(p.x * 0.18 + G.camFwd.w * 0.10, p.y * 0.22 - G.camFwd.w * 0.26, G.info.x + 1301u);
        float n2 = valueNoise(p.x * 0.37 - G.camFwd.w * 0.07 + p.y * 0.11, p.z * 0.39 + p.y * 0.17, G.info.x + 1309u);
        float density = smoothstep(0.25, 0.75, n1 * 0.55 + n2 * 0.25 + radialFall * 0.55) * smoothstep(0.0, 0.06, hFrac);
        float thickness = saturate((tEnd - tEnter) / (2.0 * radius + 0.001));
        float alpha = saturate(density * intensity * 0.95 * (0.55 + 0.45 * thickness));
        if (alpha <= 0.0)
            continue;
        float hotMask = (1.0 - smoothstep(0.0, 0.26, hFrac)) * (0.45 + 0.55 * smoothstep(0.25, 0.75, n1));
        float sparkN = valueNoise(p.x * 1.6 + G.camFwd.w * 0.9 + p.y * 0.7,
                                  p.z * 1.4 - G.camFwd.w * 1.5 - p.y * 0.5, G.info.x + 1319u);
        float spark = smoothstep(0.78, 0.93, sparkN) * (1.0 - smoothstep(0.08, 0.62, hFrac)) *
                      smoothstep(0.15, 0.65, radialFall);
        float3 dark = float3(0.09, 0.085, 0.09);
        float3 hot = float3(1.0, 0.33, 0.05);
        float3 smoke = lerp(dark, hot, saturate(hotMask * 0.75 + spark));
        smoke = applyFog(smoke, rd, tMid, p.y);
        color = lerp(color, smoke, alpha);
        color = color + hot * (hotMask * alpha * 0.30 + spark * alpha * 1.4);
    }
    return color;
}
#endif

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
#if SEEDLAB_NEXT
    bool caveWall = false;
    float3 caveNormal = float3(0.0, 1.0, 0.0);
    if (G.worldA.x > 0.5)
        resolveCaveHit(ro, rd, int(G.misc.z), minH, maxH, hit, tHit, caveWall, caveNormal);
#endif

    float tWater = 1e30;
    bool waterHit = false;
    if (G.terrainB.w > 0.5 && rd.y < -1e-6)
    {
        float tw = (G.terrainB.z - ro.y) / rd.y;
        if (G.waterA.x > 0.5)
        {
            for (int iteration = 0; iteration < 5; ++iteration)
            {
                float3 q = ro + rd * tw;
                float h = (G.waterA.x > 1.5) ? shallowSurfaceHeight(q.x, q.z) : waterSample(q.x, q.z).x;
                float next = (h - ro.y) / rd.y;
                tw = 0.5 * tw + 0.5 * next;
                if (!(tw > 0.01) || tw > MAX_RAY_DISTANCE)
                    break;
            }
        }
        if (tw > 0.0 && tw < MAX_RAY_DISTANCE)
        {
            tWater = tw;
            waterHit = true;
        }
    }

    float tObject = 1e30;
    float3 objectCenter = float3(0.0, 0.0, 0.0);
    float objectRadius = 0.0;
    float objectCharge = 0.0;
    bool hitObject = intersectObjects(ro, rd, tObject, objectCenter, objectRadius, objectCharge);

#if SEEDLAB_GEOMETRY
    float tGeom = 0.0;
    float3 nGeom = float3(0.0, 1.0, 0.0);
    bool geomHit = false;
    if (G.geomA.x > 0.5)
        geomHit = intersectGeometry(ro, rd, tGeom, nGeom);
#endif

    float3 color;
#if SEEDLAB_GEOMETRY
    if (geomHit && tGeom < tWater && (!hit || tGeom < tHit) && (!hitObject || tGeom < tObject))
    {
        float3 p = ro + rd * tGeom;
        color = shadeGeometry(p, rd, nGeom, maxH);
        color = applyFog(color, rd, tGeom, p.y);
    }
    else
#endif
    if (hitObject && tObject < tWater && (!hit || tObject < tHit))
    {
        float3 p = ro + rd * tObject;
        color = shadeObject(p, rd, objectCenter, objectRadius, objectCharge, maxH);
        color = applyFog(color, rd, tObject, p.y);
    }
    else if (waterHit && (!hit || tWater < tHit))
    {
        float3 p = ro + rd * tWater;
        if (G.opticsA.x > 0.5)
            color = shadeWaterOptics(p, rd, maxH);
        else
            color = shadeWater(p, rd);
        color = applyFog(color, rd, tWater, p.y);
    }
    else if (hit)
    {
        float3 p = ro + rd * tHit;
#if SEEDLAB_NEXT
        if (caveWall)
            color = shadeCaveWall(p, rd, caveNormal);
        else
            color = shadeTerrain(p, maxH);
#else
        color = shadeTerrain(p, maxH);
#endif
        color = applyFog(color, rd, tHit, p.y);
    }
    else
    {
        color = skyColor(rd);
    }
#if SEEDLAB_NEXT
    float sceneDist = 1e30;
    if (hit)
        sceneDist = min(sceneDist, tHit);
    if (waterHit)
        sceneDist = min(sceneDist, tWater);
    if (hitObject)
        sceneDist = min(sceneDist, tObject);
#if SEEDLAB_GEOMETRY
    if (geomHit)
        sceneDist = min(sceneDist, tGeom);
#endif
    color = applyEruptions(color, ro, rd, sceneDist);
#endif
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

#if SEEDLAB_WORLD
float3 applyWeatherOverlay(float3 color, uint2 px)
{
    float intensity = G.worldA.w;
    float kind = G.worldA.z;
    if (intensity <= 0.0 || kind < 0.5)
        return color;
    float cw = kind < 1.5 ? 18.0 : (kind < 2.5 ? 24.0 : 26.0);
    float ch = kind < 1.5 ? 64.0 : (kind < 2.5 ? 28.0 : 34.0);
    float sx = float(px.x) - G.worldB.y * float(px.y);
    float gx = sx / cw;
    float gy = float(px.y) / ch;
    float fx = floor(gx);
    float fy = floor(gy);
    int cx = int(fx);
    int cy = int(fy);
    float hx = hash2(cx, cy, G.info.x + 701u);
    float hy = hash2(cx, cy, G.info.x + 809u);
    float ha = hash2(cx, cy, G.info.x + 911u);
    if (ha > intensity)
        return color;
    float lxPx = (gx - fx) * cw;
    float lyPx = (gy - fy) * ch;
    float fall = hy + G.camFwd.w * G.worldB.z / ch;
    float particleY = frac(fall) * ch;
    float particleX = (0.15 + 0.7 * hx) * cw;
    float dx = lxPx - particleX;
    float dy = lyPx - particleY;
    bool hit = false;
    if (kind < 1.5)
        hit = abs(dx) <= 0.9 && dy <= 0.0 && dy >= -20.0;
    else
    {
        float r = kind < 2.5 ? 1.6 : 1.25;
        hit = dx * dx + dy * dy <= r * r;
    }
    if (!hit)
        return color;
    float alpha = kind < 1.5 ? 0.55 : (kind < 2.5 ? 0.8 : 0.7);
    float3 tint = kind < 1.5 ? float3(0.72, 0.80, 0.90) : float3(0.93, 0.95, 0.98);
    return lerp(color, tint, alpha);
}
#endif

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
#if SEEDLAB_WORLD
    color = applyWeatherOverlay(color, id.xy);
#endif
    outputImage[id.xy] = float4(color, 1.0);
}
