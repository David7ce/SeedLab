// The solid world: sphere-traced signed distance fields, lit by the pulsing core.
import common;

struct Hit { float d; float material; };

Hit nearer(Hit a, float d, float material)
{
    if (d < a.d) { a.d = d; a.material = material; }
    return a;
}

float torus(float3 p, float radius, float tube) { return length(float2(length(p.xz) - radius, p.y)) - tube; }

Hit map(float3 p)
{
    float t = G.camUp.w;
    float r = length(p);
    Hit h = { 1e9, 0.0 };

    // Core: a small wobbling sphere, the only light source.
    h = nearer(h, r - (0.55 + 0.16 * G.audio.x + 0.04 * sin(9.0 * p.x + 3.0 * t) * sin(9.0 * p.y - 2.0 * t)), 1.0);

    // Shell: a sphere carved by a rotating gyroid. Scaled to stay a safe distance bound.
    float shell = abs(r - SHELL_RADIUS) - 0.09;
    if (shell < 0.3 && r > 0.001)
        shell = max(shell, -shellPattern(p / r) * 0.17);
    h = nearer(h, shell, 2.0);

    // Three gyroscopic rings.
    if (r > 2.3 && r < 4.6)
    {
        for (int i = 0; i < 3; ++i)
        {
            float3 q = p;
            q.xy = mul(rot2(t * (0.23 + 0.09 * i) + 2.1 * i), q.xy);
            q.yz = mul(rot2(t * (0.17 - 0.07 * i) + 1.3 * i), q.yz);
            h = nearer(h, torus(q, 2.75 + 0.48 * i, 0.045), 3.0);
        }
    }
    else
        h = nearer(h, r <= 2.3 ? 2.75 - 0.045 - r : r - 4.3, 3.0);

    // Ground and a field of pillars that rise with the bass.
    h = nearer(h, p.y + 3.4, 4.0);
    float2 cell = round(p.xz / 3.2);
    if (length(cell) > 2.6)
    {
        float2 local = p.xz - cell * 3.2;
        uint seed = pcg(uint(int(cell.x) + 4096) + pcg(uint(int(cell.y) + 4096)));
        float height = 0.3 + 3.2 * hash1(seed) * hash1(seed + 1u) * (0.8 + 0.35 * G.audio.w);
        float3 q = float3(local.x, p.y + 3.4 - height * 0.5, local.y);
        float3 d = abs(q) - float3(0.42, height * 0.5, 0.42);
        float box = length(max(d, 0.0)) + min(max(d.x, max(d.y, d.z)), 0.0) - 0.05;
        // Never step past the neighbouring cell.
        h = nearer(h, min(box, 1.6 - max(abs(local.x), abs(local.y)) + 0.5), 5.0);
    }
    return h;
}

float3 normalAt(float3 p, float e)
{
    const float2 k = float2(1, -1);
    return normalize(k.xyy * map(p + k.xyy * e).d + k.yyx * map(p + k.yyx * e).d +
                     k.yxy * map(p + k.yxy * e).d + k.xxx * map(p + k.xxx * e).d);
}

// Light from the core reaches a point only through the openings of the shell.
float coreVisibility(float3 p)
{
    if (length(p) < SHELL_RADIUS)
        return 1.0;
    return smoothstep(0.02, -0.12, shellPattern(normalize(p)));
}

float occlusion(float3 p, float3 n)
{
    float sum = 0.0, weight = 1.0;
    for (int i = 1; i <= 4; ++i)
    {
        float d = 0.09 * i;
        sum += weight * max(d - map(p + n * d).d, 0.0);
        weight *= 0.65;
    }
    return saturate(1.0 - 2.2 * sum);
}

float3 sky(float3 rd)
{
    float3 color = lerp(float3(0.004, 0.006, 0.013), float3(0.012, 0.01, 0.03), saturate(rd.y + 0.5));
    float3 cell = floor(rd * 260.0);
    uint seed = pcg(uint(int(cell.x) + 512) + pcg(uint(int(cell.y) + 512) + pcg(uint(int(cell.z) + 512))));
    if (hash1(seed) > 0.9975)
        color += 0.5 * hash1(seed + 1u);
    return color;
}

float3 shade(float3 p, float3 rd, Hit hit, float t)
{
    if (hit.material < 1.5)
    {
        float fresnel = pow(1.0 - saturate(dot(-rd, normalAt(p, 0.002))), 2.0);
        return coreColor() * coreIntensity() * (2.2 + 4.0 * fresnel);
    }
    float3 n = normalAt(p, max(0.0015, 0.0006 * t));
    float3 toCore = -p;
    float dist = length(toCore);
    float3 l = toCore / dist;
    float3 albedo = hit.material < 2.5 ? float3(0.10, 0.11, 0.14)
                  : hit.material < 3.5 ? float3(0.35, 0.3, 0.26)
                  : float3(0.055, 0.06, 0.075);
    float gloss = hit.material < 3.5 ? 90.0 : 30.0;

    float light = coreIntensity() * 26.0 / (4.0 + dist * dist) * coreVisibility(p + n * 0.02);
    float diffuse = saturate(dot(n, l));
    float spec = pow(saturate(dot(n, normalize(l - rd))), gloss) * diffuse;
    float ao = occlusion(p, n);
    float rim = pow(1.0 - saturate(dot(n, -rd)), 4.0);

    float3 color = albedo * (diffuse * light * coreColor() + ao * (0.25 + 0.35 * n.y) * float3(0.16, 0.2, 0.34));
    color += coreColor() * spec * light * 0.6 + float3(0.05, 0.09, 0.16) * rim * ao;

    if (hit.material > 1.5 && hit.material < 2.5) // inner face of the shell glows
        color += coreColor() * saturate(-dot(n, p / max(length(p), 0.001))) * coreIntensity() * 0.5;
    if (hit.material > 2.5 && hit.material < 3.5) // ring segments light up on the snare
        color += palette(0.1 + 0.02 * dist) * G.audio.y * 1.6 * step(0.5, frac(atan2(p.z, p.x) * 3.0 + G.camUp.w));
    if (hit.material > 3.5)
    {
        // A wave of light leaves the centre on every beat.
        float wave = exp(-10.0 * abs(frac(length(p.xz) * 0.12 - G.music.x) - 0.5));
        float2 g = abs(frac(p.xz / 3.2) - 0.5);
        float edge = hit.material < 4.5 ? smoothstep(0.025, 0.0, min(g.x, g.y)) : step(abs(n.y), 0.5) * step(0.93, frac(p.y * 2.0));
        color += palette(0.6 + 0.015 * length(p.xz)) * edge * (0.03 + wave * (0.4 + 1.4 * G.music.w));
    }
    return color;
}

// One cone per 8x8 tile: marches while the whole cone is empty, so the pixels can skip that far.
[shader("compute")]
[numthreads(8, 8, 1)]
void cone(uint3 id: SV_DispatchThreadID)
{
    uint2 size;
    startImage.GetDimensions(size.x, size.y);
    if (any(id.xy >= size))
        return;
    float3 rd = cameraRay((float2(id.xy * 8) + 4.0) / G.screen.xy);
    float radius = 2.0 * G.camPos.w / G.screen.y * 6.0; // half diagonal of the tile, with margin
    float t = 0.1;
    for (uint i = 0; i < 64 && t < 70.0; ++i)
    {
        float d = map(G.camPos.xyz + rd * t).d - radius * t;
        if (d < 0.002 * t)
            break;
        t += d * 0.9;
    }
    startImage[id.xy] = t;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 id: SV_DispatchThreadID)
{
    if (any(id.xy >= uint2(G.screen.xy)))
        return;
    float3 ro = G.camPos.xyz;
    float3 rd = cameraRay((float2(id.xy) + 0.5) / G.screen.xy);
    float pixelSize = 2.0 * G.camPos.w / G.screen.y;

    const float FAR = 70.0;
    float t = startImage[id.xy / 8];
    Hit hit = { 1e9, 0.0 };
    bool found = false;
    for (uint i = 0; i < G.counts.w && t < FAR; ++i)
    {
        hit = map(ro + rd * t);
        if (hit.d < pixelSize * t * 0.5)
        {
            found = true;
            break;
        }
        t += hit.d * 0.9;
    }

    float3 color = sky(rd);
    if (found)
    {
        float3 p = ro + rd * t;
        color = lerp(color, shade(p, rd, hit, t), exp(-t * t * 0.0007));
    }
    else
        t = FAR;
    sceneImage[id.xy] = float4(color, t);
}
