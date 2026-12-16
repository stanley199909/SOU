// Lightning of a PERFECT strike (SceneForge/StrikeLightning.cpp). Drawn with VS_Forge (world-space
// vertices), additive blending. Each segment of a bolt is a camera-facing ribbon:
//   uv.y = across the ribbon: 0 .. 1 (0.5 = the middle of the bolt)
// A thin white-hot core in the middle and a soft colored glow out to the edges. No texture.
// Search: "lightning bolt shader", "procedural lightning".
// ASCII comments only so this file compiles regardless of code page.
struct PS_IN
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : TEXCOORD1;   // rgb = color x intensity, a = strength (fades over the bolt's life)
};

static const float GLOW_POWER = 2.0f;    // >1: the glow falls off quickly toward the edges
static const float CORE_WIDTH = 0.25f;   // share of the half-width that is the white core
static const float CORE_BOOST = 2.5f;    // how much brighter (and whiter) the core is
static const float3 CORE_TINT = float3(0.70f, 0.85f, 1.0f);   // the core is pale blue, not pure white (2026-12-16 user: bluer)

float4 main(PS_IN p) : SV_TARGET
{
    float x = abs(p.uv.y * 2.0f - 1.0f);                    // 0 = middle .. 1 = edge
    float glow = pow(saturate(1.0f - x), GLOW_POWER);
    float core = (1.0f - smoothstep(0.0f, CORE_WIDTH, x)) * CORE_BOOST;
    float a = glow * p.col.a;
    float3 rgb = (p.col.rgb * glow + core * CORE_TINT) * p.col.a;   // the core goes toward pale blue
    return float4(rgb, a);
}
