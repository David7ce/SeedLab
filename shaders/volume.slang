// Participating medium at half resolution: light shafts from the core through the shell.
import common;

[shader("compute")]
[numthreads(8, 8, 1)]
void main(uint3 id: SV_DispatchThreadID)
{
    if (any(id.xy >= uint2(G.screen.zw)))
        return;
    float2 uv = (float2(id.xy) + 0.5) / G.screen.zw;
    float3 ro = G.camPos.xyz;
    float3 rd = cameraRay(uv);
    float limit = min(sceneTex.SampleLevel(uv, 0).a, 26.0);

    uint steps = max(G.counts.z, 1u);
    float dt = limit / float(steps);
    // Interleaved gradient noise turns banding into fine grain.
    float jitter = frac(52.9829189 * frac(dot(float2(id.xy) + float(G.counts.y % 8) * 5.588, float2(0.06711056, 0.00583715))));
    float t = dt * jitter;

    float3 light = float3(0);
    float transmittance = 1.0;
    float3 key = coreColor() * coreIntensity();
    for (uint i = 0; i < steps; ++i, t += dt)
    {
        float3 p = ro + rd * t;
        float r = length(p);
        float n = noiseTex.SampleLevel(p * 0.085 + float3(0.01, -0.02, 0.014) * G.camUp.w, 0);
        float density = 0.006 + 0.16 * smoothstep(0.45, 0.8, n) * exp(-r * 0.22) + 0.05 * exp(-max(p.y + 3.4, 0.0) * 1.8);
        float visibility = r < SHELL_RADIUS ? 1.0 : smoothstep(0.02, -0.12, shellPattern(p / r));
        float3 inScatter = key * visibility * 5.0 / (1.5 + r * r) + float3(0.012, 0.018, 0.04);
        light += transmittance * density * inScatter * dt;
        transmittance *= exp(-density * dt * 0.7);
    }
    volumeImage[id.xy] = float4(light, transmittance);
}
