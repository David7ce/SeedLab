// Deterministic 2D linear shallow-water step (staggered C-grid) with v6 effective-field forcing
// and zero-mean object splash kernels. Mirrors synthesis::gridStep in src/synthesis/shallow.cpp.
struct ShallowParams
{
    float4 a; // grid, dx, dt, depth
    float4 b; // gravity, damping, boundary (0 periodic / 1 closed), reserved
    float4 c; // wind x, wind z, wind gust, wind period
    float4 d; // electric x, electric z, water wind coupling, water electric coupling
    float4 e; // center x, center z, object count, rain rate
    float4 f; // v11 erosion: capacity, erode rate, deposit rate, max delta (capacity 0 = disabled)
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

struct SimObject
{
    float4 a; // position xyz, radius
    float4 b; // velocity xyz, charge
    float4 c; // mass, active, splash, reserved
};

[[vk::binding(0)]] ConstantBuffer<ShallowParams> P;
[[vk::binding(1)]] StructuredBuffer<SimCell> inputState;
[[vk::binding(2)]] RWStructuredBuffer<SimCell> outputState;
[[vk::binding(3)]] StructuredBuffer<SimObject> objects;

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

int cellIndex(int x, int y, int n, bool periodic)
{
    return wrapIndex(y, n, periodic) * n + wrapIndex(x, n, periodic);
}

float windModulation(float x, float z, float leftX, float leftZ, float domain)
{
    return 0.5 + 0.5 * sin(6.2831853 * (2.0 * (x - leftX) / domain + (z - leftZ) / domain));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void simulate(uint3 tid : SV_DispatchThreadID)
{
    int n = int(P.a.x + 0.5);
    int i = int(tid.x);
    int j = int(tid.y);
    if (i >= n || j >= n)
        return;

    bool periodic = P.b.z < 0.5;
    int c = cellIndex(i, j, n, periodic);
    int idxL = cellIndex(i - 1, j, n, periodic);
    int idxD = cellIndex(i, j - 1, n, periodic);
    int idxR = cellIndex(i + 1, j, n, periodic);
    int idxU = cellIndex(i, j + 1, n, periodic);
    SimCell cell = inputState[c];
    bool erosionOn = P.f.x > 0.0 && P.f.w > 0.0 && (P.f.y > 0.0 || P.f.z > 0.0);
    float hC = 0.0, hE = 0.0, hW = 0.0, hN = 0.0, hS = 0.0;
    if (erosionOn)
    {
        hC = inputState[c].height;
        hE = inputState[idxR].height;
        hW = inputState[idxL].height;
        hN = inputState[idxU].height;
        hS = inputState[idxD].height;
    }
    float eta = cell.eta;
    float etaR = inputState[idxR].eta;
    float etaU = inputState[idxU].eta;
    float drag = 1.0 - P.b.y * P.a.z;
    float gravity = P.b.x;
    float dx = P.a.y;
    float dt = P.a.z;
    float dER = etaR - eta;
    float dEU = etaU - eta;
    if (erosionOn)
    {
        dER = (etaR + hE) - (eta + hC);
        dEU = (etaU + hN) - (eta + hC);
    }
    float u = drag * cell.u - gravity * dt * dER / dx;
    float v = drag * cell.v - gravity * dt * dEU / dx;

    float windCoupling = P.d.z;
    float electricCoupling = P.d.w;
    bool forcing = windCoupling != 0.0 || electricCoupling != 0.0;
    float domain = dx * float(n);
    float halfDomain = domain * 0.5;
    float leftX = P.e.x - halfDomain;
    float leftZ = P.e.y - halfDomain;
    float gust = 1.0 + P.c.z * sin(6.2831853 * push.time / P.c.w);
    float windX = P.c.x * gust;
    float windZ = P.c.y * gust;
    float electricX = P.d.x;
    float electricZ = P.d.y;
    float xCenter = leftX + (float(i) + 0.5) * dx;
    float zCenter = leftZ + (float(j) + 0.5) * dx;

    if (forcing)
    {
        float modU = windModulation(leftX + (float(i) + 1.0) * dx, zCenter, leftX, leftZ, domain);
        float modV = windModulation(xCenter, leftZ + (float(j) + 1.0) * dx, leftX, leftZ, domain);
        u += dt * (windCoupling * (windX * modU - u) + electricCoupling * electricX);
        v += dt * (windCoupling * (windZ * modV - v) + electricCoupling * electricZ);
    }

    if (!periodic)
    {
        if (i == n - 1)
            u = 0.0;
        if (j == n - 1)
            v = 0.0;
    }

    float dEL = eta - inputState[idxL].eta;
    float dED = eta - inputState[idxD].eta;
    if (erosionOn)
    {
        dEL = (eta + hC) - (inputState[idxL].eta + hW);
        dED = (eta + hC) - (inputState[idxD].eta + hS);
    }
    float uLeft = drag * inputState[idxL].u - gravity * dt * dEL / dx;
    float vDown = drag * inputState[idxD].v - gravity * dt * dED / dx;
    if (forcing)
    {
        float modUL = windModulation(leftX + float(i) * dx, zCenter, leftX, leftZ, domain);
        float modVD = windModulation(xCenter, leftZ + float(j) * dx, leftX, leftZ, domain);
        uLeft += dt * (windCoupling * (windX * modUL - uLeft) + electricCoupling * electricX);
        vDown += dt * (windCoupling * (windZ * modVD - vDown) + electricCoupling * electricZ);
    }
    if (!periodic)
    {
        if (i == 0)
            uLeft = 0.0;
        if (j == 0)
            vDown = 0.0;
    }

    float etaNew = eta - P.a.w * dt * ((u - uLeft) / dx + (v - vDown) / dx);
    if (P.e.w != 0.0)
        etaNew += P.e.w * dt;

    uint objectCount = uint(P.e.z + 0.5);
    if (objectCount > 0)
    {
        for (uint k = 0; k < objectCount; ++k)
        {
            SimObject obj = objects[k];
            float splash = obj.c.z;
            if (splash == 0.0)
                continue;
            float sigma = max(obj.a.w * 1.5, 1.5 * dx);
            float ddx = xCenter - obj.a.x;
            float ddz = zCenter - obj.a.z;
            float q = (ddx * ddx + ddz * ddz) / (sigma * sigma);
            float profile = exp(-q) - 0.5 * exp(-0.5 * q);
            etaNew += splash * profile;
        }
    }

    float hgt = cell.height;
    float sed = cell.sediment;
    if (erosionOn)
    {
        // Conservative explicit upwind sediment advection using shared face velocities from inputState.
        float sedE = inputState[idxR].sediment;
        float sedW = inputState[idxL].sediment;
        float sedN = inputState[idxU].sediment;
        float sedS = inputState[idxD].sediment;
        float uEastFace = cell.u;
        if (!periodic && i == n - 1)
            uEastFace = 0.0;
        float uWestFace = inputState[idxL].u;
        if (!periodic && i == 0)
            uWestFace = 0.0;
        float vNorthFace = cell.v;
        if (!periodic && j == n - 1)
            vNorthFace = 0.0;
        float vSouthFace = inputState[idxD].v;
        if (!periodic && j == 0)
            vSouthFace = 0.0;
        float fE = uEastFace * (uEastFace >= 0.0 ? sed : sedE);
        float fW = uWestFace * (uWestFace >= 0.0 ? sedW : sed);
        float fN = vNorthFace * (vNorthFace >= 0.0 ? sed : sedN);
        float fS = vSouthFace * (vSouthFace >= 0.0 ? sedS : sed);
        sed = max(sed + (dt / dx) * ((fW - fE) + (fS - fN)), 0.0);
        float waterDepth = max(P.a.w + etaNew, 0.0);
        float speed = sqrt(u * u + v * v);
        float bedSlope = sqrt((hE - hW) * (hE - hW) + (hN - hS) * (hN - hS)) / (2.0 * dx);
        float cap = P.f.x * speed * waterDepth * (1.0 + 2.0 * bedSlope);
        if (sed < cap)
        {
            float e = (cap - sed) * P.f.y * dt;
            e = min(e, max(0.0, hgt + P.f.w));
            hgt -= e;
            sed += e;
        }
        else
        {
            float d = (sed - cap) * P.f.z * dt;
            d = min(d, sed);
            d = min(d, max(0.0, P.f.w - hgt));
            hgt += d;
            sed -= d;
        }
    }

    SimCell outCell;
    outCell.eta = etaNew;
    outCell.u = u;
    outCell.v = v;
    outCell.pad = 0.0;
    outCell.height = hgt;
    outCell.sediment = sed;
    outCell.pad1 = 0.0;
    outCell.pad2 = 0.0;
    outputState[c] = outCell;
}
