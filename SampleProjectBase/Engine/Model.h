#ifndef __MODEL_H__
#define __MODEL_H__

#include <DirectXMath.h>
#include <vector>
#include <string>
#include <memory>
#include <functional>
#include <unordered_map>
#include "Shader.h"
#include "MeshBuffer.h"
#include "Texture.h"

#include "assimp/Importer.hpp"
#include "assimp/cimport.h"
#include "assimp/scene.h"
#include "assimp/matrix4x4.h"

#include "DirectXTex/SimpleMath.h"

using namespace DirectX;
using namespace DirectX::SimpleMath;

class Model
{

public:
	struct Vertex
	{
		DirectX::XMFLOAT3 pos;
		DirectX::XMFLOAT3 normal;
		DirectX::XMFLOAT2 uv;
		int		boneIndex[4];
		float	boneWeight[4];
		int		boneCount = 0;
	};
	struct Material
	{
		DirectX::XMFLOAT4 diffuse;
		DirectX::XMFLOAT4 ambient;
		DirectX::XMFLOAT4 specular;
		std::shared_ptr<Texture> texture;
		std::string name;	// FBXのマテリアル名(例 MI_Forge_1_UV1)。貼り分けの手掛かり
	};
	using Materials = std::vector<Material>;
	struct Mesh
	{
		std::shared_ptr<MeshBuffer> mesh;
		unsigned int materialID;
	};
	using Meshes = std::vector<Mesh>;

	struct RemakeInfo
	{
		UINT vtxNum;
		void* dest;
		const void* source;
		UINT idxNum;
		const void* idx;
	};

	// ウェイト情報　20231225 追加
	struct WEIGHT {
		std::string bonename;						// ボーン名
		std::string meshname;						// メッシュ名
		float weight;								// ウェイト値
		int	vertexindex;							// 頂点インデックス
	};

	//ボーン構造体
	struct BONE
	{
		std::string Bonename;						// ボーン名
		std::string Meshname;						// メッシュ名
		std::string Armaturename;					// アーマチュア名
		SimpleMath::Matrix Matrix;
		SimpleMath::Matrix AnimationMatrix;
		SimpleMath::Matrix OffsetMatrix;
		SimpleMath::Matrix GlobalMatrix;			// このノードのモデル空間の姿勢(AnimationMatrix × 親)。道具を手に持たせる時に使う
		std::string parentName;						// 親のノード名(根は空)。IK で局部の行列を逆算する時に使う
		SimpleMath::Matrix BindMatrix;				// ノードの元の局部の行列(アニメーション無し = 指は伸びた姿勢)。ResetBoneToBind
		aiVector3D  bindPosition{ 0, 0, 0 };		// ノードの元の(アニメーション無しの)位置・大きさ。
		aiVector3D  bindScale{ 1, 1, 1 };			//   別の体格用に作られた動作を当てる時は、回転だけ借りて位置は自分の物を使う(リターゲット)
		int			idx;
		std::vector<WEIGHT> weights;				// このボーンが影響を与える頂点インデックス・ウェイト値
	};

	struct CBBoneCombMatrix {
		XMFLOAT4X4 BoneCombMtx[400];						// ボーンコンビネーション行列
	};
public:
	Model();
	~Model();
	void SetVertexShader(Shader* vs);
	void SetPixelShader(Shader* ps);
	const Mesh* GetMesh(unsigned int index) const;
	unsigned int GetMeshNum() const;
	void SetTexture(std::shared_ptr<Texture> tex);	// 全マテリアルに同じテクスチャを設定
	void SetTextureAt(size_t index, std::shared_ptr<Texture> tex);	// マテリアル別にテクスチャを設定
	size_t GetMaterialCount() const;				// マテリアル数(貼り分けに使う)
	bool HasAnyTexture() const;						// FBXが自前でテクスチャを読めたか(trim sheet等の自動貼り分け判定)
	const char* GetMaterialName(size_t index) const;// マテリアル名(FBXの MI_Forge_1_UVx など)
	Texture* GetTextureAt(size_t i) const { return i < m_materials.size() ? m_materials[i].texture.get() : nullptr; }
	void GetLocalAABB(DirectX::XMFLOAT3& outMin, DirectX::XMFLOAT3& outMax);	// モデル空間の境界箱(スケール前の生頂点)
	void AppendLocalVertices(std::vector<DirectX::XMFLOAT3>& out) const;	// モデル空間の生頂点を追加(衝突の凸包づくり等。GetLocalAABB と同じ頂点)
	void AppendLocalTriangles(std::vector<DirectX::XMFLOAT3>& out) const;	// モデル空間の三角形を3頂点ずつ追加(建物の断面=壁の衝突線づくり)

public:
	//--- 部品の切り出し(Load の前に呼ぶ。simple モードのみ有効)
	//    simple モードは全ノードを1つに焼き込む(PreTransformVertices)ので、動く部品(例: 砥石の輪)が
	//    本体と一体になり動かせない。焼き込む前にノード名で振り分けて、部品を別モデルとして読む。
	//    両者とも同じ座標系(ノード変換を焼き込み済み)なので、同じワールド行列で描けばぴったり重なる。
	enum class NodeFilter { None, Only, Except };	// 全部 / その部品だけ / その部品以外
	void SetNodeFilter(NodeFilter mode, const char* nodeName) { SetNodeFilter(mode, std::vector<std::string>{ nodeName ? nodeName : "" }); }
	// 部品が複数ノードから成る場合(例: 扉=門板+鉄具+裏板)。どれかの名前で始まるノードを部品とみなす。
	void SetNodeFilter(NodeFilter mode, std::vector<std::string> nodeNames) { m_nodeFilter = mode; m_nodeFilterNames = std::move(nodeNames); }
	// 指定した部品を、その部品の高さ × heightFraction だけ下げて読む(焼き込みの前)。別の部品と面がぴったり重なる(Zファイティング)時の修正
	void SetNodeSink(std::vector<std::string> nodeNames, float heightFraction) { m_sinkNames = std::move(nodeNames); m_sinkFraction = heightFraction; }
	bool Load(const char* file, float scaleBase = 1.0f, bool flip = false, bool simple = false);
	void LoadAnimation(const char* FileName, const char* Name, bool flip);
	void Draw(int texSlot = 0);
	
	// アニメーションを秒で取る(2026-12-02: 旧版はフレーム番号で鍵を取っていた = フレームレートで速さが変わり、鍵の間も補間しなかった)。
	//   seconds はループする(長さで割った余り)。位置は線形補間、回転は四元数の球面線形補間(Slerp)。
	//   bindTranslation = true: 回転だけを動作から借り、位置は自分の骨の位置のまま(Mixamo の動作を体格の違う矮人へ当てる)。
	//   名前の動作が無ければ Load したファイル自身の動作("" で指定)を探す。
	void UpdateAnimation(const char* AnimationName, float seconds, bool bindTranslation = false, bool loop = true,
		const char* blendFrom = nullptr, float fromSeconds = 0.0f, float blend = 1.0f);
	float GetAnimationDuration(const char* AnimationName) const;	// 秒(無ければ 0)
	bool  GetBoneGlobal(const char* boneName, DirectX::XMMATRIX& out) const;	// 骨のモデル空間の姿勢(UpdateAnimation の後)
	// 骨をモデル空間で回す(pivot の周りに rotation)。IK(逆運動学)で動作の上から腕を直す為。2026-12-02
	//   親の姿勢から局部の行列を逆算して書き換える。子の骨は RefreshPose で付いて来る
	bool  RotateBoneGlobal(const char* boneName, DirectX::FXMMATRIX rotation, DirectX::FXMVECTOR pivot);
	void  RefreshPose();	// 骨の局部の行列から全体の姿勢を計算し直し、シェーダーへ送る(RotateBoneGlobal の後)
	bool  ResetBoneToBind(const char* boneName);	// 骨の局部をアニメーション無しの姿勢へ戻す(動作の上から手で姿勢を作る前に)
	bool  ScaleBoneLocal(const char* boneName, float scale);	// 骨を自分の位置で縮める(子も一緒に)。一人称で頭を畳む
	bool  TranslateBoneGlobal(const char* boneName, DirectX::FXMVECTOR offset);	// 骨をモデル空間で平行に動かす(腰を沈める等)。子は RefreshPose で付いて来る
	void  BindBones() const;	// 骨の行列(b5)を頂点シェーダーへ置く(蒙皮の描画の前に)
	bool  IsSkinned() const { return m_skinned; }
	DirectX::XMFLOAT4 GetMaterialDiffuse(size_t i) const { return i < m_materials.size() ? m_materials[i].diffuse : DirectX::XMFLOAT4(1, 1, 1, 1); }
	void UpdateBoneMatrix(const aiNode* node, const Matrix& matrix);

	void RemakeVertex(int vtxSize, const std::function<void(RemakeInfo& data)>& func);
	void CreateBone(const aiNode* node);
	void BoneUpdate();
	SimpleMath::Matrix GetScaleBaseMatrix();
	float GetScaleBase();
private:
	void MakeDefaultShader();
	bool CreateConstantBufferWrite(
		ID3D11Device* device,					// デバイスオブジェクト
		unsigned int bytesize,					// コンスタントバッファサイズ
		ID3D11Buffer** pConstantBuffer			// コンスタントバッファ
	);
	std::vector<BONE> GetBoneInfo(const aiMesh* mesh);
	DirectX::SimpleMath::Matrix aiMtxToDxMtx(const aiMatrix4x4& aimatrix);

private:
	NodeFilter  m_nodeFilter = NodeFilter::None;				// 部品の切り出し(SetNodeFilter)
	std::vector<std::string> m_nodeFilterNames;
	std::vector<std::string> m_sinkNames;	// SetNodeSink
	float m_sinkFraction = 0.0f;
	Assimp::Importer* importer = nullptr;					// assimpの設定
	const aiScene* m_pScene = nullptr;						// ロード済みモデル情報
	static std::shared_ptr<VertexShader> m_defVS;			// 頂点シェーダー
	static std::shared_ptr<PixelShader> m_defPS;			// ピクセルシェーダー
	std::vector<Matrix> m_bonecombmtxcontainer;				// ボーンコンビネーション行列の配列

	std::unordered_map<std::string, BONE> m_Bone;			// ボーンデータ（名前で参照）
	ID3D11Buffer* m_BoneCombMtxCBuffer = nullptr;						// 定数バッファ
	std::unordered_map<std::string, const aiScene*> m_Animation;
	bool m_skinned = false;			// 骨の重みを持つメッシュがある(蒙皮で描く)
	const aiAnimation* FindAnimation(const char* name) const;

private:
	Meshes m_meshes;
	Materials m_materials;
	VertexShader* m_pVS;
	PixelShader* m_pPS;
	float m_scaleBase = 1.0f;		// モデルのスケール倍率 座標変換時に扱うのでmodelクラス内では現状扱わない
	char* filepath;
};


#endif // __MODEL_H__