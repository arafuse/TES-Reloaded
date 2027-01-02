// Valley mist map for Oblivion Reloaded: turns the map of the distant land (drawn from above by
// ValleyMist.cpp) into the height of the mist and of the valley floor. Repeats the rules of
// TESReloaded/Core/ValleyMistMath.h. Runs only when the land map was drawn again.

sampler2D Input : register(s0) = sampler_state { ADDRESSU = CLAMP; ADDRESSV = CLAMP; MAGFILTER = POINT; MINFILTER = POINT; MIPFILTER = NONE; };

static const float GROUND_SIZE = 512.0f;
static const float MAP_SIZE = 128.0f;
static const int REDUCE = 4;
static const int REACH = 10;            // Texels to each side that count as the surroundings
static const float DEPTH_RANGE = 400000.0f;
static const float TOP_MARGIN = 500.0f;
static const float MAX_DEPTH = 2000.0f;
static const float NO_LAND = -60000.0f;
static const float NO_FLOOR = 1000000.0f;

struct VSOUT
{
    float4 vertPos : POSITION;
};

struct VSIN
{
    float4 vertPos : POSITION0;
};

VSOUT FrameVS(VSIN IN)
{
    VSOUT OUT;
    OUT.vertPos = IN.vertPos;
    return OUT;
}

// The effect quad's texture coordinates are offset for the screen size, so they are made from the pixel here.
float4 ReadTexel(float2 texel)
{
    return tex2Dlod(Input, float4((texel + 0.5f) / MAP_SIZE, 0.0f, 0.0f));
}

// x = average height, y = lowest height, z = share of the texel with land. The sea counts as ground at 0.
float4 ReducePS(float2 pixel : VPOS) : COLOR0
{
    float sum = 0.0f;
    float lowest = NO_FLOOR;
    float count = 0.0f;
    for (int y = 0; y < REDUCE; y++)
    {
        for (int x = 0; x < REDUCE; x++)
        {
            float2 uv = (pixel * REDUCE + float2(x, y) + 0.5f) / GROUND_SIZE;
            float depth = tex2Dlod(Input, float4(uv, 0.0f, 0.0f)).r;
            float land = depth < 1.0f ? 1.0f : 0.0f;
            float height = max((0.5f - depth) * DEPTH_RANGE, 0.0f);
            sum += height * land;
            lowest = land > 0.0f ? min(lowest, height) : lowest;
            count += land;
        }
    }
    return float4(sum / max(count, 1.0f), lowest, count / (REDUCE * REDUCE), 0.0f);
}

// Average of x by the share of land z, lowest y, average of z.
float4 Surroundings(float2 pixel, float2 direction)
{
    float sum = 0.0f;
    float lowest = NO_FLOOR;
    float land = 0.0f;
    for (int i = -REACH; i <= REACH; i++)
    {
        float4 value = ReadTexel(pixel + direction * i);
        sum += value.x * value.z;
        lowest = min(lowest, value.y);
        land += value.z;
    }
    return float4(sum / max(land, 0.0001f), lowest, land / (2 * REACH + 1), 0.0f);
}

float4 SurroundingsXPS(float2 pixel : VPOS) : COLOR0
{
    return Surroundings(pixel, float2(1.0f, 0.0f));
}

float4 SurroundingsYPS(float2 pixel : VPOS) : COLOR0
{
    float4 result = Surroundings(pixel, float2(0.0f, 1.0f));
    result.w = result.y < NO_FLOOR ? 1.0f : 0.0f;
    return result;
}

// Average of y over the texels that have a floor, which w counts. x stays.
float4 SmoothFloor(float2 pixel, float2 direction)
{
    float sum = 0.0f;
    float count = 0.0f;
    for (int i = -REACH; i <= REACH; i++)
    {
        float4 value = ReadTexel(pixel + direction * i);
        sum += value.y * value.w;
        count += value.w;
    }
    return float4(ReadTexel(pixel).x, sum / max(count, 0.0001f), ReadTexel(pixel).z, count / (2 * REACH + 1));
}

float4 SmoothFloorXPS(float2 pixel : VPOS) : COLOR0
{
    return SmoothFloor(pixel, float2(1.0f, 0.0f));
}

// x = height at which the mist ends, y = valley floor.
float4 MistHeightsPS(float2 pixel : VPOS) : COLOR0
{
    float4 value = SmoothFloor(pixel, float2(0.0f, 1.0f));
    float2 heights = float2(min(value.x - TOP_MARGIN, value.y + MAX_DEPTH), value.y);
    return float4(value.z > 0.0f ? heights : NO_LAND.xx, 0.0f, 0.0f);
}

technique
{
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 ReducePS();
    }
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 SurroundingsXPS();
    }
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 SurroundingsYPS();
    }
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 SmoothFloorXPS();
    }
    pass
    {
        VertexShader = compile vs_3_0 FrameVS();
        PixelShader = compile ps_3_0 MistHeightsPS();
    }
}
