// Particle life cycle and drawing, all on the GPU: init once, simulate, splat into a buffer.
import common;

// Most particles belong to three spiral arms in a disc; one in sixteen is loose dust above and below.
Particle spawn(uint index, uint salt)
{
    uint h = pcg(index + pcg(salt));
    bool dust = (index & 15u) == 0u;
    float u = hash1(h);
    float radius = SHELL_RADIUS + 0.5 + 5.0 * u * u;
    float spread = (hash1(h + 1u) - 0.5) * (hash1(h + 2u) - 0.5);
    float angle = float(index % 3u) * 2.0 * PI / 3.0 + radius * 1.15 + spread * 3.2 - G.camUp.w * 0.22;
    if (dust)
        angle = hash1(h + 1u) * 2.0 * PI;
    float height = (hash1(h + 3u) - 0.5) * (hash1(h + 4u) - 0.5) * (dust ? 16.0 : 1.1);
    Particle p;
    p.posLife = float4(radius * cos(angle), height, radius * sin(angle), 1.5 + 6.0 * hash1(h + 5u));
    p.velSeed = float4(-sin(angle), 0.0, cos(angle), hash1(h + 6u));
    return p;
}

// Height of the rippling disc surface the particles settle on.
float discHeight(float3 pos, float r)
{
    return 0.45 * sin(r * 1.7 - G.camUp.w * 1.3) * saturate(r - SHELL_RADIUS - 1.0);
}

[shader("compute")]
[numthreads(256, 1, 1)]
void init(uint3 id: SV_DispatchThreadID)
{
    if (id.x < G.counts.x)
        particles[id.x] = spawn(id.x, 0u);
}

[shader("compute")]
[numthreads(256, 1, 1)]
void simulate(uint3 id: SV_DispatchThreadID)
{
    if (id.x >= G.counts.x)
        return;
    Particle p = particles[id.x];
    float dt = min(G.camFwd.w, 0.05);
    float3 pos = p.posLife.xyz;
    float r = max(length(pos), 0.001);
    float3 radial = pos / r;

    float flat = max(length(pos.xz), 0.001);
    float3 tangent = float3(-pos.z, 0.0, pos.x) / flat;
    float3 force = tangent * (3.0 / sqrt(flat));                               // faster near the centre
    force += flowTex.SampleLevel(pos * 0.06 + float3(0, G.camUp.w * 0.012, 0), 0).xyz * (0.16 + 0.22 * G.music.w);
    force -= radial * max(r - 6.5, SHELL_RADIUS + 0.5 - r) * step(0.0, max(r - 6.5, SHELL_RADIUS + 0.5 - r)) * 1.2;
    if ((id.x & 15u) != 0u)
        force.y += (discHeight(pos, r) - pos.y) * 1.4;
    force += radial * G.audio.x * 5.0 * p.velSeed.w * step(r, SHELL_RADIUS + 2.0); // kick pushes out

    float3 vel = lerp(p.velSeed.xyz, force, 1.0 - exp(-dt * 2.5));
    pos += vel * dt;
    float life = p.posLife.w - dt;
    r = length(pos);
    if (r < SHELL_RADIUS + 0.05)
        pos *= (SHELL_RADIUS + 0.05) / max(r, 0.001);

    if (life <= 0.0 || r > 12.0)
        particles[id.x] = spawn(id.x, G.counts.y + 1u);
    else
    {
        p.posLife = float4(pos, life);
        p.velSeed.xyz = vel;
        particles[id.x] = p;
    }
}

void add(int2 px, float3 color)
{
    int2 size = int2(G.screen.xy);
    if (any(px < 0) || any(px >= size))
        return;
    uint base = uint(px.y * size.x + px.x) * 3u;
    uint3 fixedColor = uint3(color * 256.0 + 0.5);
    if (all(fixedColor == 0u))
        return; // most faint particles round to nothing: skip the atomics
    InterlockedAdd(accum[base + 0], fixedColor.r);
    InterlockedAdd(accum[base + 1], fixedColor.g);
    InterlockedAdd(accum[base + 2], fixedColor.b);
}

[shader("compute")]
[numthreads(256, 1, 1)]
void splat(uint3 id: SV_DispatchThreadID)
{
    if (id.x >= G.counts.x)
        return;
    Particle p = particles[id.x];
    float3 v = p.posLife.xyz - G.camPos.xyz;
    float z = dot(v, G.camFwd.xyz);
    if (z < 0.2)
        return;
    float2 ndc = float2(dot(v, G.camRight.xyz) / (z * G.camPos.w * G.camRight.w),
                        -dot(v, G.camUp.xyz) / (z * G.camPos.w));
    float2 pixel = (ndc * 0.5 + 0.5) * G.screen.xy - 0.5;
    if (any(pixel < -1.0) || any(pixel > G.screen.xy))
        return;
    if (length(v) > sceneImage[int2(clamp(pixel + 0.5, float2(0), G.screen.xy - 1.0))].a)
        return; // hidden behind solid geometry

    // Colour by distance from the core; a few particles carry most of the light.
    float radius = length(p.posLife.xyz);
    float3 color = lerp(coreColor() + 0.25, palette(0.55 + 0.3 * p.velSeed.w), smoothstep(SHELL_RADIUS, 6.5, radius));
    float w = p.velSeed.w * p.velSeed.w;
    w *= w;
    float fade = saturate(p.posLife.w) * saturate(length(p.velSeed.xyz)) * (0.05 + 1.3 * w * w + 2.0 * G.audio.z * step(0.985, p.velSeed.w));
    // Same total energy whatever the resolution or the particle count.
    float scale = 0.9e6 / float(G.counts.x) * (G.screen.x * G.screen.y) / (1920.0 * 1080.0);
    color *= fade * scale * clamp(50.0 / (z * z), 0.15, 2.5);

    // Bilinear splat: moving points do not shimmer.
    int2 i = int2(floor(pixel));
    float2 f = pixel - float2(i);
    add(i, color * (1 - f.x) * (1 - f.y));
    add(i + int2(1, 0), color * f.x * (1 - f.y));
    add(i + int2(0, 1), color * (1 - f.x) * f.y);
    add(i + int2(1, 1), color * f.x * f.y);
}
