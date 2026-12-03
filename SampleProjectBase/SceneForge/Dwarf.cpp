// Authored smith animations, camera-relative arms and hand sockets.
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "CameraBase.h"
#include "Model.h"
#include "LitRender.h"
#include "PropMaterials.h"
#include "Lerp.h"
#include <algorithm>
#include "imgui.h"

using namespace DirectX;

namespace
{
	const char* const DWARF_MODEL_PATH = "Assets/Model/Dwarf/anim_title_hammer.fbx";
	const char* const DWARF_VICTORY_PATH = "Assets/Model/Dwarf/anim_victory_idle.fbx";	// Mixamo "Victory Idle"(結算: 剣の展示の横でずっと)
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
	}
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
	const char* arm = "mixamorig:RightArm";
	const char* fore = "mixamorig:RightForeArm";
	const char* hand = "mixamorig:RightHand";
	XMMATRIX a,b,c;
	if (!m_dwarf->GetBoneGlobal(arm,a) || !m_dwarf->GetBoneGlobal(fore,b) || !m_dwarf->GetBoneGlobal(hand,c)) return;
	const XMVECTOR shoulder = Pos(a), elbow = Pos(b), wrist = Pos(c);
	XMVECTOR direction = wrist + XMVectorSet(0,dy * weight * weight * (3 - 2 * weight),0,0) - shoulder;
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

bool SceneForge::DwarfToolWorld(XMMATRIX& world)
{
	Model* actor = DwarfFirstPerson() ? m_fpArms : m_dwarf;
	XMMATRIX socket;
	if (!actor || !actor->GetBoneGlobal("RightHandSocket", socket)) return false;
	// Inverse baked mesh axes & unit scale, followed by the authored socket axes.
	// Grip Z = 6.248057 cm in the pretransformed SM_BS_Hammer_1 mesh.
	constexpr float GRIP_Z_CM = 6.248057f;
	constexpr float TOOL_SCALE = 1.65f / CM_PER_METRE;
	const XMMATRIX axes(-g_XMIdentityR2, -g_XMIdentityR1, g_XMIdentityR0, g_XMIdentityR3); // mesh X → -Z, Y → -Y, Z → X
	// 柄はメッシュの Z 軸 = 握る点へ寄せた後、柄の軸の周りに回すと頭の打つ面の向きだけが変わる(手の中の位置は同じ)
	world = XMMatrixTranslation(0,0,-GRIP_Z_CM) * XMMatrixRotationZ(m_dwarfHammerRoll) * axes * XMMatrixScaling(TOOL_SCALE, TOOL_SCALE, TOOL_SCALE)
		* socket * DwarfWorld();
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
	if (m_state == GAME_TITLE && m_dwarf)
	{
		m_dwarf->UpdateAnimation("title_hammer", m_autoTimer);
		FitTitleHammer();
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
