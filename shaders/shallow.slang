// Deterministic 2D linear shallow-water step (staggered C-grid).
// Mirrors synthesis::shallowStep in src/synthesis/shallow.cpp.
struct ShallowParams
{
    float4 a; // grid, dx, dt, depth
    float4 b; // gravity, damping, boundary (0 periodic / 1 closed), reserved
};

struct SimCell
{
    float eta;
    float u;
    float v;
    float pad;
};

[[vk::binding(0)]] ConstantBuffer<ShallowParams> P;
[[vk::binding(1)]] StructuredBuffer<SimCell> inputState;
[[vk::binding(2)]] RWStructuredBuffer<SimCell> outputState;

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
    SimCell cell = inputState[c];
    float eta = cell.eta;
    float etaR = inputState[cellIndex(i + 1, j, n, periodic)].eta;
    float etaU = inputState[cellIndex(i, j + 1, n, periodic)].eta;
    float drag = 1.0 - P.b.y * P.a.z;
    float u = drag * cell.u - P.b.x * P.a.z * (etaR - eta) / P.a.y;
    float v = drag * cell.v - P.b.x * P.a.z * (etaU - eta) / P.a.y;
    if (!periodic)
    {
        if (i == n - 1)
            u = 0.0;
        if (j == n - 1)
            v = 0.0;
    }

    int idxL = cellIndex(i - 1, j, n, periodic);
    int idxD = cellIndex(i, j - 1, n, periodic);
    float uLeft = drag * inputState[idxL].u - P.b.x * P.a.z * (eta - inputState[idxL].eta) / P.a.y;
    float vDown = drag * inputState[idxD].v - P.b.x * P.a.z * (eta - inputState[idxD].eta) / P.a.y;
    if (!periodic)
    {
        if (i == 0)
            uLeft = 0.0;
        if (j == 0)
            vDown = 0.0;
    }

    float etaNew = eta - P.a.w * P.a.z * ((u - uLeft) / P.a.y + (v - vDown) / P.a.y);
    SimCell outCell;
    outCell.eta = etaNew;
    outCell.u = u;
    outCell.v = v;
    outCell.pad = 0.0;
    outputState[c] = outCell;
}
