// Authored smith animations, camera-relative arms and hand sockets.
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "CameraBase.h"
#include "Model.h"
#include "LitRender.h"
#include "PropMaterials.h"
#include "Lerp.h"
#include "DirectX.h"
#include "Geometory.h"
#include "AimSystem.h"
#include <cfloat>
#include <algorithm>
#include "imgui.h"

using namespace DirectX;

namespace
{
	const char* const DWARF_MODEL_PATH = "Assets/Model/Dwarf/anim_title_hammer.fbx";
	const char* const DWARF_VICTORY_PATH = "Assets/Model/Dwarf/anim_victory_idle.fbx";	// Mixamo "Victory Idle"(結算: 剣の展示の横でずっと)
	const char* const DWARF_WALK_PATH = "Assets/Model/Dwarf/anim_walk.fbx";	// Mixamo "Walking"(開場: 外から裏口へ歩く。2026-12-18)
	const char* const DWARF_OBJ_KEY    = "Dwarf";
	const char* const DWARF_REST_CLIP  = "";			// FBX 自身の動作の最初 = 立った姿勢(背丈を測る)
	const char* const DWARF_VICTORY_CLIP = "Victory";
	const char* const BONE_HEAD_TOP    = "mixamorig:HeadTop_End";
	const char* const BONE_TOE_L       = "mixamorig:LeftToe_End";
	const char* const BONE_TOE_R       = "mixamorig:RightToe_End";
	const char* const DWARF_MATERIAL   = "Dwarf";			// 材質表に無ければ既定(布・革の粗さ)
	const float MIN_LENGTH = 1e-4f;							// 0 で割らない / 向きが決まらない長さ

	XMVECTOR Pos(FXMMATRIX m) { return XMVectorSetW(m.r[3], 1.0f); }	// 行列の位置(行ベクトルの並び = 4行目)
}

//--- 一度だけ読む(SceneForge は作り直されても、モデルは CreateObj の共有の入れ物に残る)
void SceneForge::LoadDwarf()
{
	m_fpArms = GetObj<Model>("DwarfViewArms");
	if (!m_fpArms)
	{
		m_fpArms = CreateObj<Model>("DwarfViewArms");
		if (!m_fpArms->Load("Assets/Model/Dwarf/fp_arms.fbx", 1.0f, true, false)) m_fpArms = nullptr;
	}
	m_dwarf = GetObj<Model>(DWARF_OBJ_KEY);
	if (!m_dwarf)
	{
		m_dwarf = CreateObj<Model>(DWARF_OBJ_KEY);
		const bool LEFT_HANDED = true;	// 他のモデルと同じ左手系
		const bool KEEP_BONES  = false;	// simple モード(全ノード焼き込み)だと骨が消える
		if (!m_dwarf->Load(DWARF_MODEL_PATH, 1.0f, LEFT_HANDED, KEEP_BONES)) { m_dwarf = nullptr; return; }
		m_dwarf->LoadAnimation(DWARF_VICTORY_PATH, DWARF_VICTORY_CLIP, LEFT_HANDED);
		m_dwarf->LoadAnimation(DWARF_WALK_PATH, DWARF_WALK_CLIP, LEFT_HANDED);
	}
	MeasureWalkClip();	// 歩く速さと足音の時刻(Opening.cpp)。下の背丈の測りが最後に立った姿勢へ戻す
	// 立った姿勢で背丈とつま先の高さを測る(モデル空間)
	m_dwarf->UpdateAnimation(DWARF_REST_CLIP, 0.0f);
	XMMATRIX head, toeL, toeR;
	if (m_dwarf->GetBoneGlobal(BONE_HEAD_TOP, head) && m_dwarf->GetBoneGlobal(BONE_TOE_L, toeL) && m_dwarf->GetBoneGlobal(BONE_TOE_R, toeR))
	{
		const float headY = XMVectorGetY(head.r[3]);
		m_dwarfToeY = fminf(XMVectorGetY(toeL.r[3]), XMVectorGetY(toeR.r[3]));
		m_dwarfModelHeight = headY - m_dwarfToeY;
	}
}

//--- 結算での立ち位置(2026-12-03 ユーザーの絵): 鏡頭の最後の引き(高い所から見下ろす, ResultFarShot)の画面の
//    m_dwarfResultScreen(左上 0,0 … 右下 1,1)の点から、床へ視線を下ろした所に立つ。カメラの方を向き、見上げる
//    (LookUpAtCamera)。画面の位置で決めるので、金床や部屋の配置を変えても絵の同じ所に立つ
float SceneForge::DwarfScale() const
{
	return (m_dwarfModelHeight > MIN_LENGTH) ? (m_walkEyeH + DWARF_TOP_ABOVE_EYE) / m_dwarfModelHeight : 1.0f;
}

XMMATRIX SceneForge::DwarfResultWorld()
{
	XMVECTOR eye, look;
	ResultFarShot(eye, look);
	const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
	const XMVECTOR fwd = XMVector3Normalize(look - eye);
	const XMVECTOR right = XMVector3Normalize(XMVector3Cross(up, fwd));	// 左手系: 上 × 前 = 右
	const XMVECTOR camUp = XMVector3Cross(fwd, right);
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	const float aspect = (disp.y > 0.0f) ? disp.x / disp.y : 1.0f;
	const float tanHalf = tanf(m_camFov * 0.5f);	// 縦の画角(SetFovY)
	const float ndcX = m_dwarfResultScreen[0] * 2.0f - 1.0f, ndcY = 1.0f - m_dwarfResultScreen[1] * 2.0f;
	const XMVECTOR ray = fwd + right * (ndcX * tanHalf * aspect) + camUp * (ndcY * tanHalf);
	// 床(家の中の床の高さ)と交わる所
	const float floorY = m_walkFloorY;
	const float dy = XMVectorGetY(ray);
	const float tHit = (dy < -MIN_LENGTH) ? (floorY - XMVectorGetY(eye)) / dy : 0.0f;
	const XMVECTOR p = eye + ray * tHit;
	const float px = XMVectorGetX(p), pz = XMVectorGetZ(p);
	const float yaw = atan2f(XMVectorGetX(eye) - px, XMVectorGetZ(eye) - pz);	// カメラの方を見る
	const float s = DwarfScale();
	return XMMatrixScaling(s, s, s) * XMMatrixRotationY(yaw + m_dwarfYaw) * XMMatrixTranslation(px, floorY - m_dwarfToeY * s, pz);
}

//--- 見上げる: 胸 → 首 → 頭の順に少しずつ回し、顔をカメラへ向ける(見下ろす鏡頭の中で矮人がこちらを見上げる)。
//    回す量 = 体の正面の向き → 頭からカメラへの向き(最大 DWARF_LOOK_MAX)。3つの骨に割合で分ける = 首だけ折れない
void SceneForge::DwarfLookAtCamera(FXMVECTOR eyeWorld)
{
	static const char* const LOOK_BONES[] = { "mixamorig:Spine2", "mixamorig:Neck", "mixamorig:Head" };
	static const float LOOK_SHARE[] = { 0.25f, 0.35f, 0.40f };	// 胸・首・頭に分ける割合(合計 1)
	const XMMATRIX inv = XMMatrixInverse(nullptr, DwarfWorld());
	XMMATRIX head;
	if (!m_dwarf->GetBoneGlobal("mixamorig:Head", head)) return;
	const XMVECTOR toCam = XMVector3Normalize(XMVector3TransformCoord(eyeWorld, inv) - Pos(head));	// モデル空間
	// 体の正面(モデル空間)= 世界でカメラの方へ向けた水平の向き
	XMVECTOR facingW = XMVectorSetY(eyeWorld - DwarfWorld().r[3], 0.0f);
	if (XMVectorGetX(XMVector3Length(facingW)) < MIN_LENGTH) return;
	const XMVECTOR facing = XMVector3Normalize(XMVector3TransformNormal(XMVector3Normalize(facingW), inv));
	XMVECTOR q = XMQuaternionRotationMatrix(RotationFromTo(facing, toCam));
	XMVECTOR axis; float angle;
	XMQuaternionToAxisAngle(&axis, &angle, q);
	if (angle > DWARF_LOOK_MAX) q = XMQuaternionRotationAxis(axis, DWARF_LOOK_MAX);	// 真上を向く程は曲げない
	for (int i = 0; i < (int)_countof(LOOK_BONES); ++i)
	{
		XMMATRIX b;
		if (!m_dwarf->GetBoneGlobal(LOOK_BONES[i], b)) continue;
		const XMVECTOR part = XMQuaternionSlerp(XMQuaternionIdentity(), q, LOOK_SHARE[i]);
		m_dwarf->RotateBoneGlobal(LOOK_BONES[i], XMMatrixRotationQuaternion(part), Pos(b));
		m_dwarf->RefreshPose();
	}
}

// Locations in the exported rigs at contact. Assimp converts forward to -Z
// and the FBX rig node converts the authored metres to centimetres.
namespace
{
	constexpr float CM_PER_METRE = 100.0f;
	const XMFLOAT3 TITLE_CONTACT_METRES(-0.028791f, 0.754457f, -0.518573f);
	const XMFLOAT3 FP_CONTACT_METRES(-0.023154f, -0.198148f, -1.070564f);
}

XMMATRIX SceneForge::DwarfWorld()
{
	if (m_state == GAME_RESULT) return DwarfResultWorld();
	if (OpeningActive()) return OpeningDwarfWorld();	// 開場: 外の道を歩いている(Opening.cpp)
	const XMFLOAT3 hit = HammerStrikePoint();
	const XMVECTOR anchor = XMLoadFloat3(&hit);
	const float scale = DwarfScale();
	if (DwarfFirstPerson())
	{
		const XMFLOAT4X4 view = GetObj<CameraBase>("Camera")->GetView(false);
		const float armScale = scale * m_fpArmSize;
		XMMATRIX world = XMMatrixScaling(armScale, armScale, armScale) * XMMatrixRotationY(XM_PI)
			// Scale around the working depth, so a smaller arm stays at the
			// same distance from the lens and actually occupies fewer pixels.
			* XMMatrixTranslation(0, 0, -FP_CONTACT_METRES.z * CM_PER_METRE * (scale - armScale))
			* XMMatrixInverse(nullptr, XMLoadFloat4x4(&view));
		const XMVECTOR contact = XMLoadFloat3(&FP_CONTACT_METRES) * CM_PER_METRE;
		const XMVECTOR offset = anchor - XMVector3TransformCoord(contact, world);
		world.r[3] += XMVectorSetW(offset * m_fpReach, 0);
		return world;
	}
	const XMMATRIX pose = XMMatrixScaling(scale, scale, scale) * XMMatrixRotationY(AnvilViewYaw() + m_dwarfYaw + m_dwarfTitleYaw);	// 当たる点(下の anchor)を中心に回る
	const XMVECTOR localHit = XMLoadFloat3(&TITLE_CONTACT_METRES) * CM_PER_METRE;
	XMVECTOR origin = anchor - XMVector3TransformNormal(localHit, pose);
	const float floor = GroundUnder(XMVectorGetX(origin), XMVectorGetZ(origin));
	origin = XMVectorSetY(origin, floor - m_dwarfToeY * scale);
	return pose * XMMatrixTranslationFromVector(origin);
}

namespace
{
	const char* const BONE_R_ARM    = "mixamorig:RightArm";
	const char* const BONE_R_FORE   = "mixamorig:RightForeArm";
	const char* const BONE_R_HAND   = "mixamorig:RightHand";
	const char* const BONE_R_SOCKET = "RightHandSocket";
	const char* const BONE_R_INDEX  = "mixamorig:RightHandIndex1";	// 人差し指の付け根(拳の親指の側)
	const char* const BONE_R_MIDDLE = "mixamorig:RightHandMiddle1";	// 中指の付け根(手首 → ここ = 拳の向き)
	const char* const BONE_R_PINKY  = "mixamorig:RightHandPinky1";	// 小指の付け根(拳の柄尻の側)
	const float NO_BLEND = 1e-4f;	// これ未満の割合は「握り直さない」
	const float POLE_RANGE = XM_PI;		// 肘を動画の位置から回して探す範囲(± rad)= 円を一周。2026-12-05 F5: ±90° の端(90°)に張り付いていた
	const int   POLE_STEPS = 73;		// 探す刻みの数(一周を 5° 刻み)
	const float WRIST_BEND_MAX = XMConvertToRadians(70.0f);	// 手首が無理なく曲がる角(人の手首の曲げ・反らし ≈ 70〜80°)
	const float WRIST_OVER_COST = 4.0f;	// それを超えた角(rad)の重さ = 超えるくらいなら肘・肩を大きく回す
	// 肘の向きの連続性(2026-12-05 F5: 振りかぶりの頂点で前腕と手首が一瞬ガクッと跳ねた)。毎フレーム一番良い肘を選び直すと、
	//   良さの近い2か所(局所解)の間で肘が飛ぶ = ポールフリップ。前のフレームの肘から離れる事を重く数え、さらに滑らかに追う
	const float POLE_CONTINUITY = 2.0f;		// 前のフレームの肘から回す角(rad)の重さ
	const float POLE_SMOOTH_TIME = 0.08f;	// 選んだ肘へ追い付く時定数(s)。指数で寄せる = 刻み(5°)の段差も見えない
	const char* const GRIP_LOG_PATH = "Assets/grip_log.csv";	// F4「矮人の握り」中だけ毎フレーム書く(動画の一周ごとに書き直す)
	float WrapAngle(float a) { return atan2f(sinf(a), cosf(a)); }	// −π..π へ
	const float GRIP_DEBUG_LEN = 0.15f;	// F4 の矢印の長さ(m)

	// 鎚のメッシュ → 插座(手)の空間。メッシュの柄は Z 軸。握る点へ寄せ、柄の軸の周りに roll 回し、軸を入れ替えて縮める
	XMMATRIX HammerFromSocket(float roll)
	{
		constexpr float GRIP_Z_CM = 6.248057f;		// 前変換済みの SM_BS_Hammer_1 メッシュの握る点(Z)
		constexpr float TOOL_SCALE = 1.65f / CM_PER_METRE;
		const XMMATRIX axes(-g_XMIdentityR2, -g_XMIdentityR1, g_XMIdentityR0, g_XMIdentityR3); // mesh X → -Z, Y → -Y, Z → X
		return XMMatrixTranslation(0, 0, -GRIP_Z_CM) * XMMatrixRotationZ(roll) * axes * XMMatrixScaling(TOOL_SCALE, TOOL_SCALE, TOOL_SCALE);
	}

	XMVECTOR RotationOf(FXMMATRIX m)	// 骨の行列の回転だけ(大きさは捨てる)
	{
		XMVECTOR s, q, t;
		XMMatrixDecompose(&s, &q, &t, m);
		return q;
	}

	// 2本の向き(主の向き a, 副の向き b)から正規直交基底を作る(グラム・シュミット)。行 = a, b', a×b'
	bool OrthoBasis(FXMVECTOR a, FXMVECTOR b, XMMATRIX& out)
	{
		if (XMVectorGetX(XMVector3Length(a)) < MIN_LENGTH) return false;
		const XMVECTOR x = XMVector3Normalize(a);
		const XMVECTOR side = b - x * XMVector3Dot(b, x);
		if (XMVectorGetX(XMVector3Length(side)) < MIN_LENGTH) return false;
		const XMVECTOR y = XMVector3Normalize(side);
		out = XMMATRIX(x, y, XMVector3Cross(x, y), g_XMIdentityR3);
		return true;
	}

	float AngleOf(FXMVECTOR q) { return 2.0f * acosf(std::clamp(fabsf(XMVectorGetW(q)), 0.0f, 1.0f)); }	// 回転の大きさ(rad, 0..π)

	// スイング・ツイスト分解: 回転 q を「軸 axis の周りのねじれ」→「残りの曲げ(スイング)」に分ける。
	//   クォータニオンは q と −q が同じ回転(二重被覆)= w を正にそろえてから測る。そろえないとねじれが ±360° まで出る
	//   (2026-12-05 F5: −256° と出て、前腕を逆へ半回転させ手首がそれを戻していた = 手首が 132° に折れた原因)
	float TwistAbout(FXMVECTOR q, FXMVECTOR axis, XMVECTOR* swing = nullptr)
	{
		const XMVECTOR r = (XMVectorGetW(q) < 0.0f) ? XMVectorNegate(q) : q;
		const float s = XMVectorGetX(XMVector3Dot(r, axis));
		const float twist = 2.0f * atan2f(s, XMVectorGetW(r));	// −π..π
		if (swing) *swing = XMQuaternionMultiply(XMQuaternionInverse(XMQuaternionRotationAxis(axis, twist)), r);	// ねじれ → 曲げ の順
		return twist;
	}
}

// Fit the final approach to the iron while keeping the feet planted and the
// hammer orientation authored in the clip. Solve in model space (centimetres).
void SceneForge::FitTitleHammer()
{
	const float weight = std::clamp(1.0f - fabsf(m_autoTimer - TITLE_CONTACT_TIME) / m_titleFitWindow, 0.0f, 1.0f);
	if (weight <= 0) return;
	const XMMATRIX body = DwarfWorld();
	const XMFLOAT3 hit = HammerStrikePoint();
	const XMVECTOR target = XMVector3TransformCoord(XMLoadFloat3(&hit), XMMatrixInverse(nullptr, body));
	const float dy = XMVectorGetY(target) - TITLE_CONTACT_METRES.y * CM_PER_METRE;
	XMMATRIX c;
	if (!m_dwarf->GetBoneGlobal(BONE_R_HAND, c)) return;
	ReachRightWrist(Pos(c) + XMVectorSet(0, dy * weight * weight * (3 - 2 * weight), 0, 0));
}

//--- 右の二骨 IK(上腕・前腕)。手首を target(モデル空間 cm)へ運ぶ。手の向き(世界での回転)はそのまま残す
void SceneForge::ReachRightWrist(FXMVECTOR target)
{
	const char* arm = BONE_R_ARM;
	const char* fore = BONE_R_FORE;
	const char* hand = BONE_R_HAND;
	XMMATRIX a,b,c;
	if (!m_dwarf->GetBoneGlobal(arm,a) || !m_dwarf->GetBoneGlobal(fore,b) || !m_dwarf->GetBoneGlobal(hand,c)) return;
	const XMVECTOR shoulder = Pos(a), elbow = Pos(b), wrist = Pos(c);
	XMVECTOR direction = target - shoulder;
	const float upper = XMVectorGetX(XMVector3Length(elbow - shoulder));
	const float lower = XMVectorGetX(XMVector3Length(wrist - elbow));
	const float reach = XMVectorGetX(XMVector3Length(direction));
	if (reach < MIN_LENGTH || upper < MIN_LENGTH || lower < MIN_LENGTH) return;
	direction /= reach;
	const float d = std::clamp(reach, fabsf(upper - lower) + MIN_LENGTH, upper + lower - MIN_LENGTH);
	const float along = (upper*upper - lower*lower + d*d) / (2*d);
	const XMVECTOR plane = elbow - shoulder - direction * XMVector3Dot(elbow - shoulder,direction);
	if (XMVectorGetX(XMVector3LengthSq(plane)) < MIN_LENGTH * MIN_LENGTH) return;
	const XMVECTOR bend = direction*along + XMVector3Normalize(plane)*sqrtf(fmaxf(0,upper*upper-along*along));
	const XMMATRIX first = RotationFromTo(elbow - shoulder,bend);
	const XMMATRIX second = RotationFromTo(XMVector3TransformNormal(wrist-elbow,first),direction*d-bend);
	m_dwarf->RotateBoneGlobal(arm, first, shoulder);
	m_dwarf->RefreshPose();
	m_dwarf->RotateBoneGlobal(fore, second, shoulder+bend);
	m_dwarf->RefreshPose();
	m_dwarf->GetBoneGlobal(hand,c);
	m_dwarf->RotateBoneGlobal(hand, XMMatrixTranspose(first*second), Pos(c));
	m_dwarf->RefreshPose();
}

//--- 鎚の打つ面の向き(メッシュ空間)を一度だけ決める。頭の軸 = 頭の頂点が一番広がる、柄に直交する軸(打つ面 ↔ 反対の面)。
//    どちらの端が打つ面か = 当たる瞬間(TITLE_CONTACT_TIME)の動画で下を向く方。モデルを替えても同じ規則で決まる
void SceneForge::FindTitleHammerFace()
{
	Model* hammer = GetObj<Model>("MdlHammer");
	if (!hammer) return;
	if (!m_hammerHeadReady) { m_hammerHeadLocal = FindHammerHeadLocal(hammer); m_hammerHeadReady = true; }
	if (m_hammerHeadVerts.empty()) return;
	XMFLOAT3 mn, mx; hammer->GetLocalAABB(mn, mx);
	const int la = AimSystem::LongAxis(mn, mx);	// 柄の軸
	XMFLOAT3 hmn(FLT_MAX, FLT_MAX, FLT_MAX), hmx(-FLT_MAX, -FLT_MAX, -FLT_MAX);
	for (const XMFLOAT3& p : m_hammerHeadVerts)
	{
		hmn = XMFLOAT3(fminf(hmn.x, p.x), fminf(hmn.y, p.y), fminf(hmn.z, p.z));
		hmx = XMFLOAT3(fmaxf(hmx.x, p.x), fmaxf(hmx.y, p.y), fmaxf(hmx.z, p.z));
	}
	int headAxis = -1; float widest = -1.0f;
	for (int a = 0; a < 3; ++a)
		if (a != la && (&hmx.x)[a] - (&hmn.x)[a] > widest) { widest = (&hmx.x)[a] - (&hmn.x)[a]; headAxis = a; }
	XMFLOAT3 face(0, 0, 0); (&face.x)[headAxis] = 1.0f;
	// 当たる瞬間の姿勢で、この軸が下を向くか(モデル空間 = 矮人の足元が下)
	m_dwarf->UpdateAnimation("title_hammer", TITLE_CONTACT_TIME);
	XMMATRIX socket;
	if (!m_dwarf->GetBoneGlobal(BONE_R_SOCKET, socket)) return;
	const float down = XMVectorGetY(XMVector3TransformNormal(XMLoadFloat3(&face), HammerFromSocket(m_dwarfHammerRoll) * socket));
	if (down > 0.0f) (&face.x)[headAxis] = -1.0f;
	m_hammerFaceLocal = face;
	m_hammerFaceReady = true;
}

//--- タイトル: 正しい握りの朝向き IK(2026-12-05 二版)。動画は鎚の軌道は正しく、拳が裏返っていた(反手)。
//    ① 動画のままの插座(= 鎚の位置と向き)を覚える。鎚はこれで描く(DwarfToolWorld)= 当たる点・打つ面は動画のまま
//    ② 目標の手の向きを鎚から決める: 拳の「小指 → 人差し指」= 柄の「握る点 → 頭」、拳の「手首 → 中指の付け根」= 打つ面の向き。
//       今の手からその向きへの回転を、握る点を中心に掛ける = 拳は柄の上のまま裏返る → 手首の行き先も決まる
//    ③ 二骨 IK で手首をそこへ運ぶ。肘の向き(ポール)は円の上を探し、手首に残る回転(曲げ+ねじれ)が一番小さく、
//       動画の肘から離れすぎない所を選ぶ = ねじれをできるだけ上腕の回し(肩)で吸収する
//    ④ 残ったねじれ(前腕の軸の周り)を前腕と手首に分け(m_dwarfGripTwistShare)、最後に手を目標の向きへ合わせる
void SceneForge::TurnTitleGrip()
{
	m_titleGripValid = false;
	Model* hammer = GetObj<Model>("MdlHammer");
	if (!hammer || !m_hammerFaceReady || m_dwarfGripBlend < NO_BLEND) { m_gripHavePrev = false; return; }
	XMMATRIX socket, arm, fore, hand, index, middle, pinky;
	if (!m_dwarf->GetBoneGlobal(BONE_R_SOCKET, socket) || !m_dwarf->GetBoneGlobal(BONE_R_ARM, arm)
		|| !m_dwarf->GetBoneGlobal(BONE_R_FORE, fore) || !m_dwarf->GetBoneGlobal(BONE_R_HAND, hand)
		|| !m_dwarf->GetBoneGlobal(BONE_R_INDEX, index) || !m_dwarf->GetBoneGlobal(BONE_R_MIDDLE, middle)
		|| !m_dwarf->GetBoneGlobal(BONE_R_PINKY, pinky)) return;

	// ② 鎚の向き(モデル空間)と、今の拳の向き → 目標の手の回転
	const XMMATRIX tool = HammerFromSocket(m_dwarfHammerRoll) * socket;
	const XMVECTOR toHead = XMVector3TransformNormal(XMLoadFloat3(&m_hammerHeadLocal) - XMLoadFloat3(&m_hammerGripEndLocal), tool);
	const XMVECTOR face = XMVector3TransformNormal(XMLoadFloat3(&m_hammerFaceLocal), tool);
	const XMVECTOR grip = Pos(socket);
	XMMATRIX fistNow, fistGoal;
	if (!OrthoBasis(Pos(index) - Pos(pinky), Pos(middle) - Pos(hand), fistNow) || !OrthoBasis(toHead, face, fistGoal)) return;
	const XMMATRIX turn = XMMatrixTranspose(fistNow) * fistGoal;	// 今の拳の基底 → 目標の基底(行ベクトル: v × turn)
	const XMVECTOR turnQ = XMQuaternionSlerp(XMQuaternionIdentity(), XMQuaternionRotationMatrix(turn), m_dwarfGripBlend);
	const XMMATRIX turnM = XMMatrixRotationQuaternion(turnQ);
	const XMVECTOR handGoal = XMQuaternionMultiply(RotationOf(hand), turnQ);	// 目標の手の回転
	const XMVECTOR wristGoal = grip + XMVector3TransformNormal(Pos(hand) - grip, turnM);	// 握る点を中心に回した手首

	// ③ 二骨 IK の肘の円(ReachRightWrist と同じ式)
	const XMVECTOR shoulder = Pos(arm), elbow = Pos(fore), wrist = Pos(hand);
	const float upper = XMVectorGetX(XMVector3Length(elbow - shoulder));
	const float lower = XMVectorGetX(XMVector3Length(wrist - elbow));
	XMVECTOR direction = wristGoal - shoulder;
	const float reach = XMVectorGetX(XMVector3Length(direction));
	if (reach < MIN_LENGTH || upper < MIN_LENGTH || lower < MIN_LENGTH) return;
	direction /= reach;
	const float d = std::clamp(reach, fabsf(upper - lower) + MIN_LENGTH, upper + lower - MIN_LENGTH);
	const float along = (upper * upper - lower * lower + d * d) / (2 * d);
	const float radius = sqrtf(fmaxf(0, upper * upper - along * along));
	const XMVECTOR plane = elbow - shoulder - direction * XMVector3Dot(elbow - shoulder, direction);
	if (XMVectorGetX(XMVector3LengthSq(plane)) < MIN_LENGTH * MIN_LENGTH) return;
	const XMVECTOR pole0 = XMVector3Normalize(plane);			// 動画の肘の向き(角 0)
	const XMVECTOR pole1 = XMVector3Cross(direction, pole0);	// 円のもう一本の軸
	const XMVECTOR handNow = RotationOf(hand);
	auto bendAt = [&](float angle) { return direction * along + (pole0 * cosf(angle) + pole1 * sinf(angle)) * radius; };	// 肩 → 肘
	auto armTurns = [&](float angle, XMMATRIX& first, XMMATRIX& second)
	{
		const XMVECTOR bend = bendAt(angle);
		first = RotationFromTo(elbow - shoulder, bend);
		second = RotationFromTo(XMVector3TransformNormal(wrist - elbow, first), direction * d - bend);
	};
	float bestAngle = 0.0f, bestCost = FLT_MAX;
	for (int i = 0; i < POLE_STEPS; ++i)
	{
		const float angle = -POLE_RANGE + 2.0f * POLE_RANGE * i / (POLE_STEPS - 1);
		XMMATRIX first, second;
		armTurns(angle, first, second);
		// 腕に付いて回った手 → 目標の手 の残り = 手首(と前腕のねじれ)がやる回転
		const XMVECTOR carried = XMQuaternionMultiply(handNow, XMQuaternionRotationMatrix(first * second));
		const XMVECTOR rest = XMQuaternionMultiply(XMQuaternionInverse(carried), handGoal);
		// 手首の曲げが無理な角を超えたら重く数える(ねじれは前腕と手首で分けて持つので、そのまま)
		XMVECTOR swing;
		TwistAbout(rest, XMVector3Normalize(direction * d - bendAt(angle)), &swing);
		const float over = fmaxf(0.0f, AngleOf(swing) - WRIST_BEND_MAX);
		float cost = AngleOf(rest) + WRIST_OVER_COST * over + m_dwarfGripPoleWeight * fabsf(angle);
		if (m_gripHavePrev) cost += POLE_CONTINUITY * fabsf(WrapAngle(angle - m_gripPrevPole));
		// 肘を下げたい(2026-12-05 F5: 前腕と手首が上へ引っ張られて見えた)。肘の高さ = 円の中心からの上下(−1 一番下 … +1 一番上)
		const float elbowHeight = XMVectorGetY(pole0 * cosf(angle) + pole1 * sinf(angle));
		cost += m_dwarfGripElbowDown * elbowHeight;
		if (cost < bestCost) { bestCost = cost; bestAngle = angle; }
	}
	// 選んだ肘へ滑らかに寄せる(動画の時間で測る。一周して時間が戻ったら最初から)
	const float dt = m_autoTimer - m_gripPrevTime;
	float pole = bestAngle;
	if (m_gripHavePrev && dt >= 0.0f)
		pole = m_gripPrevPole + WrapAngle(bestAngle - m_gripPrevPole) * (1.0f - expf(-dt / POLE_SMOOTH_TIME));
	XMMATRIX first, second;
	armTurns(pole, first, second);
	const XMVECTOR bend = bendAt(pole);
	m_dwarf->RotateBoneGlobal(BONE_R_ARM, first, shoulder);
	m_dwarf->RefreshPose();
	m_dwarf->RotateBoneGlobal(BONE_R_FORE, second, shoulder + bend);
	m_dwarf->RefreshPose();

	// ④ 残りを「前腕の軸の周りのねじれ」と「それ以外(手首の曲げ)」に分ける(スイング・ツイスト分解)
	m_dwarf->GetBoneGlobal(BONE_R_HAND, hand);
	const XMVECTOR foreAxis = XMVector3Normalize(direction * d - bend);	// 肘 → 手首
	const XMVECTOR rest = XMQuaternionMultiply(XMQuaternionInverse(RotationOf(hand)), handGoal);
	float twist = TwistAbout(rest, foreAxis);	// 軸の周りの角(rad, −π..π)
	// ±180° をまたぐと −π..π の値は反対側へ飛ぶ(+179° → −179°)= 前腕が逆へ半回転して跳ねる。前のフレームに一番近い同じ回転を選ぶ
	if (m_gripHavePrev) twist = m_gripPrevTwist + WrapAngle(twist - m_gripPrevTwist);
	m_dwarf->RotateBoneGlobal(BONE_R_FORE, XMMatrixRotationAxis(foreAxis, twist * m_dwarfGripTwistShare), shoulder + bend);
	m_dwarf->RefreshPose();
	m_dwarf->GetBoneGlobal(BONE_R_HAND, hand);
	const XMVECTOR wristTurn = XMQuaternionMultiply(XMQuaternionInverse(RotationOf(hand)), handGoal);
	m_dwarf->RotateBoneGlobal(BONE_R_HAND, XMMatrixRotationQuaternion(wristTurn), Pos(hand));
	m_dwarf->RefreshPose();

	if (m_showGripDebug)	// データを見る用: 時間, 肘(°), 前腕のねじれ(°), 手首の残り(°), 一番良かった肘(°)
	{
		FILE* fp = nullptr;
		fopen_s(&fp, GRIP_LOG_PATH, (!m_gripHavePrev || dt < 0.0f) ? "w" : "a");
		if (fp)
		{
			if (!m_gripHavePrev || dt < 0.0f) fprintf(fp, "time,pole,forearmTwist,wrist,bestPole\n");
			fprintf(fp, "%.4f,%.1f,%.1f,%.1f,%.1f\n", m_autoTimer, XMConvertToDegrees(pole),
				XMConvertToDegrees(twist * m_dwarfGripTwistShare), XMConvertToDegrees(AngleOf(wristTurn)), XMConvertToDegrees(bestAngle));
			fclose(fp);
		}
	}
	m_gripHavePrev = (dt >= 0.0f || !m_gripHavePrev);
	m_gripPrevPole = pole;
	m_gripPrevTwist = twist;
	m_gripPrevTime = m_autoTimer;
	m_gripDbgPole = pole;
	m_gripDbgReach = reach / (upper + lower);	// 1 以上 = 腕を伸ばし切っても届かない
	m_gripDbgTwist = twist * m_dwarfGripTwistShare;
	m_gripDbgBend = AngleOf(wristTurn);
	XMStoreFloat4x4(&m_titleGripSocket, socket);
	m_titleGripValid = true;
}

//--- F4「矮人の握り」: 握る点から 白 = 柄(頭の方)、黄 = 打つ面の向き。拳の 赤 = 小指 → 人差し指、青 = 手首 → 中指の付け根。
//    正しい握り = 赤が白と、青が黄と同じ向き。物の中でも見える(透視)
void SceneForge::DrawGripDebug()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	XMMATRIX socket, hand, index, middle, pinky;
	if (!cam || !m_dwarf || m_state != GAME_TITLE || !m_titleGripValid
		|| !m_dwarf->GetBoneGlobal(BONE_R_HAND, hand) || !m_dwarf->GetBoneGlobal(BONE_R_INDEX, index)
		|| !m_dwarf->GetBoneGlobal(BONE_R_MIDDLE, middle) || !m_dwarf->GetBoneGlobal(BONE_R_PINKY, pinky)) return;
	socket = XMLoadFloat4x4(&m_titleGripSocket);
	const XMMATRIX body = DwarfWorld();
	const XMMATRIX tool = HammerFromSocket(m_dwarfHammerRoll) * socket;
	auto arrow = [&](FXMVECTOR fromModel, FXMVECTOR dirModel, const XMFLOAT4& col)
	{
		const XMVECTOR from = XMVector3TransformCoord(fromModel, body);
		const XMVECTOR dir = XMVector3Normalize(XMVector3TransformNormal(dirModel, body));
		XMFLOAT3 a, b; XMStoreFloat3(&a, from); XMStoreFloat3(&b, from + dir * GRIP_DEBUG_LEN);
		Geometory::SetColor(col);
		Geometory::AddLine(a, b);
	};
	XMFLOAT4X4 id; XMStoreFloat4x4(&id, XMMatrixIdentity());
	Geometory::SetWorld(id);
	Geometory::SetView(cam->GetView());
	Geometory::SetProjection(cam->GetProj());
	const XMVECTOR grip = Pos(socket);
	arrow(grip, XMVector3TransformNormal(XMLoadFloat3(&m_hammerHeadLocal) - XMLoadFloat3(&m_hammerGripEndLocal), tool), XMFLOAT4(1, 1, 1, 1));
	arrow(grip, XMVector3TransformNormal(XMLoadFloat3(&m_hammerFaceLocal), tool), XMFLOAT4(1.0f, 0.9f, 0.2f, 1.0f));
	arrow(Pos(pinky), Pos(index) - Pos(pinky), XMFLOAT4(1.0f, 0.2f, 0.2f, 1.0f));
	arrow(Pos(hand), Pos(middle) - Pos(hand), XMFLOAT4(0.3f, 0.5f, 1.0f, 1.0f));
	SetDepthTest(DEPTH_DISABLE);
	Geometory::DrawLines();
	SetDepthTest(DEPTH_ENABLE_WRITE_TEST);
}

bool SceneForge::DwarfToolWorld(XMMATRIX& world)
{
	Model* actor = DwarfFirstPerson() ? m_fpArms : m_dwarf;
	XMMATRIX socket;
	if (!actor) return false;
	if (actor == m_dwarf && m_state == GAME_TITLE && m_titleGripValid) socket = XMLoadFloat4x4(&m_titleGripSocket);	// 握り直す前の插座 = 動画の鎚
	else if (!actor->GetBoneGlobal(BONE_R_SOCKET, socket)) return false;
	// 柄はメッシュの Z 軸 = 握る点へ寄せた後、柄の軸の周りに回すと頭の打つ面の向きだけが変わる(手の中の位置は同じ)
	world = HammerFromSocket(m_dwarfHammerRoll) * socket * DwarfWorld();
	return true;
}

void SceneForge::UpdateDwarf(float tick)
{
	m_dwarfTime += tick;
	m_fpReach = 0.0f;
	if (m_state == GAME_RESULT && m_dwarf)
	{
		m_dwarf->UpdateAnimation(DWARF_VICTORY_CLIP, m_dwarfTime, true);
		XMVECTOR eye, look;
		ResultFarShot(eye, look);
		DwarfLookAtCamera(eye);
		return;
	}
	if (OpeningActive() && m_dwarf)
	{
		// 開場: 歩く動作(回転だけ借りる = 矮人の体格のまま。腰の前進は道の上の位置が受け持つ)。鎚は手の插座にそのまま付く
		const bool ROTATION_ONLY = true;
		m_dwarf->UpdateAnimation(DWARF_WALK_CLIP, m_openClip, ROTATION_ONLY);
		m_titleGripValid = false;	// 金床の握り直し(TurnTitleGrip)は使わない
		return;
	}
	if (m_state == GAME_TITLE && m_dwarf)
	{
		if (!m_hammerFaceReady) FindTitleHammerFace();	// 一度だけ(当たる瞬間の姿勢を見る = 下で今の姿勢に戻す)
		m_dwarf->UpdateAnimation("title_hammer", m_autoTimer);
		FitTitleHammer();
		TurnTitleGrip();
		return;
	}
	if (!DwarfFirstPerson()) { m_fpRecoilTime = -1.0f; return; }
	if (m_charging)
		m_fpArms->UpdateAnimation("hammer_charge", m_charge * m_fpArms->GetAnimationDuration("hammer_charge"), false, false);
	else if (m_hammer.Swinging())
	{
		const float height = m_hammer.restLift + m_fpReleaseCharge * m_hammer.chargeRaise;
		const float swing = 1.0f - std::clamp(m_hammer.Lift() / fmaxf(height, MIN_LENGTH), 0.0f, 1.0f);
		m_fpReach = swing;
		m_fpArms->UpdateAnimation("hammer_strike", swing * m_fpArms->GetAnimationDuration("hammer_strike"), false, false,
			"hammer_charge", m_fpReleaseCharge * m_fpArms->GetAnimationDuration("hammer_charge"), swing);
	}
	else if (m_fpRecoilTime >= 0 && m_fpRecoilTime < m_fpArms->GetAnimationDuration("hammer_recoil"))
	{
		m_fpReach = 1.0f - m_fpRecoilTime / m_fpArms->GetAnimationDuration("hammer_recoil");
		m_fpArms->UpdateAnimation("hammer_recoil", m_fpRecoilTime, false, false);
		m_fpRecoilTime += tick;
	}
	else
		m_fpArms->UpdateAnimation("hammer_idle", m_dwarfTime);
}

bool SceneForge::DwarfFirstPerson() const
{
	return m_dwarfFpOn && m_fpArms && m_state == GAME_PLAY && m_station == Station::Anvil
		&& !HammerOnHip() && m_flipPhase == FlipPhase::None && !m_carrying && !SequencePlaying();
}

void SceneForge::DrawDwarf()
{
	const bool fp = DwarfFirstPerson();
	if (!fp && m_state != GAME_TITLE && m_state != GAME_RESULT) return;
	Model* actor = fp ? m_fpArms : m_dwarf;
	if (!actor) return;
	const XMMATRIX body = DwarfWorld();
	LitRender::DrawSkinned(actor, body, GetObj<CameraBase>("Camera"), PropMaterials::Find(DWARF_MATERIAL));
	// タイトルの火钳(2026-12-03 ユーザー: 左手に持たせない。左腿に下げて固定)。
	// 下げ方は遊ぶ時の腰の火钳(DrawCarry)と同じ = 口を下、扁平な面を体の外へ。左股関節の骨に付くので腰の上下には付いて来る
	if (m_state == GAME_TITLE && m_tongsGeomOk)
	{
		Model* tongs = GetObj<Model>("StPliers");
		Prop* pl = GetProp("StPliers");
		XMMATRIX lHip, rHip;
		if (!tongs || !pl || !actor->GetBoneGlobal("mixamorig:LeftUpLeg", lHip) || !actor->GetBoneGlobal("mixamorig:RightUpLeg", rHip)) return;
		const XMVECTOR lPos = XMVector3TransformCoord(Pos(lHip), body), rPos = XMVector3TransformCoord(Pos(rHip), body);
		const XMVECTOR leftDir = XMVector3Normalize(XMVectorSetY(lPos - rPos, 0.0f));	// 体の左(水平)
		const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
		const XMVECTOR fwd = XMVector3Cross(leftDir, up);	// 左手系: 左 × 上 = 前
		const float len = (&pl->aabbMax.x)[m_tongsLongAx] - (&pl->aabbMin.x)[m_tongsLongAx];
		const XMVECTOR hang = lPos + leftDir * m_dwarfTongsOff[0] + up * m_dwarfTongsOff[1] + fwd * m_dwarfTongsOff[2]
			- up * (len * 0.5f * pl->scale * m_tongsScale);	// 柄の中ほどが掛かる = 口はそこから半分の長さ下
		XMFLOAT3 grip, side;
		XMStoreFloat3(&grip, hang);
		XMStoreFloat3(&side, leftDir);
		DrawModelWorld(tongs, TongsWorld(XMFLOAT3(0.0f, -1.0f, 0.0f), side, grip), "StPliers");
	}
}
