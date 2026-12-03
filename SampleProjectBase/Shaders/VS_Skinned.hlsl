// Skinned vertex shader (the dwarf, 2026-12-02). Linear blend skinning: each vertex follows up to 4 bones,
// mixed by its weights, then the same world/view/proj as VS_Wall, so the output feeds PS_StageProp (PBR) unchanged.
// Search: "linear blend skinning" / "skinned mesh vertex shader".
// ASCII comments only so this file compiles regardless of code page.
struct VS_IN
{
	float3 pos     : POSITION0;
	float3 normal  : NORMAL0;
	float2 uv      : TEXCOORD0;
	int4   bones   : BLENDINDICES0;	// Model::Vertex::boneIndex (unused slots: -1)
	float4 weights : BLENDWEIGHT0;	// Model::Vertex::boneWeight (sum 1, or all 0 = not skinned)
};

struct VS_OUT
{
	float4 pos      : SV_POSITION0;
	float2 uv       : TEXCOORD0;
	float3 normal   : NORMAL0;
	float3 worldPos : TEXCOORD1;
};

cbuffer WVP : register(b0)
{
	float4x4 world;
	float4x4 view;
	float4x4 proj;
};

// Model::CBBoneCombMatrix: offset x animation x parent, model space. Uploaded as SimpleMath matrices without a
// transpose (Model::BoneUpdate), so they are read row-major here (row vector times matrix, like the CPU side).
static const int MAX_BONES = 400;
static const float MIN_WEIGHT_SUM = 1e-4;	// below this the vertex has no bones: keep it as it is
cbuffer Bones : register(b5)
{
	row_major float4x4 bones[MAX_BONES];
};

VS_OUT main(VS_IN vin)
{
	VS_OUT vout;

	float4x4 skin = (float4x4)0;
	float sum = 0;
	[unroll] for (int i = 0; i < 4; ++i)
	{
		if (vin.bones[i] >= 0 && vin.bones[i] < MAX_BONES)
		{
			skin += bones[vin.bones[i]] * vin.weights[i];
			sum += vin.weights[i];
		}
	}
	float4 lp = float4(vin.pos, 1.0f);
	float3 ln = vin.normal;
	if (sum > MIN_WEIGHT_SUM)
	{
		lp = mul(lp, skin);
		ln = mul(ln, (float3x3)skin);
	}

	float4 wp = mul(lp, world);
	vout.worldPos = wp.xyz;
	vout.pos = mul(mul(wp, view), proj);
	vout.uv = vin.uv;
	vout.normal = mul(ln, (float3x3)world);
	return vout;
}
