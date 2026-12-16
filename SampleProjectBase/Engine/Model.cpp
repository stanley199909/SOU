#include "Model.h"
#include "Defines.h"
#include "DebugLog.h"
#include "ModelImport.h"

#include <assimp/postprocess.h>
#include <cmath>

#if _MSC_VER >= 1920
#ifdef _DEBUG
#pragma comment(lib, "assimp/x64/Debug/assimp-vc142-mtd.lib")
#else
#pragma comment(lib, "assimp/x64/Release/assimp-vc142-mt.lib")
#endif
#elif _MSC_VER >= 1910
#ifdef _DEBUG
#pragma comment(lib, "assimp/x64/Debug/assimp-vc141-mtd.lib")
#endif
#endif

std::shared_ptr<VertexShader> Model::m_defVS = nullptr;
std::shared_ptr<PixelShader> Model::m_defPS = nullptr;

// UE製FBXは衝突用メッシュ(UCX_接頭辞=Unreal Engine collision convention)を同梱する。
// これは物理衝突用の粗い凸包で「描画対象ではない」。エンジンが可視メッシュと一緒に
// 描くと重なってZ-fighting(深度衝突=破図/チラつき)になる。名前の接頭辞で除外する。
static bool IsCollisionMeshName(const char* name)
{
	return name && name[0] == 'U' && name[1] == 'C' && name[2] == 'X' && name[3] == '_';
}

Model::Model()
	: m_pVS(nullptr)
	, m_pPS(nullptr)
{
	if (!m_defVS && !m_defPS) // どちらもnullptr
	{
		MakeDefaultShader();
	}
	m_pVS = m_defVS.get();
	m_pPS = m_defPS.get();
	importer = new Assimp::Importer();
}
Model::~Model() {

}

void Model::SetVertexShader(Shader* vs)
{
	VertexShader* cast = reinterpret_cast<VertexShader*>(vs);
	if (cast)
		m_pVS = cast;
}
void Model::SetPixelShader(Shader* ps)
{
	PixelShader* cast = reinterpret_cast<PixelShader*>(ps);
	if (cast)
		m_pPS = cast;
}

const Model::Mesh* Model::GetMesh(unsigned int index) const
{
	if (index < 0 || m_meshes.size() <= index)
	{
		return nullptr;
	}
	return &m_meshes[index];
}

uint32_t Model::GetMeshNum() const
{
	return static_cast<uint32_t>(m_meshes.size());
}

bool Model::Load(const char* file, float scaleBase, bool flip, bool simpleMode)
{
	DebugLog::log(DebugLog::INFO_LOG, "モデル読み込み開始");
	DebugLog::log(DebugLog::INFO_LOG, "path ", file);
	m_scaleBase = scaleBase;

	int flag = 0;
	if (simpleMode)
	{
		flag |= aiProcess_Triangulate;					// 非三角ポリゴンを三角に割る
		flag |= aiProcess_JoinIdenticalVertices;		// 同一位置頂点を一つに統合する
		flag |= aiProcess_FlipUVs;						//　UV値をY軸を基準に反転させる
		flag |= aiProcess_PreTransformVertices;			// ノードを一つに統合 !!アニメーション情報が消えることに注意!!
		if (flip) flag |= aiProcess_MakeLeftHanded;		// 左手系座標に変換
	}
	else
	{
		flag |= aiProcessPreset_TargetRealtime_MaxQuality;	// リアルタイム レンダリング用にデータを最適化するデフォルトの後処理構成。
		flag |= aiProcess_PopulateArmatureData;				// 標準的なボーン,アーマチュアの設定
		if (flip) flag |= aiProcess_ConvertToLeftHanded;	// 左手系変更オプションがまとまったもの
	}
	
	// assimpで読み込み
	// Inspect original FBX node names before static geometry is merged.
	m_pScene = importer->ReadFile(file, flag & ~aiProcess_PreTransformVertices);
	if (m_pScene && simpleMode)
	{
		ModelImport::RemoveCollision(const_cast<aiScene*>(m_pScene));
		if (m_nodeFilter != NodeFilter::None)	// 部品の切り出し(焼き込みでノードの区別が消える前に)
			ModelImport::FilterByNode(const_cast<aiScene*>(m_pScene), m_nodeFilterNames,
			                          m_nodeFilter == NodeFilter::Only);
		if (!m_sinkNames.empty())	// 面が重なる部品を少し下げる(焼き込みでノードの区別が消える前に)
			ModelImport::SinkNodes(const_cast<aiScene*>(m_pScene), m_sinkNames, m_sinkFraction);
		m_pScene = importer->ApplyPostProcessing(aiProcess_PreTransformVertices);
	}
	if (!m_pScene) {
		Error(importer->GetErrorString());
		DebugLog::log(DebugLog::INFO_LOG, "Assimpモデルロード失敗", file);
		return false;
	}
	assert(m_pScene);
	
	// ボーン情報配列準備
	DebugLog::log(DebugLog::INFO_LOG, "ボーン情報配列準備");
	CreateBone(m_pScene->mRootNode);

	// ボーンの配列インデックスを格納する
	unsigned int num = 0;
	for (auto& data : m_Bone) {
		data.second.idx = num;
		num++;
	}
	// 骨の行列の入れ物(CBBoneCombMatrix)の数を超えるとシェーダーへ渡せない(全ノードを骨として数えるので骨の数より多い)
	const size_t MAX_BONE_MATRICES = sizeof(CBBoneCombMatrix) / sizeof(XMFLOAT4X4);
	if (m_Bone.size() > MAX_BONE_MATRICES)
		DebugLog::log(DebugLog::ERROR_LOG, "too many nodes for the bone matrix buffer: ", file);

	// メッシュの作成
	aiVector3D zero(0.0f, 0.0f, 0.0f);
	for (unsigned int i = 0; i < m_pScene->mNumMeshes; ++i)
	{
		// 衝突用メッシュ(UCX_)は描画しない=破図(Z-fighting)防止。全モデル共通。
		if (IsCollisionMeshName(m_pScene->mMeshes[i]->mName.C_Str())) continue;

        // Some FBX files contain a normal stream filled with zero vectors.
        // Reconstruct only invalid entries from area-weighted triangle normals;
        // preserve valid authored normals and their existing hard/smooth seams.
        const aiMesh* sourceMesh = m_pScene->mMeshes[i];
        constexpr float kMinimumNormalLengthSquared = 1e-12f;
        auto validNormal = [kMinimumNormalLengthSquared](const aiVector3D& n) {
            return std::isfinite(n.x) && std::isfinite(n.y) && std::isfinite(n.z)
                && n.SquareLength() > kMinimumNormalLengthSquared;
        };
        std::vector<aiVector3D> repairedNormals;
        bool needsRepair = !sourceMesh->HasNormals();
        if (!needsRepair) for (unsigned int v=0;v<sourceMesh->mNumVertices;++v)
            if (!validNormal(sourceMesh->mNormals[v])) { needsRepair=true; break; }
        if (needsRepair)
        {
            repairedNormals.resize(sourceMesh->mNumVertices);
            for (unsigned int f=0;f<sourceMesh->mNumFaces;++f)
            {
                const aiFace& face=sourceMesh->mFaces[f];
                if (face.mNumIndices!=3) continue;
                const auto a=face.mIndices[0], c=face.mIndices[1], d=face.mIndices[2];
                const aiVector3D normal=(sourceMesh->mVertices[c]-sourceMesh->mVertices[a])
                    ^ (sourceMesh->mVertices[d]-sourceMesh->mVertices[a]);
                if (!validNormal(normal)) continue;
                repairedNormals[a]+=normal; repairedNormals[c]+=normal; repairedNormals[d]+=normal;
            }
            for (auto& n:repairedNormals)
                if (validNormal(n)) n.Normalize(); else n=aiVector3D(0,1,0);
        }
		Mesh mesh = {};

		// 頂点の作成
		std::vector<Vertex> vtx;
		vtx.resize(m_pScene->mMeshes[i]->mNumVertices);
		for (unsigned int j = 0; j < vtx.size(); ++j)
		{
			// 値の吸出し
			aiVector3D pos = m_pScene->mMeshes[i]->mVertices[j];
			aiVector3D uv = m_pScene->mMeshes[i]->HasTextureCoords(0) ?
				m_pScene->mMeshes[i]->mTextureCoords[0][j] : zero;
			aiVector3D normal = m_pScene->mMeshes[i]->HasNormals() ?
				m_pScene->mMeshes[i]->mNormals[j] : zero;
            if (!validNormal(normal)) normal = repairedNormals[j];
			// 値を設定
			vtx[j] = {
				DirectX::XMFLOAT3(pos.x, pos.y, pos.z),
				DirectX::XMFLOAT3(normal.x, normal.y, normal.z),
				DirectX::XMFLOAT2(uv.x, uv.y),
				{-1,-1,-1,-1},
				{0.0f,0.0f,0.0f,0.0f}
			};
		}

		// ボーン情報取得
		std::vector<BONE> boneList = GetBoneInfo(m_pScene->mMeshes[i]);

		// 頂点情報にボーン情報紐づけ
		// 1頂点は骨4本まで(頂点の型が4つ分)。5本目以降は、今入っている一番軽い物より重ければ入れ替える
		// = 影響の大きい4本を残す。最後に重みの合計を 1 へ戻す(2026-12-02: 矮人は最大7本。旧版は書いた後で assert していた)
		const int MAX_INFLUENCES = 4;
		for (auto& bone : boneList)
		{
			for (auto& w : bone.weights)
			{
				Vertex& v = vtx[w.vertexindex];
				int slot = v.boneCount;
				if (slot >= MAX_INFLUENCES)
				{
					slot = 0;
					for (int k = 1; k < MAX_INFLUENCES; ++k) if (v.boneWeight[k] < v.boneWeight[slot]) slot = k;
					if (v.boneWeight[slot] >= w.weight) continue;	// 今の4本の方が重い
				}
				else v.boneCount++;
				v.boneIndex[slot]  = m_Bone[w.bonename].idx;
				v.boneWeight[slot] = w.weight;
				m_skinned = true;
			}
		}
		for (Vertex& v : vtx)
		{
			float sum = 0.0f;
			for (int k = 0; k < v.boneCount; ++k) sum += v.boneWeight[k];
			if (sum > 0.0f) for (int k = 0; k < v.boneCount; ++k) v.boneWeight[k] /= sum;
		}

		// インデックスの作成
		std::vector<unsigned int> idx;
		idx.resize(m_pScene->mMeshes[i]->mNumFaces * 3); // faceはポリゴンの数を表す(１ポリゴンで3インデックス
		for (unsigned int j = 0; j < m_pScene->mMeshes[i]->mNumFaces; ++j)
		{
			aiFace face = m_pScene->mMeshes[i]->mFaces[j];
			int faceIdx = j * 3;
			idx[faceIdx + 0] = face.mIndices[0];
			idx[faceIdx + 1] = face.mIndices[1];
			idx[faceIdx + 2] = face.mIndices[2];
		}

		// マテリアルの割り当て
		mesh.materialID = m_pScene->mMeshes[i]->mMaterialIndex;

		// メッシュを元に頂点バッファ作成
		MeshBuffer::Description desc = {};
		desc.pVtx = vtx.data();
		desc.vtxSize = sizeof(Vertex);
		desc.vtxCount = static_cast<UINT>(vtx.size());
		desc.pIdx = idx.data();
		desc.idxSize = sizeof(unsigned int);
		desc.idxCount = static_cast<UINT>(idx.size());
		desc.topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		mesh.mesh = std::make_shared<MeshBuffer>(desc);

		// メッシュ追加
		m_meshes.push_back(mesh);
	}

	// 定数バッファ生成　20230909-02
	CreateConstantBufferWrite(
		GetDevice(),					// デバイスオブジェクト
		sizeof(CBBoneCombMatrix),		// コンスタントバッファサイズ
		&m_BoneCombMtxCBuffer);			// コンスタントバッファ

	assert(m_BoneCombMtxCBuffer);

	//--- マテリアルの作成
	// ファイルの探索
	std::string dir = file;
	dir = dir.substr(0, dir.find_last_of('/') + 1);
	// マテリアル
	aiColor3D color(0.0f, 0.0f, 0.0f);
	DirectX::XMFLOAT4 diffuse(1.0f, 1.0f, 1.0f, 1.0f);
	DirectX::XMFLOAT4 ambient(0.3f, 0.3f, 0.3f, 1.0f);
	for (unsigned int i = 0; i < m_pScene->mNumMaterials; ++i)
	{
		Material material = {};

		// マテリアル名(作者が付けた MI_Forge_1_UVx など。貼り分けの正解が分かる)
		aiString matName;
		if (m_pScene->mMaterials[i]->Get(AI_MATKEY_NAME, matName) == AI_SUCCESS)
			material.name = matName.C_Str();

		// 各種パラメーター
		float shininess;
		material.diffuse = m_pScene->mMaterials[i]->Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS ?
			DirectX::XMFLOAT4(color.r, color.g, color.b, 1.0f) : diffuse;
		material.ambient = m_pScene->mMaterials[i]->Get(AI_MATKEY_COLOR_AMBIENT, color) == AI_SUCCESS ?
			DirectX::XMFLOAT4(color.r, color.g, color.b, 1.0f) : ambient;
		shininess = m_pScene->mMaterials[i]->Get(AI_MATKEY_SHININESS, shininess) == AI_SUCCESS ? shininess : 0.0f;
		material.specular = m_pScene->mMaterials[i]->Get(AI_MATKEY_COLOR_SPECULAR, color) == AI_SUCCESS ?
			DirectX::XMFLOAT4(color.r, color.g, color.b, shininess) : DirectX::XMFLOAT4(0.0f, 0.0f, 0.0f, shininess);

		// テクスチャ
		aiString path;
		if (m_pScene->mMaterials[i]->Get(AI_MATKEY_TEXTURE_DIFFUSE(0), path) == AI_SUCCESS) {
			HRESULT hr;
			// ファイル形式チェック
			if (strstr(path.C_Str(), ".psd"))
			{
				DebugLog::log(DebugLog::ERROR_LOG, "モデルのテクスチャにpsdファイルが指定されています。psd読み込みには非対応。");
				Error("モデルのテクスチャにpsdファイルが指定されています。psd読み込みには非対応。");
			}
			// そのまま探索
			material.texture = std::make_shared<Texture>();
			hr = material.texture->Create(path.C_Str());
			// モデルと同じ階層を探索
			if (FAILED(hr)) {
				std::string file = dir;
				file += path.C_Str();
				hr = material.texture->Create(file.c_str());
			}
			// ファイル名のみで探索
			if (FAILED(hr)) {
				std::string file = path.C_Str();
				if (size_t idx = file.find_last_of('\\'); idx != std::string::npos)
				{
					file = file.substr(idx + 1);
					file = dir + file;
					hr = material.texture->Create(file.c_str());
				}

				// ファイル目のパスが"\\ではなく"/"の場合の対応
				if (FAILED(hr)) {
					if (size_t idx = file.find_last_of('/'); idx != std::string::npos)
					{
						file = file.substr(idx + 1);
						file = dir + file;
						hr = material.texture->Create(file.c_str());
					}
				}
			}
			// 失敗: FBXが参照するテクスチャが見つからない場合はダイアログを出さずログのみ
			// (このプロジェクトではパックのBaseColorをSetTextureで手動割当するため無害)
			if (FAILED(hr)) {
				DebugLog::log(DebugLog::ERROR_LOG, path.C_Str());
				material.texture = nullptr;
			}
		}
		else {
			material.texture = nullptr;
		}

		// マテリアル追加
		m_materials.push_back(material);
	}

	DebugLog::log(DebugLog::INFO_LOG, "モデル読み込み完了");
	return true;
}


void Model::LoadAnimation(const char* FileName, const char* Name, bool flip)
{
	int flag = 0;
	if (flip) flag |= aiProcess_ConvertToLeftHanded;	// 左手系変更オプションがまとまったもの
	m_Animation[Name] = aiImportFile(FileName, flag);
	assert(m_Animation[Name]);
}

void Model::SetTexture(std::shared_ptr<Texture> tex)
{
	for (auto& m : m_materials) m.texture = tex;
}

void Model::SetTextureAt(size_t index, std::shared_ptr<Texture> tex)
{
	if (index < m_materials.size()) m_materials[index].texture = tex;
}

size_t Model::GetMaterialCount() const
{
	return m_materials.size();
}

// FBX自身がテクスチャを読み込めたか(1つでもあればtrue)。Quaternius等のtrim sheetは
// マテリアルごとに違う貼图を参照するので、これがtrueならSetTextureで上書きしない。
bool Model::HasAnyTexture() const
{
	for (auto& m : m_materials) if (m.texture) return true;
	return false;
}

const char* Model::GetMaterialName(size_t index) const
{
	return (index < m_materials.size()) ? m_materials[index].name.c_str() : "";
}

//--- モデル空間(スケール適用前の生頂点)の境界箱(AABB)を計算する
void Model::GetLocalAABB(DirectX::XMFLOAT3& outMin, DirectX::XMFLOAT3& outMax)
{
	outMin = DirectX::XMFLOAT3( 1e18f,  1e18f,  1e18f);
	outMax = DirectX::XMFLOAT3(-1e18f, -1e18f, -1e18f);
	if (!m_pScene) return;
	for (unsigned int i = 0; i < m_pScene->mNumMeshes; ++i)
	{
		const aiMesh* m = m_pScene->mMeshes[i];
		if (IsCollisionMeshName(m->mName.C_Str())) continue;	// 衝突体は境界箱に含めない
		for (unsigned int j = 0; j < m->mNumVertices; ++j)
		{
			const aiVector3D& v = m->mVertices[j];
			if (v.x < outMin.x) outMin.x = v.x;
			if (v.y < outMin.y) outMin.y = v.y;
			if (v.z < outMin.z) outMin.z = v.z;
			if (v.x > outMax.x) outMax.x = v.x;
			if (v.y > outMax.y) outMax.y = v.y;
			if (v.z > outMax.z) outMax.z = v.z;
		}
	}
}

void Model::AppendLocalVertices(std::vector<DirectX::XMFLOAT3>& out) const
{
	if (!m_pScene) return;
	for (unsigned int i = 0; i < m_pScene->mNumMeshes; ++i)
	{
		const aiMesh* m = m_pScene->mMeshes[i];
		if (IsCollisionMeshName(m->mName.C_Str())) continue;	// GetLocalAABB と同じ頂点集合にそろえる
		for (unsigned int j = 0; j < m->mNumVertices; ++j)
		{
			const aiVector3D& v = m->mVertices[j];
			out.push_back(DirectX::XMFLOAT3(v.x, v.y, v.z));
		}
	}
}

void Model::AppendLocalTriangles(std::vector<DirectX::XMFLOAT3>& out) const
{
	if (!m_pScene) return;
	for (unsigned int i = 0; i < m_pScene->mNumMeshes; ++i)
	{
		const aiMesh* m = m_pScene->mMeshes[i];
		if (IsCollisionMeshName(m->mName.C_Str())) continue;
		for (unsigned int f = 0; f < m->mNumFaces; ++f)
		{
			const aiFace& face = m->mFaces[f];
			if (face.mNumIndices != 3) continue;	// 点/線は面ではない(Triangulate 済みなので面は全部三角形)
			for (unsigned int k = 0; k < 3; ++k)
			{
				const aiVector3D& v = m->mVertices[face.mIndices[k]];
				out.push_back(DirectX::XMFLOAT3(v.x, v.y, v.z));
			}
		}
	}
}

void Model::Draw(int texSlot)
{
	m_pVS->Bind();
	m_pPS->Bind();
	auto it = m_meshes.begin();
	// 20230909-02 レジスタ５にセット
	GetContext()->VSSetConstantBuffers(5, 1, &m_BoneCombMtxCBuffer);
	while (it != m_meshes.end())
	{
		if (texSlot >= 0)
			m_pPS->SetTexture(texSlot, m_materials[it->materialID].texture.get());
		it->mesh->Draw();
		++it;
	}
}

void Model::RemakeVertex(int vtxSize, const std::function<void(RemakeInfo& data)>& func)
{
	auto it = m_meshes.begin();

	while (it != m_meshes.end())
	{
		MeshBuffer::Description desc = it->mesh->GetDesc();

		char* newVtx = new char[vtxSize * desc.vtxCount];
		RemakeInfo data = {};
		data.vtxNum = desc.vtxCount;
		data.dest = newVtx;
		data.source = desc.pVtx;
		data.idxNum = desc.idxCount;
		data.idx = desc.pIdx;
		func(data);

		desc.pVtx = newVtx;
		desc.vtxSize = vtxSize;
		it->mesh = std::make_shared<MeshBuffer>(desc);

		delete[] newVtx;
		++it;
	}
}

void Model::MakeDefaultShader()
{
	const char* vsCode = R"EOT(
struct VS_IN {
	float3 pos : POSITION0;
	float3 normal : NORMAL0;
	float2 uv : TEXCOORD0;
};
struct VS_OUT {
	float4 pos : SV_POSITION;
};
VS_OUT main(VS_IN vin) {
	VS_OUT vout;
	vout.pos = float4(vin.pos, 1.0f);
	vout.pos.z *= 0.1f;
	return vout;
})EOT";
	const char* psCode = R"EOT(
struct PS_IN {
	float4 pos : SV_POSITION;
};
float4 main(PS_IN pin) : SV_TARGET
{
	return float4(1.0f, 0.0f, 1.0f, 1.0f);
})EOT";
	m_defVS = std::make_shared<VertexShader>();
	m_defVS->Compile(vsCode);
	m_defPS = std::make_shared<PixelShader>();
	m_defPS->Compile(psCode);
}

// 再帰的ボーン生成
void Model::CreateBone(const aiNode* node)
{
	BONE bone;
	// アニメーションの無いノード(アーマチュア・FBX の軸合わせのノード等)は元の変換のまま。
	//   旧版は単位行列で始めていた = 動作の通道が無いノードの回転・大きさが消えた
	bone.AnimationMatrix = aiMtxToDxMtx(node->mTransformation);
	bone.BindMatrix = bone.AnimationMatrix;
	aiQuaternion bindRot;
	node->mTransformation.Decompose(bone.bindScale, bindRot, bone.bindPosition);
	if (node->mParent) bone.parentName = node->mParent->mName.C_Str();

	m_Bone[node->mName.C_Str()] = bone;
	DebugLog::log(DebugLog::INFO_LOG,"BoneName = ", node->mName.C_Str());

	for (unsigned int n = 0; n < node->mNumChildren; n++)
	{
		CreateBone(node->mChildren[n]);
	}

}

// アニメーションを名前で探す。LoadAnimation で読んだ別ファイルの動作が先、無ければモデル自身のファイルの動作
//   (FBX に焼き込まれた動作。名前が "" か、ファイル内の動作名と一致する時)
const aiAnimation* Model::FindAnimation(const char* name) const
{
	auto it = m_Animation.find(name ? name : "");
	if (it != m_Animation.end() && it->second && it->second->HasAnimations()) return it->second->mAnimations[0];
	if (m_pScene && m_pScene->HasAnimations())
	{
		if (!name || !name[0]) return m_pScene->mAnimations[0];
		for (unsigned int i = 0; i < m_pScene->mNumAnimations; ++i)
			if (strcmp(m_pScene->mAnimations[i]->mName.C_Str(), name) == 0) return m_pScene->mAnimations[i];
	}
	return nullptr;
}

namespace
{
	// 1秒あたりの tick。FBX が 0 を入れて来る事がある(Assimp の慣習で 25 とみなす)
	const double ASSIMP_DEFAULT_TICKS_PER_SECOND = 25.0;
	double TicksPerSecond(const aiAnimation* a) { return (a->mTicksPerSecond > 0.0) ? a->mTicksPerSecond : ASSIMP_DEFAULT_TICKS_PER_SECOND; }

	// 時刻 t(tick)を挟む2つの鍵の番号と、その間の割合 0..1。鍵が1つなら両方 0
	template<class Key> void FindKeys(const Key* keys, unsigned int n, double t, unsigned int& a, unsigned int& b, float& f)
	{
		a = b = 0; f = 0.0f;
		if (n <= 1) return;
		if (t <= keys[0].mTime) return;
		if (t >= keys[n - 1].mTime) { a = b = n - 1; return; }
		unsigned int lo = 0, hi = n - 1;	// 二分探索: keys[lo].mTime <= t < keys[hi].mTime
		while (hi - lo > 1) { const unsigned int mid = (lo + hi) / 2; if (keys[mid].mTime <= t) lo = mid; else hi = mid; }
		a = lo; b = hi;
		const double span = keys[b].mTime - keys[a].mTime;
		f = (span > 0.0) ? (float)((t - keys[a].mTime) / span) : 0.0f;
	}
}

float Model::GetAnimationDuration(const char* name) const
{
	const aiAnimation* a = FindAnimation(name);
	return a ? (float)(a->mDuration / TicksPerSecond(a)) : 0.0f;
}

// アニメーション更新(秒で取る。鍵の間は補間する)
void Model::UpdateAnimation(const char* AnimationName, float seconds, bool bindTranslation, bool loop, const char* blendFrom, float fromSeconds, float blend)
{
	const aiAnimation* animation = FindAnimation(AnimationName);
	if (!animation || !m_pScene) return;

	// 時刻(tick)。ループ = 長さで割った余り
	double t = seconds * TicksPerSecond(animation);
	if (loop && animation->mDuration > 0.0) { t = fmod(t, animation->mDuration); if (t < 0.0) t += animation->mDuration; }
	const aiAnimation* source = blendFrom ? FindAnimation(blendFrom) : nullptr;
	const double sourceTime = source ? fromSeconds * TicksPerSecond(source) : 0.0;

	for (unsigned int c = 0; c < animation->mNumChannels; c++)
	{
		const aiNodeAnim* nodeAnim = animation->mChannels[c];
		auto found = m_Bone.find(nodeAnim->mNodeName.C_Str());
		if (found == m_Bone.end()) continue;	// このモデルに無い骨(別の骨組み用の動作の余分な骨)
		BONE* bone = &found->second;

		unsigned int a, b; float f;
		aiQuaternion rot(1.0f, 0.0f, 0.0f, 0.0f);
		if (nodeAnim->mNumRotationKeys > 0)
		{
			FindKeys(nodeAnim->mRotationKeys, nodeAnim->mNumRotationKeys, t, a, b, f);
			aiQuaternion::Interpolate(rot, nodeAnim->mRotationKeys[a].mValue, nodeAnim->mRotationKeys[b].mValue, f);	// Slerp
			rot.Normalize();
		}
		aiVector3D pos = bone->bindPosition;
		if (!bindTranslation && nodeAnim->mNumPositionKeys > 0)
		{
			FindKeys(nodeAnim->mPositionKeys, nodeAnim->mNumPositionKeys, t, a, b, f);
			pos = nodeAnim->mPositionKeys[a].mValue + (nodeAnim->mPositionKeys[b].mValue - nodeAnim->mPositionKeys[a].mValue) * f;
		}
		// A partial backswing starts from the actual release pose. The two
		// clips share a rig but the importer may reorder their channels.
		if (source && blend < 1.0f)
		{
			const aiNodeAnim* from = (c < source->mNumChannels) ? source->mChannels[c] : nullptr;
			if (!from || from->mNodeName != nodeAnim->mNodeName)
			{
				from = nullptr;
				for (unsigned int i = 0; i < source->mNumChannels; ++i)
					if (source->mChannels[i]->mNodeName == nodeAnim->mNodeName) { from = source->mChannels[i]; break; }
			}
			if (from && from->mNumRotationKeys)
			{
				FindKeys(from->mRotationKeys, from->mNumRotationKeys, sourceTime, a, b, f);
				aiQuaternion start, mixed;
				aiQuaternion::Interpolate(start, from->mRotationKeys[a].mValue, from->mRotationKeys[b].mValue, f);
				aiQuaternion::Interpolate(mixed, start, rot, blend);
				rot = mixed.Normalize();
			}
			if (from && !bindTranslation && from->mNumPositionKeys)
			{
				FindKeys(from->mPositionKeys, from->mNumPositionKeys, sourceTime, a, b, f);
				const aiVector3D start = from->mPositionKeys[a].mValue + (from->mPositionKeys[b].mValue - from->mPositionKeys[a].mValue) * f;
				pos = start + (pos - start) * blend;
			}
		}
		const aiVector3D& scl = bone->bindScale;	// 大きさの鍵は使わない(骨の大きさは変えない)

		Matrix scalemtx = Matrix::CreateScale(scl.x, scl.y, scl.z);
		Matrix rotmtx   = Matrix::CreateFromQuaternion(Quaternion(rot.x, rot.y, rot.z, rot.w));
		Matrix transmtx = Matrix::CreateTranslation(pos.x, pos.y, pos.z);
		bone->AnimationMatrix = scalemtx * rotmtx * transmtx;
	}

	RefreshPose();
}

void Model::RefreshPose()
{
	if (!m_pScene) return;
	UpdateBoneMatrix(m_pScene->mRootNode, Matrix());	// Matrix() = 単位行列(Matrix::Identity は SimpleMath の .cpp が無くリンクできない)

	// 定数バッファに書き込むための情報を生成(入れ物の数を超える分は捨てる = 書き込みが溢れない)
	const size_t MAX_BONE_MATRICES = sizeof(CBBoneCombMatrix) / sizeof(XMFLOAT4X4);
	m_bonecombmtxcontainer.clear();
	m_bonecombmtxcontainer.resize(m_Bone.size() < MAX_BONE_MATRICES ? m_Bone.size() : MAX_BONE_MATRICES);
	for (auto& data : m_Bone)
		if (data.second.idx >= 0 && (size_t)data.second.idx < m_bonecombmtxcontainer.size())
			m_bonecombmtxcontainer[data.second.idx] = data.second.Matrix;

	BoneUpdate();
}

bool Model::GetBoneGlobal(const char* boneName, DirectX::XMMATRIX& out) const
{
	auto it = m_Bone.find(boneName ? boneName : "");
	if (it == m_Bone.end()) return false;
	out = it->second.GlobalMatrix;
	return true;
}

bool Model::RotateBoneGlobal(const char* boneName, DirectX::FXMMATRIX rotation, DirectX::FXMVECTOR pivot)
{
	auto it = m_Bone.find(boneName ? boneName : "");
	if (it == m_Bone.end()) return false;
	BONE& bone = it->second;
	// 新しい全体の姿勢 G' = G × (pivot を原点へ) × 回転 × (戻す)。行ベクトル(v × M)の並び
	const XMMATRIX g = XMMATRIX(bone.GlobalMatrix) * XMMatrixTranslationFromVector(XMVectorNegate(pivot)) * rotation * XMMatrixTranslationFromVector(pivot);
	// 局部 = 全体 × 親の全体の逆(G = L × P なので L = G × P⁻¹)
	XMMATRIX parent = XMMatrixIdentity();
	auto p = m_Bone.find(bone.parentName);
	if (p != m_Bone.end()) parent = p->second.GlobalMatrix;
	bone.AnimationMatrix = g * XMMatrixInverse(nullptr, parent);
	bone.GlobalMatrix = g;	// 続けて子の骨を回す時の為に今すぐ反映(子の全体の姿勢は RefreshPose で付いて来る)
	return true;
}

bool Model::ScaleBoneLocal(const char* boneName, float scale)
{
	auto it = m_Bone.find(boneName ? boneName : "");
	if (it == m_Bone.end()) return false;
	// 局部の行列の前に縮小 = 骨の根元(関節)を中心に、その骨と子の骨に付いた頂点が縮む
	it->second.AnimationMatrix = XMMatrixScaling(scale, scale, scale) * XMMATRIX(it->second.AnimationMatrix);
	return true;
}

bool Model::TranslateBoneGlobal(const char* boneName, DirectX::FXMVECTOR offset)
{
	auto it = m_Bone.find(boneName ? boneName : "");
	if (it == m_Bone.end()) return false;
	BONE& bone = it->second;
	const XMMATRIX g = XMMATRIX(bone.GlobalMatrix) * XMMatrixTranslationFromVector(offset);	// G' = G × 平行移動
	XMMATRIX parent = XMMatrixIdentity();
	auto p = m_Bone.find(bone.parentName);
	if (p != m_Bone.end()) parent = p->second.GlobalMatrix;
	bone.AnimationMatrix = g * XMMatrixInverse(nullptr, parent);	// L = G' × P⁻¹
	bone.GlobalMatrix = g;
	return true;
}

bool Model::ResetBoneToBind(const char* boneName)
{
	auto it = m_Bone.find(boneName ? boneName : "");
	if (it == m_Bone.end()) return false;
	it->second.AnimationMatrix = it->second.BindMatrix;
	return true;
}

void Model::BindBones() const
{
	GetContext()->VSSetConstantBuffers(5, 1, &m_BoneCombMtxCBuffer);
}

void Model::UpdateBoneMatrix(const aiNode* node, const Matrix& matrix)
{
	if (node->mName.length <= 0)
	{
		DebugLog::log(DebugLog::ERROR_LOG, "ノード(ボーン)名が取得できていないorない");
		Error("ノード(ボーン)名が取得できていないorない");
		return;
	}
	// 引数で渡されたノード名をキーとしてボーン情報を取得する
	BONE* bone = &m_Bone[node->mName.C_Str()];

	//マトリクスの乗算順番に注意

	// ボーンコンビネーション行列生成				
	Matrix bonecombinationmtx = bone->OffsetMatrix * bone->AnimationMatrix * matrix;	// ボーンオフセット行列×ボーンアニメメーション行列×逆ボーンオフセット行列

	bone->Matrix = bonecombinationmtx;			// ボーンコンビネーション行列をボーン情報に反映させる

	// 自分の姿勢を表す行列を作成
	Matrix mybonemtx = bone->AnimationMatrix * matrix;
	bone->GlobalMatrix = mybonemtx;			// モデル空間の姿勢(GetBoneGlobal: 手に道具を持たせる)

	for (unsigned int n = 0; n < node->mNumChildren; n++)
	{
		UpdateBoneMatrix(node->mChildren[n], mybonemtx);
	}
}

/*----------------------------
コンスタントバッファを作成(MAPで書き換え可能)
------------------------------*/
bool  Model::CreateConstantBufferWrite(
	ID3D11Device* device,					// デバイスオブジェクト
	unsigned int bytesize,					// コンスタントバッファサイズ
	ID3D11Buffer** pConstantBuffer			// コンスタントバッファ
) {

	// コンスタントバッファ生成
	D3D11_BUFFER_DESC bd;

	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DYNAMIC;							// バッファ使用方法
	bd.ByteWidth = bytesize;								// バッファの大き
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;				// コンスタントバッファ
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;				// CPUアクセス可能

	HRESULT hr = device->CreateBuffer(&bd, nullptr, pConstantBuffer);
	if (FAILED(hr)) {
		MessageBox(nullptr, "CreateBuffer(constant buffer) error", "Error", MB_OK);
		return false;
	}

	return true;
}

// ボーンコンビネーション行列バッファ格納
void Model::BoneUpdate()
{
	// メッシュから更新されたボーンコンビネーション行列群を取得
	const std::vector<Matrix> mtxcontainer = m_bonecombmtxcontainer;			// 20231231 DX化

	// 定数バッファ更新
	D3D11_MAPPED_SUBRESOURCE MappedResource;
	CBBoneCombMatrix* pData = nullptr;

	HRESULT hr = GetContext()->Map(
		m_BoneCombMtxCBuffer,
		0,
		D3D11_MAP_WRITE_DISCARD,
		0,
		&MappedResource);

	if (SUCCEEDED(hr)) {
		pData = (CBBoneCombMatrix*)MappedResource.pData;
		memcpy(pData->BoneCombMtx,
			mtxcontainer.data(),
			sizeof(Matrix) * mtxcontainer.size());									// 20231231 DX化
		GetContext()->Unmap(m_BoneCombMtxCBuffer, 0);
	}
}

// サブセットに紐づいているボーン情報を取得する
std::vector<Model::BONE> Model::GetBoneInfo(const aiMesh* mesh) {

	std::vector<BONE> bones;		// このサブセットメッシュで使用されているボーンコンテナ

	// ボーン数分ループ
	for (unsigned int bidx = 0; bidx < mesh->mNumBones; bidx++) {

		BONE bone{};

		// ボーン名取得
		bone.Bonename = std::string(mesh->mBones[bidx]->mName.C_Str());
		// メッシュノード名
		if (mesh->mBones[bidx]->mNode != nullptr)
		{
			bone.Meshname = std::string(mesh->mBones[bidx]->mNode->mName.C_Str());
		}
		else {
			DebugLog::log(DebugLog::WARNING_LOG,"ノード情報がNULL");
		}

		// アーマチュアノード名
		if (mesh->mBones[bidx]->mArmature != nullptr)
		{
			bone.Armaturename = std::string(mesh->mBones[bidx]->mArmature->mName.C_Str());
		}
		else {
			DebugLog::log(DebugLog::WARNING_LOG,"アーマチュア情報がNULL");
		}
		// ボーンオフセット行列取得
		bone.OffsetMatrix = aiMtxToDxMtx(mesh->mBones[bidx]->mOffsetMatrix);

		// ウェイト情報抽出
		bone.weights.clear();
		for (unsigned int widx = 0; widx < mesh->mBones[bidx]->mNumWeights; widx++) {

			WEIGHT w;
			w.meshname = bone.Meshname;										// メッシュ名
			w.bonename = bone.Bonename;										// ボーン名

			w.weight = mesh->mBones[bidx]->mWeights[widx].mWeight;			// 重み
			w.vertexindex = mesh->mBones[bidx]->mWeights[widx].mVertexId;	// 頂点インデックス
			bone.weights.emplace_back(w);
		}

		// コンテナに登録
		bones.emplace_back(bone);

		// ボーン辞書にも反映させる
		m_Bone[mesh->mBones[bidx]->mName.C_Str()].OffsetMatrix = aiMtxToDxMtx(mesh->mBones[bidx]->mOffsetMatrix);   // 20231231 DX化

	}

	return bones;
}


SimpleMath::Matrix Model::GetScaleBaseMatrix()
{
	return DirectX::XMMatrixScaling(m_scaleBase, m_scaleBase, m_scaleBase);
}

float Model::GetScaleBase()
{
	return m_scaleBase;
}


// assimp行列をDIRECTXの行列に変換する
DirectX::SimpleMath::Matrix Model::aiMtxToDxMtx(const aiMatrix4x4& aimatrix) {

	DirectX::SimpleMath::Matrix dxmtx = {
	   aimatrix.a1,aimatrix.b1,aimatrix.c1,aimatrix.d1,
	   aimatrix.a2,aimatrix.b2,aimatrix.c2,aimatrix.d2,
	   aimatrix.a3,aimatrix.b3,aimatrix.c3,aimatrix.d3,
	   aimatrix.a4,aimatrix.b4,aimatrix.c4,aimatrix.d4
	};

	return dxmtx;
}
