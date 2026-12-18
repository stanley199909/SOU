// Part of SceneForge: 起動の流れ(2026-12-18 ユーザー案)。起動 → 工房のロゴ → 注意 → 暗転の中で鶏が鳴く → 夜明けの家の外が明ける →
// 矮人が歩いて裏口から家へ入る → 暗転 → タイトル(家の中で鉄を打つ矮人)。起動の1回だけ。
// This file carries a UTF-8 BOM so the Japanese comments compile correctly under MSVC.
//
// ・データ: 鏡頭は表 m_openShots(カメラの始め/終わり・見る所・長さ)、道は m_openStart / m_openDoorFront / m_openInside。
//   どちらも「裏口の扉」からの相対(DoorFrame)= 家や扉を動かしても付いて来る。F5「開場」で調整し forge_tuning.txt に保存。
// ・歩く速さ: 歩く動作(Mixamo "Walking")の足の前後の振れ幅から求める(MeasureWalkClip)= 足が地面の上を滑らない。
// ・足音: 動作の中で足が一番前に出た瞬間(= 踵が着く)に鳴らす。家の中 = 木 / 外 = 土。
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "CameraBase.h"
#include "Audio.h"
#include "Model.h"
#include "Lerp.h"
#include "InputActions.h"
#include "ReflectionProbe.h"
#include "CottageDoor.h"
#include "DebugUI.h"
#include "imgui.h"
#include <algorithm>
#include <cfloat>

using namespace DirectX;

namespace
{
	const float MIN_LENGTH  = 1e-4f;	// 向きが決まらない長さ(m)
	const float MIN_SECONDS = 1e-4f;	// 0 秒で割らない
	const char* const BONE_FOOT_L = "mixamorig:LeftFoot";
	const char* const BONE_FOOT_R = "mixamorig:RightFoot";
	const int   WALK_SAMPLES = 60;		// 歩く動作を測る刻みの数(1 周)
	// 歩行周期のうち足が地面に着いている割合(立脚期 stance phase ≈ 60%。歩行の生体力学の一般的な値)。
	//   立脚期の間、足は体に対して「振れ幅」だけ後ろへ動く = 体はその間に振れ幅だけ前へ進む → 速さ = 振れ幅 / (割合 × 周期)
	const float GAIT_STANCE_SHARE = 0.6f;

	float WrapAngle(float a) { return atan2f(sinf(a), cosf(a)); }	// −π..π へ
}

//--- 閉じた扉の中心と、外への水平の向き。扉のモデルの箱から求める(配置を変えても追従)。
//    外 = 扉の板の薄い方の軸(壁の法線)のうち、家の中心から離れる向き。PlanDoorRoute と共用
bool SceneForge::DoorFrame(XMVECTOR& center, XMVECTOR& out)
{
	Model* door = GetObj<Model>(CottageDoor::DOOR_KEY);
	Prop*  house = GetProp(CottageDoor::HOUSE_KEY);
	XMFLOAT3 hmn, hmx;
	if (!door || !house || !PropWorldBox(*house, hmn, hmx)) return false;
	XMFLOAT3 lmn, lmx;
	door->GetLocalAABB(lmn, lmx);
	const XMMATRIX closed = CottageDoor::HingeMatrix(m_doorHinge, 0.0f) * PropWorld(*house);
	center = XMVector3TransformCoord(XMVectorSet((lmn.x + lmx.x) * 0.5f, (lmn.y + lmx.y) * 0.5f, (lmn.z + lmx.z) * 0.5f, 1.0f), closed);
	const bool thinX = (lmx.x - lmn.x) < (lmx.z - lmn.z);	// 扉の板は壁の法線の向きに薄い
	out = XMVector3TransformNormal(thinX ? XMVectorSet(1, 0, 0, 0) : XMVectorSet(0, 0, 1, 0), closed);
	out = XMVector3Normalize(XMVectorSetY(out, 0.0f));
	const XMVECTOR houseC = XMVectorSet((hmn.x + hmx.x) * 0.5f, 0.0f, (hmn.z + hmx.z) * 0.5f, 0.0f);
	if (XMVectorGetX(XMVector3Dot(out, XMVectorSubtract(XMVectorSetY(center, 0.0f), houseC))) < 0.0f) out = XMVectorNegate(out);	// 家の中心から離れる向き = 外
	return true;
}

//--- 扉の板の幅(m, ワールド)。扉は外へ開く(CottageDoor::SWING_INTO_ROOM = false)= 外の地面のこの半径を板が掃く
float SceneForge::DoorWidth()
{
	Model* door = GetObj<Model>(CottageDoor::DOOR_KEY);
	Prop*  house = GetProp(CottageDoor::HOUSE_KEY);
	if (!door || !house) return 0.0f;
	XMFLOAT3 lmn, lmx;
	door->GetLocalAABB(lmn, lmx);
	const bool thinX = (lmx.x - lmn.x) < (lmx.z - lmn.z);	// 薄い軸 = 壁の法線 → 幅はもう一方の水平軸
	const XMVECTOR a = XMVectorSet(lmn.x, 0.0f, lmn.z, 1.0f);
	const XMVECTOR b = thinX ? XMVectorSet(lmn.x, 0.0f, lmx.z, 1.0f) : XMVectorSet(lmx.x, 0.0f, lmn.z, 1.0f);
	const XMMATRIX w = PropWorld(*house);
	return XMVectorGetX(XMVector3Length(XMVector3TransformCoord(b, w) - XMVector3TransformCoord(a, w)));
}

//--- 扉の前の曲がり角(扉から外へ m)。外へ開く板が掃く範囲(板の幅 + 隙間)より外 = 斜めに来る道が開いた板と交わらない
float SceneForge::OpeningDoorFront()
{
	return fmaxf(m_openDoorFront, DoorWidth() + OPEN_DOOR_SWING_CLEAR);
}

//--- 開場の座標: 原点 = 扉の中心の真下の外の地面、横 = 外から扉を見て右、外 = 扉から家の外へ
bool SceneForge::OpeningFrame(XMVECTOR& origin, XMVECTOR& side, XMVECTOR& out)
{
	XMVECTOR c;
	if (!DoorFrame(c, out)) return false;
	const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
	side = XMVector3Normalize(XMVector3Cross(up, -out));	// 左手系: 右 = 上 × 前(前 = 扉を見る向き = −外)
	const float x = XMVectorGetX(c), z = XMVectorGetZ(c);
	origin = XMVectorSet(x, GroundUnder(x, z), z, 1.0f);
	return true;
}

//--- 矮人の道: 歩き出す点 → 扉の前 → 家の中(水平。高さは毎フレーム地面へ合わせる)
int SceneForge::OpeningPath(XMVECTOR pts[3])
{
	XMVECTOR o, side, out;
	if (!OpeningFrame(o, side, out)) return 0;
	pts[0] = o + out * m_openStart[0] + side * m_openStart[1];
	pts[1] = o + out * OpeningDoorFront();
	pts[2] = o - out * m_openInside;
	return 3;
}

//--- 歩く動作を測る(一度だけ)。回転だけを動作から借りる(bindTranslation)= 矮人の体格のままの足の動き。
//    ① 速さ: 左足の前後(モデルの Z)の振れ幅 ÷ (立脚期の割合 × 周期)。
//    ② 足音の時刻: 各々の足が一番前に出た瞬間(= 踵が地面に着く)。このモデルは −Z が正面 = Z が一番小さい時。
void SceneForge::MeasureWalkClip()
{
	m_walkClipSpeed = 0.0f;
	m_walkPlant[0] = m_walkPlant[1] = -1.0f;
	if (!m_dwarf) return;
	const float dur = m_dwarf->GetAnimationDuration(DWARF_WALK_CLIP);
	if (dur <= MIN_SECONDS) return;
	const char* const FEET[2] = { BONE_FOOT_L, BONE_FOOT_R };
	float minZ[2] = { FLT_MAX, FLT_MAX }, maxZ[2] = { -FLT_MAX, -FLT_MAX };
	const bool ROTATION_ONLY = true;
	for (int i = 0; i < WALK_SAMPLES; ++i)
	{
		const float t = dur * (float)i / (float)WALK_SAMPLES;
		m_dwarf->UpdateAnimation(DWARF_WALK_CLIP, t, ROTATION_ONLY);
		for (int k = 0; k < 2; ++k)
		{
			XMMATRIX foot;
			if (!m_dwarf->GetBoneGlobal(FEET[k], foot)) return;
			const float z = XMVectorGetZ(foot.r[3]);
			if (z < minZ[k]) { minZ[k] = z; m_walkPlant[k] = t; }
			maxZ[k] = fmaxf(maxZ[k], z);
		}
	}
	const float swing = maxZ[0] - minZ[0];
	m_walkClipSpeed = swing / (GAIT_STANCE_SHARE * dur);
}

float SceneForge::OpeningWalkSpeed() const
{
	const float measured = m_walkClipSpeed * DwarfScale();	// モデル空間 → m
	return ((measured > MIN_LENGTH) ? measured : OPEN_FALLBACK_SPEED) * m_openSpeedScale;
}

//--- 真っ黒の瞬間(BeginIntro の黒幕): 開場を始める
void SceneForge::BeginOpening()
{
	m_introPhase  = IntroPhase::Opening;
	m_openTime    = 0.0f;
	m_openWalked  = 0.0f;
	m_openClip    = 0.0f;
	m_openEnding  = false;
	m_openCrowed  = false;
	m_openStepAlt = false;
	m_titleShotBlack = 1.0f;	// 自前の黒(ScreenFade はこの後すぐ明ける。その下でこちらが黒を保つ)
	m_door.Reset();				// 扉は閉じた所から(矮人が近づくと開く)
	m_sun.running = false;		// 夜明けで止める(終わったら設定の時刻へ戻す: EndOpening)
	m_sun.time01  = m_openSunTime;
	XMVECTOR pts[3];
	if (OpeningPath(pts) == 3)
	{
		const XMVECTOR d = pts[1] - pts[0];
		m_openYaw = atan2f(XMVectorGetX(d), XMVectorGetZ(d));	// 最初の道の向き
	}
}

void SceneForge::UpdateOpening(float tick)
{
	m_openTime += tick;
	// 黒: 最初の m_openBlackSec 秒は真っ黒、その後 m_openFadeInSec 秒で明ける
	const float sinceLight = m_openTime - m_openBlackSec;
	m_titleShotBlack = (sinceLight <= 0.0f) ? 1.0f : 1.0f - std::clamp(sinceLight / fmaxf(m_openFadeInSec, MIN_SECONDS), 0.0f, 1.0f);
	if (!m_openCrowed && m_openTime >= m_openCrowAt)
	{
		m_openCrowed = true;
		Audio::Play(Audio::SE_OPENING_ROOSTER, OPEN_ROOSTER_VOLUME);	// 黒の中で鳴く(画面の外の音 = 2D)
	}
	// スキップ(決定 / 戻る)。最初の黒幕が明け切るまでは ScreenFade が次の転場を受け付けない = 明けてから
	if (!m_fade.IsBusy() && (InputActions::Pressed(Action::Confirm) || InputActions::Pressed(Action::Back))) EndOpening();

	XMVECTOR pts[3];
	if (OpeningPath(pts) != 3) { EndOpening(); return; }	// 家/扉が無い配置: 開場は飛ばす
	if (sinceLight < 0.0f) return;	// 黒の間は歩き出さない(明けると同時に歩き出す)

	const float speed = OpeningWalkSpeed();
	const float len0 = XMVectorGetX(XMVector3Length(pts[1] - pts[0]));
	const float len1 = XMVectorGetX(XMVector3Length(pts[2] - pts[1]));
	const float total = len0 + len1;
	const float before = m_openWalked;
	m_openWalked = fminf(m_openWalked + speed * tick, total);
	const bool moving = m_openWalked > before;
	if (moving)
	{
		const float dur = m_dwarf ? m_dwarf->GetAnimationDuration(DWARF_WALK_CLIP) : 0.0f;
		const float prevClip = m_openClip;
		m_openClip += tick * m_openSpeedScale;	// 速さを変えたら足の運びも同じ倍率(滑らない)
		// 足音: 動作の時刻が足の着く時刻を越えた(1 周の境目を越えても数える)
		if (dur > MIN_SECONDS)
			for (int k = 0; k < 2; ++k)
			{
				if (m_walkPlant[k] < 0.0f) continue;
				if (floorf((m_openClip - m_walkPlant[k]) / dur) <= floorf((prevClip - m_walkPlant[k]) / dur)) continue;
				XMFLOAT3 rmn, rmx, feet;
				XMStoreFloat3(&feet, OpeningDwarfWorld().r[3]);
				const bool indoors = ReflectionProbe::RoomBox(rmn, rmx) && feet.x > rmn.x && feet.x < rmx.x && feet.z > rmn.z && feet.z < rmx.z;
				const Audio::SoundId id = indoors ? (m_openStepAlt ? Audio::SE_STEP_WOOD_2 : Audio::SE_STEP_WOOD_1)
				                                  : (m_openStepAlt ? Audio::SE_STEP_DIRT_2 : Audio::SE_STEP_DIRT_1);
				m_openStepAlt = !m_openStepAlt;
				Audio::PlayAt(id, feet, STEP_VOLUME, frand(1.0f - STEP_PITCH_JITTER, 1.0f + STEP_PITCH_JITTER));
			}
	}
	// 体の向き: 今の区間の向きへ指数で寄せる(曲がり角で急に回らない)
	const XMVECTOR seg = (m_openWalked < len0) ? pts[1] - pts[0] : pts[2] - pts[1];
	const float targetYaw = atan2f(XMVectorGetX(seg), XMVectorGetZ(seg));
	m_openYaw += Lerp::Damp(0.0f, WrapAngle(targetYaw - m_openYaw), OPEN_TURN_RATE, tick);
	// 扉: 扉の前(= 板が掃く範囲の外の曲がり角)に着く少し前に開け始める = 板の範囲へ入る時にはもう開き切っている
	//   (2026-12-18 F5: 扉は外へ開くので、範囲の中で開け始めると、開いて来る板に矮人が重なった)
	const float toFront = len0 - m_openWalked;
	if (!m_door.IsOpen() && toFront <= speed * m_door.swingTime * OPEN_DOOR_LEAD) ToggleDoor();
	// 終わり: 残りの道を歩き切る時間 = 暗転の時間 になったら暗転を始める(矮人は暗くなりながら奥へ歩いて行く)
	if (total - m_openWalked <= speed * m_openEndFadeSec) EndOpening();
}

//--- 暗転してタイトルへ。真っ黒の瞬間に太陽を設定の時刻へ戻し、タイトルの舞台(金床で打つ矮人)を作り直して BGM を鳴らす。
//    タイトルの最初の鏡頭は自分で黒から明ける(UpdateTitleShot)= 矮人が家へ入った → 中で鉄を打っている、と繋がる。
void SceneForge::EndOpening()
{
	if (m_openEnding || m_fade.IsBusy()) return;	// 2回目は無視 / 前の転場が終わってから(次のフレームでまた呼ばれる)
	m_openEnding = true;
	m_fade.Transition([this]
	{
		ApplyTimeOfDay();
		ResetTitleStage();	// 段階 = None(タイトル)。鏡頭 1 の最初から
		Audio::PlayLoop(Audio::BGM_TITLE, TITLE_BGM_VOLUME);
	}, m_openEndFadeSec);
}

//====================================================================
//  起動の札(2026-12-18 ユーザー): 工房のロゴ → 注意 → 開場。商業ゲームの起動の流れ(発売元/開発元のロゴ → 注意 → 映像)を一人の作品の形で。
//  札は黒の上に 淡入 → 止まる → 淡出 → 少し黒。決定/戻るでその札を淡出へ飛ばす(2回目の起動の人・試遊の人が待たない)。
//====================================================================
void SceneForge::BeginSplash()
{
	m_introPhase = IntroPhase::Splash;
	m_splashCard = 0;
	m_splashTime = 0.0f;
	m_splashNameShown = false;
	m_titleShotBlack = 1.0f;	// 場面は真っ黒(札だけが見える)
}

float SceneForge::SplashHoldSec(int card) const
{
	return (card == (int)SplashCard::Notice) ? SPLASH_NOTICE_HOLD_SEC : SPLASH_LOGO_HOLD_SEC;
}

float SceneForge::SplashAlpha() const
{
	const float hold = SplashHoldSec(m_splashCard);
	const float fade = fmaxf(SPLASH_FADE_SEC, MIN_SECONDS);
	const float t = m_splashTime;
	if (t < fade)        return t / fade;	// 淡入
	if (t < fade + hold) return 1.0f;
	return std::clamp(1.0f - (t - fade - hold) / fade, 0.0f, 1.0f);	// 淡出 → 0 のまま(札の間の黒)
}

float SceneForge::SplashNameAt() const
{
	return SPLASH_FADE_SEC + SPLASH_NAME_DELAY_SEC;
}

//--- 名前の濃さ: 出た瞬間から短く淡入し、その後は札と一緒(淡出も一緒)
float SceneForge::SplashNameAlpha() const
{
	if (!m_splashNameShown) return 0.0f;
	const float in = std::clamp((m_splashTime - SplashNameAt()) / fmaxf(SPLASH_NAME_FADE_SEC, MIN_SECONDS), 0.0f, 1.0f);
	return fminf(in, SplashAlpha());
}

void SceneForge::UpdateSplash(float tick)
{
	m_titleShotBlack = 1.0f;
	m_splashTime += tick;
	const float hold = SplashHoldSec(m_splashCard);
	const float outStart = SPLASH_FADE_SEC + hold;
	// 飛ばす: まだ淡出の前なら、淡出の途中の同じ濃さの所へ(今の濃さから続けて消える = パッと消えない)
	if (InputActions::Pressed(Action::Confirm) || InputActions::Pressed(Action::Back))
	{
		if (m_splashTime < outStart) m_splashTime = outStart + (1.0f - SplashAlpha()) * SPLASH_FADE_SEC;
	}
	// ロゴの札: 倉鼠が出切って一拍 → 名前が金床の「カン」と一緒に出る(淡出の前だけ。飛ばした時は出さない)
	if (m_splashCard == (int)SplashCard::Studio && !m_splashNameShown
	 && m_splashTime >= SplashNameAt() && m_splashTime < outStart)
	{
		m_splashNameShown = true;
		Audio::Play(Audio::SE_ANVIL1, SPLASH_NAME_SE_VOLUME);
	}
	if (m_splashTime < SPLASH_FADE_SEC * 2.0f + hold + SPLASH_GAP_SEC) return;
	m_splashTime = 0.0f;
	m_splashNameShown = false;
	if (++m_splashCard < (int)SplashCard::Count) return;
	BeginOpening();	// 札が全部済んだ → 鶏が鳴く黒から開場へ
}

XMMATRIX SceneForge::OpeningDwarfWorld()
{
	XMVECTOR pts[3];
	XMVECTOR p = XMVectorZero();
	if (OpeningPath(pts) == 3)
	{
		const float len0 = XMVectorGetX(XMVector3Length(pts[1] - pts[0]));
		const float len1 = XMVectorGetX(XMVector3Length(pts[2] - pts[1]));
		p = (m_openWalked < len0)
			? XMVectorLerp(pts[0], pts[1], m_openWalked / fmaxf(len0, MIN_LENGTH))
			: XMVectorLerp(pts[1], pts[2], (m_openWalked - len0) / fmaxf(len1, MIN_LENGTH));
	}
	const float x = XMVectorGetX(p), z = XMVectorGetZ(p);
	const float s = DwarfScale();
	return XMMatrixScaling(s, s, s) * XMMatrixRotationY(m_openYaw + m_dwarfYaw) * XMMatrixTranslation(x, GroundUnder(x, z) - m_dwarfToeY * s, z);
}

//--- 今の鏡頭のカメラ。鏡頭の時計は明け始め(= 歩き出し)から数える。最後の鏡頭は終わりの位置で止まる
void SceneForge::OpeningCamera(XMFLOAT3& eye, XMFLOAT3& look)
{
	XMVECTOR o, side, out;
	if (!OpeningFrame(o, side, out)) return;
	const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
	float clock = fmaxf(m_openTime - m_openBlackSec, 0.0f);
	int i = 0;
	while (i < OPENING_SHOTS - 1 && clock >= m_openShots[i].sec) { clock -= m_openShots[i].sec; ++i; }
	const OpeningShot& s = m_openShots[i];
	const float t = std::clamp(clock / fmaxf(s.sec, MIN_SECONDS), 0.0f, 1.0f);
	auto place = [&](const float* a, const float* b) {
		return o + side * Lerp::Linear(a[0], b[0], t) + up * Lerp::Linear(a[1], b[1], t) + out * Lerp::Linear(a[2], b[2], t);
	};
	XMStoreFloat3(&eye, place(s.eye0, s.eye1));
	if (s.lookDwarf) XMStoreFloat3(&look, OpeningDwarfWorld().r[3] + up * m_walkEyeH);	// 矮人の目の高さ
	else             XMStoreFloat3(&look, place(s.look0, s.look1));
}
