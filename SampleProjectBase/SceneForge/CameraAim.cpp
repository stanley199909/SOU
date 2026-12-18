// Part of SceneForge, split out of the original single SceneForge.cpp.
// This file carries a UTF-8 BOM so the Japanese comments moved from the
// original source keep compiling correctly under MSVC (no C2601/C1075).
// All SceneForge members share the class declaration in SceneForge.h and the
// file-local helpers declared in SceneForge_Internal.h.
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "DirectX.h"
#include "MeshBuffer.h"
#include "Shader.h"
#include "Texture.h"
#include "CameraBase.h"
#include "LightBase.h"
#include "Model.h"
#include "Geometory.h"
#include "Input.h"
#include "InputActions.h"
#include "DebugUI.h"
#include "Defines.h"
#include "Audio.h"
#include "PostProcess.h"
#include "AimSystem.h"
#include "Lerp.h"
#include "PropParts.h"
#include "ReflectionProbe.h"	// 部屋の箱(家の中か)= 扉を通る道
#include <cstdlib>
#include <cmath>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <string>
#include "assimp/Importer.hpp"
#include "assimp/scene.h"
#include "assimp/postprocess.h"

using namespace DirectX;

//--- ゲーム用の固定カメラを毎フレーム適用(ドラッグで動かされても上書きして固定する)
// 非周期に見える有機ノイズ: 無理数比に近い3本の正弦を重ねる。単一sin(=固定周期=工整)を
// 避けつつ、乱数(白色ノイズ)のようにガクつかず滑らかに漂う。範囲おおよそ ±(合計の重み)。
namespace {
	// 3本の倍音(周波数比・振幅重み・位相ずらし)。マジックナンバー回避のため名前付き表に。
	struct NoiseHarmonic { float freq, weight, phase; };
	constexpr NoiseHarmonic kNoiseHarmonics[] = {
		{ 1.00f, 0.60f, 1.0f },	// 基音(一番ゆっくり・一番強い)
		{ 2.30f, 0.30f, 1.7f },	// 第2倍音
		{ 3.70f, 0.18f, 2.9f },	// 第3倍音(一番速い・一番弱い)
	};
	// 3軸を独立に揺らすための seed(値そのものに意味は無い。互いに十分離れていればよい)。
	constexpr float kNoiseSeedBreath[3] = { 11.0f, 27.0f, 43.0f };	// 呼吸用(X,Y,Z)
	constexpr float kNoiseSeedTremor[3] = {  5.0f, 15.0f, 31.0f };	// 微顫用(X,Y,Z)
}
float OrganicNoise(float t, float seed)	// 試し切りの呼吸の揺れも使う(SceneForge_Internal.h で宣言)
{
	float s = 0.0f;
	for (const NoiseHarmonic& h : kNoiseHarmonics)
		s += h.weight * sinf(t * h.freq + seed * h.phase);
	return s;
}

void SceneForge::ApplyCamera()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;

	cam->SetFovY(m_camFov);	// 狭画角=寄り=鉄匠目線の沈浸感

	// KCD2式の固定カメラ(2026-11 審査会): 歩く時と同じ目の高さから打撃点を見下ろす(StationView)。
	//   視線の先 = 打撃点 = 鎚が落ちる所 → 鎚がそのまま画面中心の照準になる。マウスでは視角を回さない
	//   (マウス縦は鉄を滑らせる。UpdateMouseLook)。生きている感じは下の呼吸/微顫だけで出す。
	XMFLOAT3 eye, lf; StationView(Station::Anvil, eye, lf);
	XMStoreFloat3(&m_camFwd, XMVector3Normalize(XMVectorSubtract(XMLoadFloat3(&lf), XMLoadFloat3(&eye))));	// 照準射線に使う

	// === 手持ち感の三層(すべて極小振幅) =================================
	// 第3層: 落錘の冲撃。m_shake(打撃で~0.9→0へ減衰)で「ガッ」と一発縦揺れして収まる。
	// pos と look を同じ量だけ縦に動かす→視線方向(m_camFwd=照準)は不変。framing だけ揺れる。
	float dy = ShakeOffsetY();

	// 第1層: 呼吸(常駐)。低頻ノイズで機位を三軸ともゆっくり漂わせる=「据えてるが生きてる」。
	float bt = m_time * m_camBreathSpeed;
	float ox = OrganicNoise(bt, kNoiseSeedBreath[0]) * m_camBreathAmp;
	float oy = OrganicNoise(bt, kNoiseSeedBreath[1]) * m_camBreathAmp;
	float oz = OrganicNoise(bt, kNoiseSeedBreath[2]) * m_camBreathAmp;

	// 第2層: 蓄力の微顫。高頻ノイズを charge^rate で効かせる=満蓄近くで手が最も震える(張力)。
	// m_camTremorRamp が大きいほど「満蓄直前まで殆ど震えず、最後に効く」= 立ち上がりが遅い。
	float cAmp = m_camTremorAmp * powf(m_charge, m_camTremorRamp);
	if (cAmp > 0.0f)
	{
		float ct = m_time * m_camTremorSpeed;
		ox += OrganicNoise(ct, kNoiseSeedTremor[0]) * cAmp;
		oy += OrganicNoise(ct, kNoiseSeedTremor[1]) * cAmp;
		oz += OrganicNoise(ct, kNoiseSeedTremor[2]) * cAmp;
	}

	// === 翻面の運鏡(火钳アニメの代替) ===================================
	// 通常の機位/注視点を、重みで2つの目標へ寄せる(重み0なら従来と完全に同じ画)。
	//   tongs: 注視点を左腰の火钳(HipPoint)へ、機位も m_tongsLean だけそちらへ(体を傾けて抜く)。
	//   grip : 注視点を刃(砧面アンカー)へ、機位を m_gripDolly だけ刃へ寄せる(夹む手元を覗き込む)。
	// 目標はプロップ/アンカーから毎フレーム取る=配置を動かしても運鏡が追従する。
	// ※照準の m_camFwd は上で保存済みの「通常の視線」のまま(翻面中は叩けないので影響なし)。
	if (m_camTongsW > 0.0f)
	{
		// 火钳は左腰に掛けてある(作業台ではない)。HipPoint は工位では金床カメラの「通常の機位と視線」
		// (StationView)から求める=運鏡で動いた後のカメラに引きずられない(Carry.cpp)。
		const XMFLOAT3 t = HipPoint();
		const float w = m_camTongsW, lean = m_tongsLean * m_camTongsW;
		lf  = XMFLOAT3(lf.x + (t.x - lf.x) * w,     lf.y + (t.y - lf.y) * w,     lf.z + (t.z - lf.z) * w);
		eye = XMFLOAT3(eye.x + (t.x - eye.x) * lean, eye.y + (t.y - eye.y) * lean, eye.z + (t.z - eye.z) * lean);
	}
	if (m_camGripW > 0.0f)
	{
		const XMFLOAT3& t = m_barAnchor;	// 刃が乗る砧面の点
		const float w = m_camGripW, dolly = m_gripDolly * m_camGripW;
		lf  = XMFLOAT3(lf.x + (t.x - lf.x) * w,      lf.y + (t.y - lf.y) * w,      lf.z + (t.z - lf.z) * w);
		eye = XMFLOAT3(eye.x + (t.x - eye.x) * dolly, eye.y + (t.y - eye.y) * dolly, eye.z + (t.z - eye.z) * dolly);
	}

	// 機位は全量、注視点は m_camLookNoise 倍(=視線は概ね工件に残しつつ少しだけ飄る)。冲撃dyは framing。
	const float LN = m_camLookNoise;
	// PERFECT の横揺れ: カメラの右方向へ(機位と注視点を同じだけ = framing だけ揺れる)
	{
		const float sx = ShakeOffsetX();
		const XMVECTOR right = XMVector3Normalize(XMVector3Cross(XMVectorSet(0, 1, 0, 0), XMLoadFloat3(&lf) - XMLoadFloat3(&eye)));
		XMFLOAT3 r; XMStoreFloat3(&r, right * sx);
		eye.x += r.x; eye.z += r.z; lf.x += r.x; lf.z += r.z;
	}
	cam->SetPos (XMFLOAT3(eye.x + ox, eye.y + oy + dy, eye.z + oz));
	cam->SetLook(XMFLOAT3(lf.x + ox * LN,   lf.y + oy * LN + dy,   lf.z + oz * LN));
	cam->SetUp  (XMFLOAT3(0.0f, 1.0f, 0.0f));
}

//--- 走動モードのマウス視角。UpdateMouseLook と同じ「毎フレーム中心へ戻す」相対方式だが、
//    左右(yaw)は玩家の向き(m_player)に、上下(pitch)は m_walkPitch に入れる(一人称の見回し)。
void SceneForge::UpdateWalkLook()
{
	float dx, dy;
	if (!ReadMouseDelta(dx, dy)) return;	// マウス(中心へ戻すのも ReadMouseDelta の中)
	float sx, sy; InputActions::LookDelta(sx, sy);	// + 右スティック = 見回す(手柄の約束事)
	dx += sx; dy += sy;

	// 左右: マウス右(dx>0)=右へ振り向く=yaw増加(前方が+xへ回る)
	m_player.SetYaw(m_player.GetYaw() + dx * m_walkSens);
	// 上下: マウス上(dy<0)=見上げる=pitch増加。真上/真下で反転しない様に夹住。
	m_walkPitch -= dy * m_walkSens;
	if (m_walkPitch >  m_walkPitchLim) m_walkPitch =  m_walkPitchLim;
	if (m_walkPitch < -m_walkPitchLim) m_walkPitch = -m_walkPitchLim;
}

//--- 足元の高さ: 家の中(反射プローブの部屋の箱の中)= 床 / 外 = 外の地面。2026-11-30: 足はいつも家の床の高さだった
//    = 外では草より約16cm浮き、試し切りで「急に背が伸びた」様に見えた。家が無ければ床。
float SceneForge::GroundUnder(float x, float z)
{
	XMFLOAT3 mn, mx;
	if (!ReflectionProbe::RoomBox(mn, mx)) return m_walkFloorY;
	const bool inside = (x >= mn.x && x <= mx.x && z >= mn.z && z <= mx.z);
	return inside ? m_walkFloorY : CutGroundY();
}

//--- 走動モードのカメラ = 玩家の目線に置く一人称カメラ。
//    位置 = 玩家座標 + 目線高。向き = 玩家yaw(左右) + m_walkPitch(上下)。
void SceneForge::ApplyWalkCamera()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;

	cam->SetFovY(m_camFov);	// 画角は工位と揃える(必要なら後で走動用に広げる)

	// 目線位置: 足元(m_player)の真上 m_walkEyeH
	XMFLOAT3 p = m_player.GetPosition();
	XMFLOAT3 eye = XMFLOAT3(p.x, p.y + m_walkEyeH, p.z);

	// yaw/pitch から前方ベクトル。yaw=0 で +Z を向く(Player::GetForward と同規約)。
	float cy = cosf(m_walkPitch);
	float yaw = m_player.GetYaw();
	XMFLOAT3 fwd = XMFLOAT3(sinf(yaw) * cy, sinf(m_walkPitch), cosf(yaw) * cy);
	m_camFwd = fwd;	// 照準射線に使う変数も更新(走動中は未使用だが整合させる)

	// 拍子表の再生中だけ、工位カメラと同じ手持ちの呼吸を乗せる(m_seqBreathW で滑らかに付き/消える)。
	// 普段の歩きには乗せない(マウスで視点を動かしている間に揺れると酔う)。
	float ox = 0.0f, oy = 0.0f, oz = 0.0f;
	if (m_seqBreathW > 0.0f)
	{
		const float bt = m_time * m_camBreathSpeed, amp = m_camBreathAmp * m_seqBreathW;
		ox = OrganicNoise(bt, kNoiseSeedBreath[0]) * amp;
		oy = OrganicNoise(bt, kNoiseSeedBreath[1]) * amp;
		oz = OrganicNoise(bt, kNoiseSeedBreath[2]) * amp;
	}
	const float LN = m_camLookNoise;
	cam->SetPos (XMFLOAT3(eye.x + ox, eye.y + oy, eye.z + oz));
	cam->SetLook(XMFLOAT3(eye.x + fwd.x + ox * LN, eye.y + fwd.y + oy * LN, eye.z + fwd.z + oz * LN));
	cam->SetUp  (XMFLOAT3(0.0f, 1.0f, 0.0f));
}

//====================================================================
//  走動 ⇔ 工位 の過渡(移動アニメ)
//====================================================================
namespace {
	// 前方ベクトル ⇔ (yaw, pitch)。yaw=0 で +Z(Player/ApplyWalkCamera と同規約)。
	void FwdToAngles(const XMFLOAT3& f, float& yaw, float& pitch)
	{
		yaw = atan2f(f.x, f.z);
		float y = f.y; if (y > 1.0f) y = 1.0f; if (y < -1.0f) y = -1.0f;
		pitch = asinf(y);
	}
	XMFLOAT3 AnglesToFwd(float yaw, float pitch)
	{
		float cp = cosf(pitch);
		return XMFLOAT3(sinf(yaw) * cp, sinf(pitch), cosf(yaw) * cp);
	}
	// 角度差を -π..π に畳む=最短方向へ回る(350°→10° を 340°逆回りさせない)。
	float WrapPi(float a)
	{
		while (a >  XM_PI) a -= XM_2PI;
		while (a < -XM_PI) a += XM_2PI;
		return a;
	}
}

//--- 過渡の到着先の視点。実際のカメラ関数を呼んで結果を読む=到着後の画と必ず一致する。
void SceneForge::TargetViewPose(XMFLOAT3& eye, XMFLOAT3& fwd)
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;
	if (m_modeTrans == ModeTrans::Enter)						// 工位の視点(金床は専用カメラ、他は工位カメラ)
	{
		if (m_station == Station::Anvil)        ApplyCamera();
		else if (m_station == Station::TestCut) ApplyTestCutCamera();
		else                                    ApplyWorkCamera();
	}
	else ApplyWalkCamera();	// 走動の視点(玩家は BeginExitStation で配置済み)
	eye = cam->GetPos();
	XMFLOAT3 lk = cam->GetLook();
	XMStoreFloat3(&fwd, XMVector3Normalize(XMVectorSubtract(XMLoadFloat3(&lk), XMLoadFloat3(&eye))));
}

//--- 開始時に画面に映っている視点を記録し、到着先までの距離から長さを決める(共通部)。
static void BeginTransCommon(CameraBase* cam, XMFLOAT3& fromEye, XMFLOAT3& fromFwd)
{
	fromEye = cam->GetPos();
	XMFLOAT3 lk = cam->GetLook();
	XMStoreFloat3(&fromFwd, XMVector3Normalize(XMVectorSubtract(XMLoadFloat3(&lk), XMLoadFloat3(&fromEye))));
}

void SceneForge::BeginEnterStation(Station s)
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam || Transitioning()) return;
	BeginTransCommon(cam, m_transFromEye, m_transFromFwd);

	// 行き先の工位を決める。鉄はここでは動かさない: 手に持って来た鉄を置くのは呼び出し側(DoInteract→PutIronAt)。
	//   鉄が別の工位にある時はそもそも入れない(Interaction.cpp)=鉄が瞬間移動することは無い。
	m_station  = s;
	SetupStationView(s);

	// 工位の視点は「正面の既定」から始める(前回の視角のずれを持ち越さない)。
	m_cutLookYaw = 0.0f; m_cutLookPitch = 0.0f;	// 試し切りも藁人形の正面から
	m_modeTrans  = ModeTrans::Enter;
	m_transTimer = 0.0f;
	m_transDur   = TransDuration();
	m_doorRoute  = (s == Station::TestCut) && PlanDoorRoute();	// 家の中からなら扉を通って行く
	m_doorRouteOpened = false;
	if (m_doorRoute) m_transDur = m_routeSeg[0] + m_routeSeg[1] + m_routeSeg[2] + m_routeSeg[3];
}

//--- 家の中(反射プローブの部屋の箱の中)から藁人形へ入る時の道: 扉の内側の点 → 外側の点。
//    扉の位置と向きは扉のモデルから求める(閉じた姿勢の箱の中心と、薄い方の軸=壁の法線)=配置を変えても追従する。
bool SceneForge::PlanDoorRoute()
{
	XMFLOAT3 rmn, rmx;
	const XMFLOAT3& e = m_transFromEye;
	if (!ReflectionProbe::RoomBox(rmn, rmx)) return false;
	if (e.x < rmn.x || e.x > rmx.x || e.z < rmn.z || e.z > rmx.z) return false;	// もう外にいる: いつもの円弧で回り込む
	XMVECTOR c, out;
	if (!DoorFrame(c, out)) return false;	// 閉じた扉の中心と外への向き(開場と共用。Opening.cpp)
	const float eyeY = m_walkFloorY + m_walkEyeH;
	// 扉を見る点は目の高さ(水平に見る)。扉の箱の中心を見ると、扉の上の方を見上げた(2026-11-10 F5)
	XMStoreFloat3(&m_routeDoor, XMVectorSetY(c, m_walkFloorY + m_walkEyeH));
	XMStoreFloat3(&m_routeIn,  XMVectorSetY(XMVectorSubtract(c, XMVectorScale(out, ROUTE_DOOR_STAND)), eyeY));
	const XMVECTOR outP = XMVectorAdd(c, XMVectorScale(out, ROUTE_DOOR_OUT));
	XMStoreFloat3(&m_routeOut, XMVectorSetY(outP, GroundUnder(XMVectorGetX(outP), XMVectorGetZ(outP)) + m_walkEyeH));	// 扉の外 = 外の地面の上の目

	// 区間の秒 = 距離 / 過渡の速さ(短すぎ・長すぎは過渡と同じ範囲に収める)。扉の開く間 = 扉の開く時間 + 少しの間
	auto segFor = [&](const XMFLOAT3& a, const XMFLOAT3& b) {
		const float d = XMVectorGetX(XMVector3Length(XMVectorSubtract(XMLoadFloat3(&b), XMLoadFloat3(&a)))) / m_transSpeed;
		return fminf(fmaxf(d, m_transMinTime), m_transMaxTime);
	};
	XMFLOAT3 toEye, toFwd; TargetViewPose(toEye, toFwd);
	m_routeSeg[0] = segFor(m_transFromEye, m_routeIn);
	m_routeSeg[1] = m_door.IsOpen() ? 0.0f : m_door.swingTime + ROUTE_DOOR_HOLD;
	m_routeSeg[2] = segFor(m_routeIn, m_routeOut);
	m_routeSeg[3] = segFor(m_routeOut, toEye);
	return true;
}

//--- 工位の視点方向(と砥石の研ぎ始め位置)を玩家の今の位置から決める。
//    工位での鉄の向き(StationRight)もこれで決まるので、鉄を置く拍子表は再生開始時に先に呼ぶ(Sequence.cpp)。
//    玩家は再生中に動かない → 最後の BeginEnterStation で同じ値になる=置いた姿勢のまま工位へ入れる。
void SceneForge::SetupStationView(Station s)
{
	if (s != Station::Anvil)
	{
		// 工位カメラは「玩家が近づいて来た側」から作業点を見る=どの向きに置いた道具でも正面から見える。
		// (道具ごとに視点座標をベタ書きしない。配置を変えても自動で追従する)
		XMFLOAT3 base = StationBase(s);
		XMFLOAT3 foot = m_player.GetPosition();
		float dx = foot.x - base.x, dz = foot.z - base.z;
		float len = sqrtf(dx * dx + dz * dz);
		if (len > 1e-4f) m_stationViewDir = XMFLOAT3(dx / len, 0.0f, dz / len);
	}
	if (s == Station::Hearth || s == Station::Trough)
	{
		// 炉/水槽: 鉄の長軸(=StationRight)を炭床/水面の長辺に揃える。斜めから来ても鉄が斜めに置かれて
		// 炉の壁/槽の縁を突き抜けない様に(2026-10-04 F5 で発覚)。
		// 視点 = 長辺に直交する2方向のうち、玩家が居る側(近づいた側から見る、は保つ)。
		const XMFLOAT3 L = (s == Station::Hearth) ? BedLongAxis(m_coalYaw, m_coalSize) : BedLongAxis(m_waterYaw, m_waterSize);
		XMFLOAT3 v(L.z, 0.0f, -L.x);	// 長辺に直交する水平方向。StationRight = (-v.z, 0, v.x) = L(または -L)
		if (v.x * m_stationViewDir.x + v.z * m_stationViewDir.z < 0.0f) v = XMFLOAT3(-v.x, 0.0f, -v.z);

		// 道具に「正面」がある時(炉: 炭床の後ろに煙突/壁がある)は、近づいた側でなく正面から見る。
		// 後ろから E を押すと視点が炉の中/壁の向こうになり、出た時に壁の外へ立ってしまった(2026-10-05 F5)。
		// 正面 = 道具の箱の中心から見て、作業点がある側(炉の本体=煙突は炭床より後ろにある)。
		// 中心と作業点がほぼ同じ所(水槽の様に前後対称)なら正面は無い → 近づいた側のまま。
		// 自動判定が外れる配置用に forge_tuning.txt の stationfront で逆にできる。
		const char* key = (s == Station::Hearth) ? "StForge" : "StTrough";
		const bool  flip = (s == Station::Hearth) ? m_hearthFrontFlip : m_troughFrontFlip;
		XMFLOAT3 mn, mx;
		if (Prop* p = GetProp(key); p && PropWorldBox(*p, mn, mx))
		{
			const XMFLOAT3 base = StationBase(s);
			const float off = (base.x - (mn.x + mx.x) * 0.5f) * v.x + (base.z - (mn.z + mx.z) * 0.5f) * v.z;
			if (fabsf(off) > STATION_FRONT_MIN_OFFSET && off < 0.0f) v = XMFLOAT3(-v.x, 0.0f, -v.z);
		}
		if (flip) v = XMFLOAT3(-v.x, 0.0f, -v.z);
		m_stationViewDir = v;
	}
	if (s == Station::TestCut)
	{
		// 藁人形: いつも正面から斬る(2026-10-29 ユーザー: 横から入ると横からしか斬れなかった)。
		//   正面 = 横木(腕)に直交する向き = 人形のローカル ±Z。
		//   回り込みは過渡のカメラが人形の周りを円弧で歩く(ApplyTransCamera)。
		//   2026-11-22: 藁人形は一列に並ぶ(CutDummyFoot)= いつも列の手前(1体目の正面)に立つ。近い側を選ぶのはやめた
		//   (後ろから入ると列の最後尾から見ることになる)。回り込みは今までどおり過渡のカメラの円弧。
		m_stationViewDir = XMFLOAT3(sinf(m_cutYaw), 0.0f, cosf(m_cutYaw));
	}
	if (s == Station::Grindstone)
	{
		m_stationViewDir = GrindViewDir();	// 近づいた側に関係なく固定(刃の位置が毎回同じになる)
		m_grindU = 0.5f;					// 刃の中央から研ぎ始める
		m_grindAngle = 0.0f;	// 平らに寝た状態から(当てると研ぎ角へ自動で傾く)
	}
}

//--- 過渡の長さ = 開始視点から到着先までの距離 / 速さ。MIN..MAX に収める(遠いほど長い)。
float SceneForge::TransDuration()
{
	XMFLOAT3 toEye, toFwd; TargetViewPose(toEye, toFwd);
	float dist = XMVectorGetX(XMVector3Length(XMVectorSubtract(XMLoadFloat3(&toEye), XMLoadFloat3(&m_transFromEye))));
	float d = dist / m_transSpeed;
	if (d < m_transMinTime) d = m_transMinTime;
	if (d > m_transMaxTime) d = m_transMaxTime;
	return d;
}

void SceneForge::BeginExitStation()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam || Transitioning()) return;
	m_exitFromTemper = TemperHolding();	// 火钳で構えたまま出る(過渡の間も構えを保ち、出終わったら専用の拍子表)
	BeginTransCommon(cam, m_transFromEye, m_transFromFwd);
	++m_leaveCount;	// 操作の案内: 工位を離れた(LessonMetric: LeaveCold / TakeOut)

	// 退出先 =工位の視点から、作業点と反対側へ m_exitStepBack だけ下がった床の上。作業点の方を向く。
	//   位置は工位カメラ/作業点から算出=配置を変えても「工位の一歩手前」に立つ。
	XMFLOAT3 eye, target; StationView(m_station, eye, target);
	float dx = target.x - eye.x, dz = target.z - eye.z;
	float len = sqrtf(dx * dx + dz * dz); if (len < 1e-4f) { dx = 0.0f; dz = 1.0f; len = 1.0f; }
	dx /= len; dz /= len;										// 作業点への水平方向
	XMFLOAT3 foot(eye.x - dx * m_exitStepBack, 0.0f, eye.z - dz * m_exitStepBack);
	foot.y = GroundUnder(foot.x, foot.z);						// 外の工位(藁人形)から出たら外の地面の上
	m_player.Init(foot, atan2f(dx, dz));						// 作業点の方を向いて立つ
	float eyeY  = foot.y + m_walkEyeH;
	float horiz = len + m_exitStepBack;							// 目から作業点までの水平距離
	m_walkPitch = atan2f(target.y - eyeY, horiz);				// 作業点を見下ろす角度

	// 鉄はどの工位でもその場に置いたまま出る(炉でも。炉に置いたままなら上がり続けて過熱する=取り出すのは玩家)。
	// 持ち出すには、走動中に鉄を見て E で掴む(Carry.cpp)。
	if (m_walkPitch >  m_walkPitchLim) m_walkPitch =  m_walkPitchLim;
	if (m_walkPitch < -m_walkPitchLim) m_walkPitch = -m_walkPitchLim;

	m_modeTrans  = ModeTrans::Exit;
	m_transTimer = 0.0f;
	m_transDur   = TransDuration();
	m_doorRoute  = false;	// 出る時は扉を通らない(中断された前の道を持ち越さない)
}

//--- 計時を進め、終わったらモードを切り替える。過渡中のマウスは読んで捨てる(明けに視点が跳ばない)。
void SceneForge::UpdateModeTrans(float tick)
{
	if (!Transitioning()) return;
	float dx, dy; ReadMouseDelta(dx, dy);	// 捨てる

	m_transTimer += tick;
	// 扉を通る道: 扉の前に着いたら本物の扉を開ける(回転・衝突・絵は扉の角度に全部追従する)
	if (m_doorRoute && !m_doorRouteOpened && m_transTimer >= m_routeSeg[0])
	{
		m_doorRouteOpened = true;
		if (!m_door.IsOpen()) ToggleDoor();
	}
	if (m_transTimer < m_transDur) return;

	m_doorRoute = false;
	m_walkMode  = (m_modeTrans == ModeTrans::Exit);	// 到着: Exit=走動へ / Enter=工位へ
	m_canStrike = false;							// 工位に入った直後の誤打防止(一度離すまで叩かない)
	if (m_introPhase == IntroPhase::Arrive) FinishIntro();	// タイトル→金床の導入もここで終わり(BGM 切替、HUD が出る)
	m_modeTrans = ModeTrans::None;

	// 焼き戻しで火钳で構えたまま出た: 火钳を離さない専用の拍子表(E = そのまま持ち上げる。2026-11-27 から E は鉄を持って出る)。
	//   加熱と同じ流れ(火钳が消えて腰から抜き直す)は不自然だった(2026-10-19 F5)
	if (m_walkMode && m_exitFromTemper) PlaySequence(m_gripAfterExit ? SEQ_TEMPER_LIFT : SEQ_TEMPER_RELEASE, m_workAt);
	// 鉄を持って出た時(E): 走動になったその場で、火钳で掴む拍子表を始める(走動中に鉄を見て E を押したのと同じ流れ)
	else if (m_walkMode && m_gripAfterExit && !m_carrying) PlaySequence(SEQ_GRIP_IRON, m_workAt);
	m_gripAfterExit = false;
	m_exitFromTemper = false;
}

//--- 過渡中のカメラ: 開始視点 → 到着先 を SmoothStep で補間(出だしと着地がなめらか)。
void SceneForge::ApplyTransCamera()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;
	if (m_doorRoute) { ApplyDoorRouteCamera(); return; }
	XMFLOAT3 toEye, toFwd; TargetViewPose(toEye, toFwd);	// 到着先(これで cam は一旦上書きされる)

	float s = Lerp::SmoothStep(m_transTimer / m_transDur);
	XMFLOAT3 eye(
		m_transFromEye.x + (toEye.x - m_transFromEye.x) * s,
		m_transFromEye.y + (toEye.y - m_transFromEye.y) * s,
		m_transFromEye.z + (toEye.z - m_transFromEye.z) * s);

	float y0, p0, y1, p1;
	FwdToAngles(m_transFromFwd, y0, p0);
	FwdToAngles(toFwd, y1, p1);
	float yaw   = y0 + WrapPi(y1 - y0) * s;					// 最短方向へ振り向く
	float pitch = p0 + (p1 - p0) * s;

	// 藁人形の正面へ入る時は、真っ直ぐでなく人形の周りを円弧で歩いて回り込む(横・後ろから入っても人形を
	//   突き抜けない)。角度と距離を補間する = 極座標での補間。歩いている間は人形を見ている(SmoothStep で目を移す)。
	if (m_modeTrans == ModeTrans::Enter && m_station == Station::TestCut)
	{
		const float cx = m_cutPosXZ[0], cz = m_cutPosXZ[1];
		const float a0 = atan2f(m_transFromEye.x - cx, m_transFromEye.z - cz), a1 = atan2f(toEye.x - cx, toEye.z - cz);
		const float r0 = sqrtf((m_transFromEye.x - cx) * (m_transFromEye.x - cx) + (m_transFromEye.z - cz) * (m_transFromEye.z - cz));
		const float r1 = sqrtf((toEye.x - cx) * (toEye.x - cx) + (toEye.z - cz) * (toEye.z - cz));
		const float a = a0 + WrapPi(a1 - a0) * s, r = r0 + (r1 - r0) * s;
		eye.x = cx + sinf(a) * r;
		eye.z = cz + cosf(a) * r;
		XMFLOAT3 eyeT, tgt; StationView(Station::TestCut, eyeT, tgt);
		XMFLOAT3 look; XMStoreFloat3(&look, XMVector3Normalize(XMVectorSet(tgt.x - eye.x, tgt.y - eye.y, tgt.z - eye.z, 0.0f)));
		float ya, pa; FwdToAngles(look, ya, pa);
		const float LOOK_AT_SHARE = 0.35f;	// 歩き始めのこの割合の間に、元の向きから人形の方へ目を移す
		const float w = Lerp::SmoothStep(fminf(m_transTimer / (m_transDur * LOOK_AT_SHARE), 1.0f));
		yaw   = y0 + WrapPi(ya - y0) * w;
		pitch = p0 + (pa - p0) * w;
	}
	XMFLOAT3 f = AnglesToFwd(yaw, pitch);

	cam->SetPos(eye);
	cam->SetLook(XMFLOAT3(eye.x + f.x, eye.y + f.y, eye.z + f.z));
	cam->SetUp(XMFLOAT3(0.0f, 1.0f, 0.0f));
}

//--- 扉を通る道のカメラ(区間ごと。各区間は SmoothStep で歩き出し/止まりがなめらか):
//    ① 扉の前へ歩きながら扉の方を向く ② 扉が開くのを見ている ③ 外へ出ながら藁人形の方を向く
//    ④ 藁人形の周りを円弧で正面へ回り込む(いつもの入り方と同じ極座標の補間)
void SceneForge::ApplyDoorRouteCamera()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	XMFLOAT3 toEye, toFwd; TargetViewPose(toEye, toFwd);	// 到着先(これで cam は一旦上書きされる)
	XMFLOAT3 eyeT, dummy; StationView(Station::TestCut, eyeT, dummy);	// 藁人形の見る所
	auto anglesTo = [](const XMFLOAT3& from, const XMFLOAT3& at, float& y, float& p) {
		XMFLOAT3 f; XMStoreFloat3(&f, XMVector3Normalize(XMVectorSubtract(XMLoadFloat3(&at), XMLoadFloat3(&from))));
		FwdToAngles(f, y, p);
	};
	auto lerp3 = [](const XMFLOAT3& a, const XMFLOAT3& b, float s) {
		return XMFLOAT3(a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s, a.z + (b.z - a.z) * s);
	};
	const float* sg = m_routeSeg;
	float t = m_transTimer;
	XMFLOAT3 eye;
	float yaw, pitch;
	if (t < sg[0])	// ① 扉の前へ
	{
		const float s = Lerp::SmoothStep(t / sg[0]);
		eye = lerp3(m_transFromEye, m_routeIn, s);
		float y0, p0, y1, p1; FwdToAngles(m_transFromFwd, y0, p0); anglesTo(m_routeIn, m_routeDoor, y1, p1);
		yaw = y0 + WrapPi(y1 - y0) * s; pitch = p0 + (p1 - p0) * s;
	}
	else if ((t -= sg[0]) < sg[1])	// ② 扉が開くのを見る
	{
		eye = m_routeIn;
		anglesTo(m_routeIn, m_routeDoor, yaw, pitch);
	}
	else if ((t -= sg[1]) < sg[2])	// ③ 外へ出る
	{
		const float s = Lerp::SmoothStep(t / sg[2]);
		eye = lerp3(m_routeIn, m_routeOut, s);
		float y0, p0, y1, p1; anglesTo(m_routeIn, m_routeDoor, y0, p0); anglesTo(m_routeOut, dummy, y1, p1);
		yaw = y0 + WrapPi(y1 - y0) * s; pitch = p0 + (p1 - p0) * s;
	}
	else	// ④ 藁人形の正面へ回り込む
	{
		t -= sg[2];
		const float s = Lerp::SmoothStep(fminf(t / sg[3], 1.0f));
		const float cx = m_cutPosXZ[0], cz = m_cutPosXZ[1];
		const float a0 = atan2f(m_routeOut.x - cx, m_routeOut.z - cz), a1 = atan2f(toEye.x - cx, toEye.z - cz);
		const float r0 = sqrtf((m_routeOut.x - cx) * (m_routeOut.x - cx) + (m_routeOut.z - cz) * (m_routeOut.z - cz));
		const float r1 = sqrtf((toEye.x - cx) * (toEye.x - cx) + (toEye.z - cz) * (toEye.z - cz));
		const float a = a0 + WrapPi(a1 - a0) * s, r = r0 + (r1 - r0) * s;
		eye = XMFLOAT3(cx + sinf(a) * r, m_routeOut.y + (toEye.y - m_routeOut.y) * s, cz + cosf(a) * r);
		anglesTo(eye, dummy, yaw, pitch);
	}
	const XMFLOAT3 f = AnglesToFwd(yaw, pitch);
	cam->SetPos(eye);
	cam->SetLook(XMFLOAT3(eye.x + f.x, eye.y + f.y, eye.z + f.z));
	cam->SetUp(XMFLOAT3(0.0f, 1.0f, 0.0f));
}

//--- 今の状態に応じたカメラを適用(Update/Draw の両方から呼ぶ)。
void SceneForge::ApplyViewCamera()
{
	if (m_state == GAME_TITLE) ApplyTitleCamera();		// タイトル: 固定の標題カメラ(Title.cpp)
	else if (m_state == GAME_RESULT) ApplyResultCamera();	// 結算: 金床の上の剣を1つの鏡頭で(ResultStage.cpp)
	else if (Transitioning()) ApplyTransCamera();
	else if (m_walkMode) ApplyWalkCamera();				// 走動: 玩家目線の一人称カメラ
	else if (m_station == Station::Anvil) ApplyCamera();	// 金床: FPS式受限環視カメラ
	else if (m_station == Station::TestCut) ApplyTestCutCamera();	// 試し切り: 脚は固定・自由に見回す(TestCut.cpp)
	else                 ApplyWorkCamera();				// 炉/砥石/水槽: 固定の工位カメラ
}

//====================================================================
//  工位(金床以外)の作業点とカメラ
//====================================================================
bool SceneForge::AtStation(Station s) const
{
	return m_state == GAME_PLAY && !m_walkMode && !Transitioning() && m_station == s;
}

//--- 工位の作業点=刃を置く点。すべて配置データ(プロップ/炭/水面)から毎フレーム求める(座標のベタ書き無し)。
XMFLOAT3 SceneForge::StationBase(Station s)
{
	switch (s)
	{
	case Station::Anvil:
		return m_barAnchor;												// 金床の砧面(UpdateBarAnchor)
	case Station::Hearth:
		return XMFLOAT3(m_coalPos[0], m_coalPos[1] + m_hearthLift, m_coalPos[2]);	// 炭床の上
	case Station::Grindstone:
		if (Prop* g = GetProp("StGrind"))
		{
			// 接点 = 輪(別モデル StGrindWheel)の真上。輪の箱の8隅を砥石の配置行列で運び、その上端の中央。
			// 輪が無ければ(読込失敗)砥石全体の箱の上端で代用。
			XMFLOAT3 mn, mx;
			const PropPart* part = FindPropPart("StGrind");
			Model* wheel = part ? GetObj<Model>(part->partKey) : nullptr;
			if (wheel)
			{
				XMFLOAT3 lmn, lmx; wheel->GetLocalAABB(lmn, lmx);
				XMMATRIX w = PropWorld(*g);
				mn = XMFLOAT3( FLT_MAX,  FLT_MAX,  FLT_MAX);
				mx = XMFLOAT3(-FLT_MAX, -FLT_MAX, -FLT_MAX);
				for (int i = 0; i < 8; ++i)
				{
					XMFLOAT3 c((i & 1) ? lmx.x : lmn.x, (i & 2) ? lmx.y : lmn.y, (i & 4) ? lmx.z : lmn.z);
					XMFLOAT3 p; XMStoreFloat3(&p, XMVector3TransformCoord(XMLoadFloat3(&c), w));
					mn.x = fminf(mn.x, p.x); mn.y = fminf(mn.y, p.y); mn.z = fminf(mn.z, p.z);
					mx.x = fmaxf(mx.x, p.x); mx.y = fmaxf(mx.y, p.y); mx.z = fmaxf(mx.z, p.z);
				}
				return XMFLOAT3((mn.x + mx.x) * 0.5f, mx.y + m_grindLift, (mn.z + mx.z) * 0.5f);
			}
			if (PropWorldBox(*g, mn, mx))
				return XMFLOAT3((mn.x + mx.x) * 0.5f, mx.y + m_grindLift, (mn.z + mx.z) * 0.5f);
		}
		return m_barAnchor;
	case Station::Trough:
		return XMFLOAT3(m_waterPos[0], m_waterPos[1] + m_troughHover, m_waterPos[2]);	// 水面の上に構える
	case Station::TestCut:
	{
		// 藁人形の胴の高さ(部品の表の「胴」の中心)= 案内の印・工位のカメラが見る所。
		//   斬られて形が変わっても動かない様に、今の形でなく表から決める
		float chestY = 0.0f;
		for (int i = 0; i < NUM_CUT_PARTS; ++i)
			if (CUT_PARTS[i].core) chestY = CUT_PARTS[i].center.y;
		return XMFLOAT3(m_cutPosXZ[0], CutGroundY() + chestY, m_cutPosXZ[1]);
	}
	}
	return m_barAnchor;
}

//--- 砥石の固定視点方向。輪(StGrindWheel)のモデル箱で一番薄い軸=車軸(円盤は軸方向に薄い)。
//    それを砥石の配置行列で回し、水平に直したものが車軸の向き A。視点はそれに直交する水平方向
//    (=輪を横から見る)。直交方向は2つあるので m_grindViewYaw で選ぶ/微調整する。
//    道具の配置(stage_layout.txt)を変えても、車軸から計算し直すので自動で追従する。
XMFLOAT3 SceneForge::GrindViewDir()
{
	XMFLOAT3 axle(1.0f, 0.0f, 0.0f);	// 輪が見つからない時の既定(ワールド X を車軸とみなす)
	Prop* g = GetProp("StGrind");
	const PropPart* part = FindPropPart("StGrind");
	Model* wheel = part ? GetObj<Model>(part->partKey) : nullptr;
	if (g && wheel)
	{
		XMFLOAT3 lmn, lmx; wheel->GetLocalAABB(lmn, lmx);
		float ex = lmx.x - lmn.x, ey = lmx.y - lmn.y, ez = lmx.z - lmn.z;
		XMVECTOR local = (ex <= ey && ex <= ez) ? XMVectorSet(1, 0, 0, 0)
		               : (ey <= ez)             ? XMVectorSet(0, 1, 0, 0)
		                                        : XMVectorSet(0, 0, 1, 0);
		XMStoreFloat3(&axle, XMVector3TransformNormal(local, PropWorld(*g)));
	}
	axle.y = 0.0f;
	float len = sqrtf(axle.x * axle.x + axle.z * axle.z);
	const float HORIZONTAL_EPS = 1e-4f;	// 車軸が真上を向く(輪が寝ている)と水平成分が無い
	if (len < HORIZONTAL_EPS) { axle = XMFLOAT3(1.0f, 0.0f, 0.0f); len = 1.0f; }
	axle.x /= len; axle.z /= len;
	// 車軸に直交する水平方向を m_grindViewYaw だけ回す(Y 軸回転)
	XMFLOAT3 d(axle.z, 0.0f, -axle.x);
	const float c = cosf(m_grindViewYaw), s = sinf(m_grindViewYaw);
	return XMFLOAT3(d.x * c + d.z * s, 0.0f, -d.x * s + d.z * c);
}

//--- 炉に寝かせた鉄の長軸(水平)。炭床の長辺(StationRight)から奥(StationInto)へ m_hearthYaw だけ回した向き。
//    +側の端が炭床の奥の先端、-側の端が炉口から手前へはみ出す。
XMFLOAT3 SceneForge::HearthDir() const
{
	const XMFLOAT3 r = StationRight(), in = StationInto();
	const float c = cosf(m_hearthYaw), s = sinf(m_hearthYaw);
	return XMFLOAT3(r.x * c + in.x * s, 0.0f, r.z * c + in.z * s);	// 直交する単位ベクトルの合成=長さ1
}

//--- 炭床/水面の四角(ローカル X を sizeX、Z を sizeY に伸ばして yaw で回す=DrawCoalBed/DrawWater と同じ)の長辺の水平方向。
XMFLOAT3 SceneForge::BedLongAxis(float yaw, const float size[2])
{
	// RotationY(yaw): ローカル X → (cos, 0, -sin)、ローカル Z → (sin, 0, cos)
	const float c = cosf(yaw), s = sinf(yaw);
	return (size[0] >= size[1]) ? XMFLOAT3(c, 0.0f, -s) : XMFLOAT3(s, 0.0f, c);
}

//--- 工位カメラから見た右方向。視線 f = -m_stationViewDir(作業点の方)、右 = up × f = (f.z, 0, -f.x)。
XMFLOAT3 SceneForge::StationRight() const
{
	return XMFLOAT3(-m_stationViewDir.z, 0.0f, m_stationViewDir.x);
}

//--- 刃の長軸(向き付け後のワールド方向)を StationRight へ揃える追加 yaw。
//    金床は従来の向き(m_wpYaw 等。forge_tuning.txt。長手 = 世界Z)を、鉄の向き AnvilIronDir の水平角だけ回す(斜めに置く)。
//    Y 軸回転 θ はベクトルの水平角 atan2(x,z) に θ を足すので、差を取れば揃う。
float SceneForge::StationAlignYaw() const
{
	// 置いた時の左右反転(m_restFlip): 火钳で掴んだ端が玩家側に来る様に、置く時に半回転して置いた(Sequence.cpp)
	if (!m_carrying && m_workAt == Station::Anvil)
	{
		const XMFLOAT3 d = AnvilIronDir();
		return atan2f(d.x, d.z) + (m_restFlip ? XM_PI : 0.0f);
	}
	const int la = AimSystem::LongAxis(m_wpMin, m_wpMax);
	XMVECTOR axis = XMVectorSet(la == 0 ? 1.0f : 0.0f, la == 1 ? 1.0f : 0.0f, la == 2 ? 1.0f : 0.0f, 0.0f);
	XMFLOAT3 L; XMStoreFloat3(&L, XMVector3TransformNormal(axis, XMMatrixRotationRollPitchYaw(m_wpPitch, m_wpYaw, m_wpRoll)));
	if (L.x * L.x + L.z * L.z < 1e-6f) return 0.0f;	// 長軸が真上を向いている=水平に揃えようがない
	// 運んでいる時は長軸を手に持った向き m_heldDir の水平成分へ(上下の傾きは WeaponRot が足す)。工位ではカメラの左右へ。
	// 炉は炭床の長辺から奥へ m_hearthYaw だけ振った斜めに寝かせる(HearthDir)。
	XMFLOAT3 D = m_carrying ? m_heldDir : (m_workAt == Station::Hearth ? HearthDir() : StationRight());
	// 掴んだ端が長軸の + 側なら、手元側(-m_heldDir)へ + 側を向ける=掴んだ端がそのまま手元に来る(PlaySequence で決定)
	if (m_carrying && m_heldFlip) D = XMFLOAT3(-D.x, -D.y, -D.z);
	if (!m_carrying && m_restFlip) D = XMFLOAT3(-D.x, -D.y, -D.z);
	return atan2f(D.x, D.z) - atan2f(L.x, L.z);
}

//--- 金床の上の鉄の長手(水平・単位・奥向き)= 金床の yaw + m_anvilIronYaw の向き。金床を回すと鉄も付いて回る。
XMFLOAT3 SceneForge::AnvilIronDir() const
{
	float yaw = m_anvilIronYaw;
	for (const Prop& p : m_props)
		if (p.key == "StAnvil") { yaw += p.yaw; break; }
	return XMFLOAT3(sinf(yaw), 0.0f, cosf(yaw));
}

//--- 金床カメラの水平の向き = 鉄の長手から m_anvilViewSkew だけ左。鉄は画面で手前下から奥右へ斜めに伸びる(KCD2の構図)。
float SceneForge::AnvilViewYaw() const
{
	const XMFLOAT3 d = AnvilIronDir();
	return atan2f(d.x, d.z) - m_anvilViewSkew;
}

//--- 工位の視点(eye)と注視点(target)。金床は工位カメラの既定値、他は作業点から相対で決める。
void SceneForge::StationView(Station s, XMFLOAT3& eye, XMFLOAT3& target)
{
	if (s == Station::Anvil)
	{
		// 金床: 打撃点(砧面の中心 = 鎚が落ちる所)を、歩く時と同じ目の高さから、m_anvilViewDist 離れて見下ろす。
		//   目の高さが決まっているので、高さの差 dh と距離 L から水平の距離 = √(L² − dh²)(三平方の定理)。
		//   見下ろす角はその結果(sin = dh / L)。L が dh より短ければ真上から見下ろす。水平の向きは AnvilViewYaw(鉄の長手から少し左)。
		//   金床の高さや鉄の向きを変えても、この式で立つ所が決まり直す(座標のベタ書き無し)。
		target = m_barAnchor;
		const float eyeY  = m_walkFloorY + m_walkEyeH;
		const float dh    = fmaxf(eyeY - target.y, 0.0f);
		const float horiz = sqrtf(fmaxf(m_anvilViewDist * m_anvilViewDist - dh * dh, 0.0f));
		const float yaw   = AnvilViewYaw();
		eye = XMFLOAT3(target.x - sinf(yaw) * horiz, eyeY, target.z - cosf(yaw) * horiz);
		return;
	}
	if (s == Station::TestCut)
	{
		// 試し切り: 立つ所(柱から m_cutStandDist 手前・目の高さ)から藁人形の胴を見る
		target = StationBase(s);
		eye = XMFLOAT3(m_cutPosXZ[0] + m_stationViewDir.x * m_cutStandDist, CutGroundY() + m_walkEyeH,	// 藁人形と同じ外の地面に立つ(2026-11-30。旧: 家の床 = 16cm 高かった)
		               m_cutPosXZ[1] + m_stationViewDir.z * m_cutStandDist);
		// 構えている間の左右の寄り(任意の操作 Q/E・LB/RB。TestCut.cpp)。目も見る所も同じだけ横へ = 向きは変わらず体だけ動く
		const XMFLOAT3 r = StationRight();
		eye    = XMFLOAT3(eye.x + r.x * m_cutSide, eye.y, eye.z + r.z * m_cutSide);
		target = XMFLOAT3(target.x + r.x * m_cutSide, target.y, target.z + r.z * m_cutSide);
		return;
	}
	XMFLOAT3 base = StationBase(s);
	// 目の高さ = 立つ所の地面 + 体の目線(m_walkEyeH)。2026-11-30 ユーザー: 工位ごとに背丈が変わって慣れない
	//   (旧: 作業点から m_stationCamHeight 上 = 炉・砥石・水槽で目の高さがばらばらだった)。どの工位も歩く時と同じ矮人の目
	eye = XMFLOAT3(base.x + m_stationViewDir.x * m_stationCamDist, 0.0f,
	               base.z + m_stationViewDir.z * m_stationCamDist);
	eye.y = GroundUnder(eye.x, eye.z) + m_walkEyeH;
	target = XMFLOAT3(base.x, base.y + m_stationLookLift, base.z);
}


//--- PERFECT の横揺れ。縦(ShakeOffsetY)と同じ減衰振動だが速さを変える(縦横の振れが揃うと斜めの一本線に見える)。
float SceneForge::ShakeOffsetX() const
{
	return (m_shakeSide > 0.0f) ? CAM_SHAKE_SIDE_AMP * m_shakeSide * sinf(m_shakeSide * SHAKE_SIDE_OSC_FREQ) : 0.0f;
}
//--- 衝撃の縦揺れ(打撃 / 淬火の入水)。m_shake(~0.9→0へ減衰)を振幅に、その値自身で位相を回す減衰振動。
//    SHAKE_OSC_FREQ = 減衰振動の速さ(大=細かく振れて速く収まる)。
float SceneForge::ShakeOffsetY() const
{
	constexpr float SHAKE_OSC_FREQ = 42.0f;
	float y = (m_shake > 0.0f) ? (CAM_SHAKE_AMP * m_shake * sinf(m_shake * SHAKE_OSC_FREQ)) : 0.0f;
	// 冷打の震え: 小さく速い振動が m_coldBuzzTime で消える(残りの割合の2乗 = 最初だけ強く、すっと止む)。力の半分は必ず出す
	const float since = m_time - m_coldBuzzAt;
	if (since >= 0.0f && since < m_coldBuzzTime)
	{
		const float left = 1.0f - since / m_coldBuzzTime;
		const float POWER_FLOOR = 0.5f;	// 軽い冷打でも、この割合は震える(弱すぎて気付かない事が無い様に)
		y += m_coldBuzzAmp * (POWER_FLOOR + (1.0f - POWER_FLOOR) * m_coldBuzzPower) * left * left * sinf(XM_2PI * m_coldBuzzHz * since);
	}
	return y;
}

//--- 金床以外の工位の固定カメラ。手持ち感の「呼吸」と、衝撃の縦揺れ(淬火の入水)を乗せる(金床カメラと同じ)。
void SceneForge::ApplyWorkCamera()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;
	cam->SetFovY(m_camFov);

	XMFLOAT3 eye, target; StationView(m_station, eye, target);
	// 砥石では呼吸を乗せない(2026-10-26): 刃をほぼ真横から見る=細い線になり、カメラが漂うと縁のギザギザが毎フレーム這って見えた。
	//   研ぎは細かい手仕事=視線は据わっている方が自然。
	const float breathAmp = (m_station == Station::Grindstone) ? 0.0f : m_camBreathAmp;
	float bt = m_time * m_camBreathSpeed;
	float ox = OrganicNoise(bt, kNoiseSeedBreath[0]) * breathAmp;
	float oy = OrganicNoise(bt, kNoiseSeedBreath[1]) * breathAmp;
	float oz = OrganicNoise(bt, kNoiseSeedBreath[2]) * breathAmp;
	const float LN = m_camLookNoise;
	const float shake = ShakeOffsetY();	// 機位と注視点を同じだけ縦に動かす=視線の向きは変えず、画が揺れる
	eye.y += shake; target.y += shake;

	XMStoreFloat3(&m_camFwd, XMVector3Normalize(XMVectorSubtract(XMLoadFloat3(&target), XMLoadFloat3(&eye))));
	cam->SetPos (XMFLOAT3(eye.x + ox, eye.y + oy, eye.z + oz));
	cam->SetLook(XMFLOAT3(target.x + ox * LN, target.y + oy * LN, target.z + oz * LN));
	cam->SetUp  (XMFLOAT3(0.0f, 1.0f, 0.0f));
}

//--- マウス移動を視角(yaw/pitch)へ累積する。FPS方式: 毎フレーム、カーソルを画面中心へ
//    戻し(再センタリング)、その差分を回転量にする。範囲は板の周囲に夹住する。
//--- このフレームのマウスの移動量(dx,dy, 単位 px)を読む。
//    光標のクライアント中心からの偏移を読み、光標を中心へ戻す(相対マウスの基礎)。
//    スティックはここで足さない: 同じ「マウスの上下」でも、手柄では工位ごとに左(手)/右(視点・回す)が違うため、
//    使う側が InputActions::LookDelta / HandDelta(px 換算)や 〜StickY(位置)を選んで足す。
//    中心へ戻すのは1回だけにする(2回呼ぶと偏移が二重に消える)ので、同じフレームでは1か所だけが呼ぶこと。
bool SceneForge::ReadMouseDelta(float& dx, float& dy)
{
	dx = dy = 0.0f;
	HWND hwnd = GetActiveWindow();
	if (!hwnd) return false;
	RECT rc; GetClientRect(hwnd, &rc);
	POINT center = { (rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2 };
	POINT cp; GetCursorPos(&cp);
	POINT cs = center; ClientToScreen(hwnd, &cs);	// 画面座標の中心
	POINT cc = cp; ScreenToClient(hwnd, &cc);		// 現在のカーソルをクライアント座標へ
	dx = (float)(cc.x - center.x);
	dy = (float)(cc.y - center.y);
	SetCursorPos(cs.x, cs.y);						// 中心へ戻す(累積の基準を保つ)
	InputPrompts::SyncCursor();						// 今のはゲームが動かした=「マウスを触った」と数えない(手柄で遊んでいる時に案内がマウスへ戻らない様に)
	return true;
}

void SceneForge::UpdateMouseLook()
{
	float dx, dy;
	if (!ReadMouseDelta(dx, dy)) return;
	// 手柄: 左スティック上下 = 鉄を滑らせる(手で鉄を長手に沿って動かす)。視点は回さない(固定カメラ)。
	float hx, hy;
	InputActions::HandDelta(hx, hy);
	dy += hy;
	(void)dx;	// マウス左右は使わない(KCD2の鍛冶は据えカメラ。2026-11 審査会で視点の回転を廃止)

	// ★確定(2026-11-19 ユーザーが F5 で確認): マウスを上げる = 画面の鉄が上へ動く(掴んで動かす感覚)。
	//   この符号はユーザーの実機確認で決めた。理屈で推して変えないこと(2回推して2回外した)。
	// 感度 m_aimSens は F5「照準の感度」で調整。低い=同じ移動に鼠標を多く要る=慎重で「重い」手応え。
	// 0..1 に収める = 鉄の端が鎚の下を越えない = 空振りは起きない。
	m_aimRail -= dy * m_aimSens;
	if (m_aimRail < 0.0f) m_aimRail = 0.0f;
	if (m_aimRail > 1.0f) m_aimRail = 1.0f;
	// 中心へ戻す処理は ReadMouseDelta 内で済んでいる。
}

//--- 照準(KCD2式 "Move workpiece", 2026-11 審査会)。鎚は打撃点(砧面の中心 = 画面中心)に固定で、
//    鉄の方が長手に滑って来る(WorkAnchor)。今ハンマーの真下にある鉄の位置 = m_aimRailSmooth(0=手前..1=奥)。
//    rail は 0..1 に収まる = 鎚の下には必ず鉄がある = 空振りは起きない(m_aimValid は常に true)。
void SceneForge::UpdateAim()
{
	// 格子寸法の別名(唯一の定義は ForgingSim。ここは読みやすさのための局所別名)。
	const int NL = ForgingSim::NL, NW = ForgingSim::NW, NSEG = ForgingSim::NSEG;
	const float rail = m_aimRailSmooth;	// 鉄が実際に滑った位置(見えている通りの所を打つ)
	m_aimI = (int)(rail * NL);
	if (m_aimI < 0) m_aimI = 0; if (m_aimI > NL - 1) m_aimI = NL - 1;
	m_aimJ = NW / 2;					// 幅は自動で中央
	m_aimValid = true;
	if (m_wpOk)
	{
		m_aimWorld = m_barAnchor;		// 打撃点 = 砧面の中心(動かない)

		// 命中/高亮の段は「武器の局部長軸」規約(WeaponRender の SegCoordLocal)で決まる。
		// m_wpYaw 等で武器が回っていると局部軸と世界Zは向きが逆になり得るので、打撃点を
		// 武器ローカルへ逆変換してから段を求める(滑らせたずれも WeaponWorld に入っている)
		// → 「命中段 = ハンマー真下の段」で一致。
		XMVECTOR lp = XMVector3TransformCoord(XMLoadFloat3(&m_aimWorld),
			XMMatrixInverse(nullptr, WeaponWorld()));
		XMFLOAT3 lpf; XMStoreFloat3(&lpf, lp);
		float sc = AimSystem::SegCoordLocal(lpf, m_wpMin, m_wpMax, NSEG);	// 0..NSEG
		m_aimSeg = (int)sc;
		if (m_aimSeg < 0) m_aimSeg = 0; if (m_aimSeg > NSEG - 1) m_aimSeg = NSEG - 1;
		return;
	}

	// --- フォールバック(武器FBXが無い時): 旧の高さ場の板は滑らないので、鎚の方が板の上を動く ---
	float half = m_barLen * 0.5f;
	float cz = (m_barAnchor.z - half) + m_barLen * ((m_aimI + 0.5f) / NL);	// 照準セルの中心(長さ)
	m_aimWorld = XMFLOAT3(m_barAnchor.x, m_barAnchor.y + m_forging.Height(m_aimI, m_aimJ), cz);
}

//--- 金床のAABBを現在のワールド変換で評価し、砧面(上面)の高さに鉄条を乗せる
//    アンカー方式: 金床のスケール/位置/回転を変えても鉄条が自動で追従する。
//    別の金床モデルに差し替えてもAABBが変わるだけで再調整不要。
void SceneForge::UpdateBarAnchor()
{
	// 金床はプロップ(StAnvil)。配置ファイルで動かしても、そのワールド変換＋AABBから
	// 砧面(上面中心)を毎フレーム求めるので鉄条が自動追従する。
	Prop* anvil = GetProp("StAnvil");
	if (!anvil) return;
	XMMATRIX world = PropWorld(*anvil);

	// AABBの8隅をワールドへ変換し、一番高いY(砧面)と、X/Zの中心を求める
	float topY = -1e18f, botY = 1e18f;
	float minX = 1e18f, maxX = -1e18f, minZ = 1e18f, maxZ = -1e18f;
	for (int i = 0; i < 8; ++i)
	{
		XMFLOAT3 p(
			(i & 1) ? anvil->aabbMax.x : anvil->aabbMin.x,
			(i & 2) ? anvil->aabbMax.y : anvil->aabbMin.y,
			(i & 4) ? anvil->aabbMax.z : anvil->aabbMin.z);
		XMVECTOR wv = XMVector3TransformCoord(XMLoadFloat3(&p), world);
		float x = XMVectorGetX(wv), y = XMVectorGetY(wv), z = XMVectorGetZ(wv);
		if (y > topY) topY = y;
		if (y < botY) botY = y;
		if (x < minX) minX = x; if (x > maxX) maxX = x;
		if (z < minZ) minZ = z; if (z > maxZ) maxZ = z;
	}
	m_groundY = botY;	// 床の高さ=金床の底面。装飾もこの床に自動設置する
	// 砧面中心(X/Z)＋上面の高さ。鉄の下面がここに接するよう、鉄の中心から一番低い点までの深さだけ持ち上げる。
	//   武器モデルの深さは「置いて休んでいる向き」の箱から(DepthBelowCentre)= 実際の刃の厚みで砧面に貼り付く。
	//   旧: いつも m_barThick(旧・高さ場の板の半分の厚み 0.18)= 薄い刃が砧面から浮いていた(2026-11-19 F5 で発覚)。
	//   ※深さは粗坯(stage_0)の箱 = 打って薄くなると少しだけ浮く。
	const float restDepth = m_wpOk ? DepthBelowCentre(XMMatrixRotationRollPitchYaw(m_wpPitch, m_wpYaw, m_wpRoll)) : m_barThick;
	m_barAnchor.x = (minX + maxX) * 0.5f;
	m_barAnchor.z = (minZ + maxZ) * 0.5f;
	m_barAnchor.y = topY + restDepth + m_barLift;
	m_barY = m_barAnchor.y;	// 表示用
}

//--- デバッグ: 8隅の点から箱の12辺を線で描く
static void DrawBoxEdges(const XMFLOAT3 c[8])
{
	// ビット: 1=x, 2=y, 4=z。1ビットだけ違う隅同士が辺
	for (int i = 0; i < 8; ++i)
		for (int b = 1; b <= 4; b <<= 1)
			if (!(i & b))
				Geometory::AddLine(c[i], c[i | b]);
}

//--- デバッグ: 金床AABBと鉄条の箱を線で可視化(F4「道具の箱」の時のみ)
void SceneForge::DrawDebugBoxes()
{
	CameraBase* cam   = GetObj<CameraBase>("Camera");
	Prop*       anvil = GetProp("StAnvil");
	if (!cam || !anvil) return;

	XMFLOAT4X4 id; XMStoreFloat4x4(&id, XMMatrixIdentity());
	Geometory::SetWorld(id);
	Geometory::SetView(cam->GetView());
	Geometory::SetProjection(cam->GetProj());

	// 金床のワールドAABB(緑)
	XMMATRIX world = PropWorld(*anvil);
	XMFLOAT3 ac[8];
	for (int i = 0; i < 8; ++i)
	{
		XMFLOAT3 p(
			(i & 1) ? anvil->aabbMax.x : anvil->aabbMin.x,
			(i & 2) ? anvil->aabbMax.y : anvil->aabbMin.y,
			(i & 4) ? anvil->aabbMax.z : anvil->aabbMin.z);
		XMStoreFloat3(&ac[i], XMVector3TransformCoord(XMLoadFloat3(&p), world));
	}
	Geometory::SetColor(XMFLOAT4(0.2f, 1.0f, 0.3f, 1.0f));
	DrawBoxEdges(ac);

	// 鉄条の箱(黄) + アンカー点
	float hl = m_barLen * 0.5f, w = m_barWidth, th = m_barThick;
	float ax = m_barAnchor.x, ay = m_barAnchor.y, az = m_barAnchor.z;
	XMFLOAT3 bc[8] = {
		{ ax - w, ay - th, az - hl }, { ax + w, ay - th, az - hl },
		{ ax - w, ay + th, az - hl }, { ax + w, ay + th, az - hl },
		{ ax - w, ay - th, az + hl }, { ax + w, ay - th, az + hl },
		{ ax - w, ay + th, az + hl }, { ax + w, ay + th, az + hl },
	};
	Geometory::SetColor(XMFLOAT4(1.0f, 0.9f, 0.2f, 1.0f));
	DrawBoxEdges(bc);

	// 最後に打撃の火花が出た点(洋紅の十字)と、今のハンマーの頭の打つ面(水色の十字)。
	//   火花の出る所と叩いた所が合っているかを確かめる(タイトルでずれて見えた調査用)。
	const float CROSS = 0.08f;	// 十字の半分の長さ(m)
	auto cross = [&](const XMFLOAT3& p, const XMFLOAT4& col)
	{
		Geometory::SetColor(col);
		Geometory::AddLine(XMFLOAT3(p.x - CROSS, p.y, p.z), XMFLOAT3(p.x + CROSS, p.y, p.z));
		Geometory::AddLine(XMFLOAT3(p.x, p.y - CROSS, p.z), XMFLOAT3(p.x, p.y + CROSS, p.z));
		Geometory::AddLine(XMFLOAT3(p.x, p.y, p.z - CROSS), XMFLOAT3(p.x, p.y, p.z + CROSS));
	};
	cross(m_lastStrikeOrigin, XMFLOAT4(1.0f, 0.2f, 1.0f, 1.0f));
	cross(HammerStrikePoint(), XMFLOAT4(0.3f, 0.9f, 1.0f, 1.0f));

	SetDepthTest(DEPTH_DISABLE);	// 物の中でも見える(透視)
	Geometory::DrawLines();
	SetDepthTest(DEPTH_ENABLE_WRITE_TEST);
}

//====================================================================================
//  調整値の永続化: Assets/forge_tuning.txt (単純な key value テキスト)
//  行頭のキーで分岐し、必要な数だけ数値を読む。未知キー/欠損は無視(前方互換)。
//  Init で LoadTuning(), Uninit と F5「保存」ボタンで SaveTuning()。
//====================================================================================
static const char* kTuningPath = "Assets/forge_tuning.txt";

void SceneForge::SaveTuning()
{
	FILE* fp = nullptr;
	if (fopen_s(&fp, kTuningPath, "w") != 0 || !fp) return;

	// -- ハンマー --
	fprintf(fp, "restlift %.5f\n",   m_hammer.restLift);
	fprintf(fp, "hscale %.5f\n",     m_hammerScale);
	fprintf(fp, "hrot %.5f %.5f %.5f\n", m_hammerRot[0], m_hammerRot[1], m_hammerRot[2]);
	fprintf(fp, "stiffness %.5f\n",  m_hammer.stiffness);
	fprintf(fp, "damping %.5f\n",    m_hammer.damping);
	fprintf(fp, "mass %.5f\n",       m_hammer.mass);
	fprintf(fp, "hammerswing %.5f %.5f %.5f\n", m_hammer.swingSpeedMin, m_hammer.swingSpeedGain, m_hammer.swingAccel);	// 振り下ろし(離した速さ / 溜めで増える速さ / 加速度)
	fprintf(fp, "restitution %.5f %.5f %.5f\n", m_hammer.restitutionHot, m_hammer.restitutionCold, m_hammer.restitutionAnvil);	// 反発係数(熱い鉄 / 冷たい鉄 / 金床)
	fprintf(fp, "recoilback %.5f\n", HAMMER_RECOIL_BACK);
	fprintf(fp, "recoiltilt %.5f\n", HAMMER_RECOIL_TILT);
	fprintf(fp, "chargeraise %.5f\n",m_hammer.chargeRaise);
	fprintf(fp, "camshake %.5f\n",   CAM_SHAKE_AMP);
	fprintf(fp, "coldbuzz %.5f %.5f %.5f %.5f\n", m_coldBuzzAmp, m_coldBuzzHz, m_coldBuzzTime, m_hammer.restitutionColdHit);	// 冷打: 震えの大きさ(m)・速さ(回/s)・長さ(s)・反発係数(2026-12-08)
	fprintf(fp, "breathamp %.5f\n",   m_camBreathAmp);
	fprintf(fp, "breathspd %.5f\n",   m_camBreathSpeed);
	fprintf(fp, "tremoramp %.5f\n",   m_camTremorAmp);
	fprintf(fp, "tremorspd %.5f\n",   m_camTremorSpeed);
	fprintf(fp, "tremorramp %.5f\n",  m_camTremorRamp);
	fprintf(fp, "looknoise %.5f\n",   m_camLookNoise);
	fprintf(fp, "aimsens %.6f\n",    m_aimSens);
	fprintf(fp, "hfollow %.5f\n",    m_hammerFollow);
	// -- カメラ --
	fprintf(fp, "walkfloor %.5f\n", m_walkFloorY);
	fprintf(fp, "titlecampos %.5f %.5f %.5f\n",  m_titleCamPos[0],  m_titleCamPos[1],  m_titleCamPos[2]);
	fprintf(fp, "titlecamlook %.5f %.5f %.5f\n", m_titleCamLook[0], m_titleCamLook[1], m_titleCamLook[2]);
	fprintf(fp, "logofade %.5f\n",   m_logoFadeTime);
	// -- 鉄の運搬(火钳) --
	fprintf(fp, "viewgrip %.5f %.5f %.5f\n",  m_gripOff[0], m_gripOff[1], m_gripOff[2]);
	fprintf(fp, "viewiron %.5f %.5f %.5f\n",  m_carryYaw, m_carryPitch, m_gripAlong);
	fprintf(fp, "tongsbase %.5f %.5f %.5f\n", m_tongsBase[0], m_tongsBase[1], m_tongsBase[2]);
	fprintf(fp, "tongsscale %.5f\n",          m_tongsScale);	// 火钳の向きはモデルから自動(InitTongsGeometry)
	fprintf(fp, "vmsway %.5f\n",              m_vmSwayLambda);
	fprintf(fp, "carrywalk %.5f %.5f %.5f %.5f\n", m_carrySpeedMul, m_bobAmp, m_bobSideAmp, m_bobPerMeter);
	fprintf(fp, "hipoff %.5f %.5f %.5f\n",   m_hipOff[0], m_hipOff[1], m_hipOff[2]);
	fprintf(fp, "anvilcam %.5f %.5f %.5f\n", m_anvilIronYaw, m_anvilViewSkew, m_anvilViewDist);	// 金床の構図: 鉄の向き(rad) / 視線のずれ(rad) / 目からの距離(m)
	fprintf(fp, "camfov %.5f\n",     m_camFov);
	fprintf(fp, "ironslide %.5f\n",  m_ironSlideRate);	// 鉄がマウスに付いて来る速さ
	// -- 武器アライン --
	fprintf(fp, "wpyaw %.5f\n",      m_wpYaw);
	fprintf(fp, "wppitch %.5f\n",    m_wpPitch);
	fprintf(fp, "wproll %.5f\n",     m_wpRoll);
	fprintf(fp, "wpscale %.5f\n",    m_wpScale);
	fprintf(fp, "wpoff %.5f %.5f %.5f\n", m_wpOff[0], m_wpOff[1], m_wpOff[2]);
	// -- 翻面 --
	fprintf(fp, "flipturn %.4f\n",   m_flipTurnSec);
	fprintf(fp, "tongslean %.5f\n",  m_tongsLean);
	fprintf(fp, "gripdolly %.5f\n",  m_gripDolly);
	fprintf(fp, "griplambda %.5f\n", m_gripLambda);
	fprintf(fp, "stowoff %.5f %.5f %.5f\n", m_hammerStowOff[0], m_hammerStowOff[1], m_hammerStowOff[2]);
	fprintf(fp, "stowtilt %.5f\n",   m_hammerStowTilt);
	// -- 走動⇔工位の移動アニメ --
	fprintf(fp, "transspeed %.5f\n", m_transSpeed);
	fprintf(fp, "exitstep %.5f\n",   m_exitStepBack);
	fprintf(fp, "lookpad %.5f\n",    m_lookPad);
	// -- 工位(炉/砥石/水槽) --
	fprintf(fp, "stationview %.5f %.5f\n", m_stationCamDist, m_stationLookLift);	// 2026-11-30: 目の高さは体(m_walkEyeH)で決まる = 旧 stationcam の高さは廃止
	fprintf(fp, "bladelift %.5f %.5f %.5f\n",  m_hearthLift, m_grindLift, m_troughHover);
	fprintf(fp, "wheel %.5f %.5f %.5f %.5f\n", m_wheel.pedalImpulse, m_wheel.maxSpeed, m_wheel.friction, m_wheel.bladeDrag);
	fprintf(fp, "grindsens %.6f\n", m_grindSens);
	fprintf(fp, "forgestrikes %.5f\n", m_forging.strikesPerFace);
	fprintf(fp, "grindwork %.5f\n", m_forging.grindSecondsPerSide);
	fprintf(fp, "strikespread %.5f\n", m_forging.strikeSpread);
	fprintf(fp, "impactflash %.5f %.5f %.5f\n", m_impactFlashTime, m_impactFlashHeat, m_impactFlashSpread);
	fprintf(fp, "grindview %.5f\n", m_grindViewYaw);
	fprintf(fp, "stationfront %d %d\n", m_hearthFrontFlip ? 1 : 0, m_troughFrontFlip ? 1 : 0);
	fprintf(fp, "playtesttimer %d\n", m_showPlaytestTimer ? 1 : 0);
	fprintf(fp, "hammerbelt %.5f %.5f %.5f %.5f\n", m_hammerHipOff[0], m_hammerHipOff[1], m_hammerHipOff[2], m_hammerHipYaw);
	fprintf(fp, "seqfeel %.5f %.5f %.5f %.5f\n", m_seqHandLag, m_seqArcLift, m_seqTimeJitter, m_seqArcJitter);
	fprintf(fp, "carryavoid %.5f %.5f %.5f %.5f\n", m_carryAvoidMaxRaise, m_carryAvoidMargin, m_carryAvoidLambda, m_carryAvoidMaxPull);
	fprintf(fp, "hearthlay %.5f %.5f %.5f\n", m_hearthYaw, m_hearthTipSide, m_hearthTipDepth);
	fprintf(fp, "hotsteel2 %.5f %.5f %.5f %.5f\n", m_wpHotGain, m_wpHotReflect, m_wpHotTint, m_wpHotEmisMin);
	fprintf(fp, "forgescale %.5f %.5f %.5f %.5f %.5f %.5f\n", m_scaleTiling, m_scaleSoft, m_scaleOpacity, m_scaleGlow, m_scaleStart, m_scaleHoldMax);
	// -- 試し切り(藁人形の置き場所・切った断片の物理) --
	fprintf(fp, "cuttarget %.5f %.5f %.5f\n", m_cutPosXZ[0], m_cutPosXZ[1], m_cutYaw);	// 高さは歩く床(m_walkFloorY)
	fprintf(fp, "cutphys %.5f %.5f %.5f %.5f\n", m_cutParams.physics.restitution, m_cutParams.physics.friction, m_cutParams.pushSpeed, m_cutParams.sepSpeed);
	// -- F5 の手感(2026-10-25 追加: 翻面の拍・動作の速さ・工位への移動・歩く速さ・斬撃の強さ) --
	fprintf(fp, "fliptimes %.5f %.5f %.5f\n", m_flipTongsOutTime, m_flipGripTime, m_flipPutBackTime);
	fprintf(fp, "seqspeed %.5f\n", m_seqTimeScale);
	fprintf(fp, "transtime %.5f %.5f\n", m_transMinTime, m_transMaxTime);
	fprintf(fp, "walkspeed %.5f\n", m_walkSpeed);
	fprintf(fp, "swordbob %.5f\n", m_swordBobPerMeter);
	fprintf(fp, "grindspark %.5f %.5f %.5f\n", m_grindSparkOff.x, m_grindSparkOff.y, m_grindSparkOff.z);
	fprintf(fp, "cutwound %.5f %.5f %.5f\n", m_cutParams.woundOpen, m_cutStuckSec, m_cutPullSec);	// 傷の開き(rad), 刃が止まる秒, 引き抜く秒
	fprintf(fp, "cuthitstop %.5f %.5f\n", m_cutHitstopCut, m_cutHitstopStuck);	// ヒットストップ(秒): 斬り抜けた時, 止まった時
	fprintf(fp, "cutfeel %.5f %.5f %.5f %.5f\n", m_cutFeel[0], m_cutFeel[1], m_cutFeel[2], m_cutFeel[3]);	// 試し切りの手応えの倍率: S / A / B / C(2026-12-16)
	for (int t = 0; t < TIER_COUNT; ++t)	// 打撃の手応え(2026-12-16): 段 揺れ 震動 火花 音量
		fprintf(fp, "strikefeel %d %.5f %.5f %.5f %.5f\n", t, m_strikeFeel[t].shake, m_strikeFeel[t].rumble, m_strikeFeel[t].sparks, m_strikeFeel[t].volume);
	fprintf(fp, "perfectfx %.5f %.5f %.5f %.5f %.5f %.5f %.5f\n", m_perfectHitstop, m_boltLife, m_boltCrawlSec, m_boltWidth, m_boltIntensity, m_perfectSideShake, m_boltVolume);	// PERFECT: ヒットストップ秒 / 雷の秒 / 這う秒 / 太さ m / 明るさ
	fprintf(fp, "coldstun2 %.5f %.5f %.5f %.5f %.5f %.5f\n", m_coldStunSec, m_coldStunKick, m_coldStunThrow, m_coldStunBack, m_coldStunRaise, m_coldStunSide);	// 冷打の弾かれ: 秒 / 跳ね返り倍 / 放り上げ rad / 手前 m / 持ち上げ m / 横揺れ
	fprintf(fp, "dwarf %.5f\n", m_dwarfYaw);
	fprintf(fp, "dwarfPose %.5f %.5f %.5f\n", m_titleTempo, m_titleFitWindow, m_fpArmSize);
	fprintf(fp, "dwarfTools %.5f %.5f %.5f %.5f %.5f\n", m_dwarfHammerRoll, m_dwarfTongsOff[0], m_dwarfTongsOff[1], m_dwarfTongsOff[2], m_dwarfTitleYaw);	// タイトルの鎚の向き(rad), 火钳の左腿の点(m), 鉄を避けて回る角(rad)
	fprintf(fp, "dwarfGripIK %.5f %.5f %.5f %.5f\n", m_dwarfGripBlend, m_dwarfGripTwistShare, m_dwarfGripPoleWeight, m_dwarfGripElbowDown);	// タイトルの正しい握り: 寄せる割合, ねじれの前腕の割合, 肘を回す重さ, 肘を下げる強さ(2026-12-05)
	for (int i = 0; i < TITLE_SHOTS; ++i)	// タイトルの鏡頭: カメラ始め/終わり, 見る所始め/終わり(右・上・手前 m), 長さ(秒)
	{
		const TitleShot& s = m_titleShots[i];
		fprintf(fp, "titleshot %d %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f\n", i,
			s.eye0[0], s.eye0[1], s.eye0[2], s.eye1[0], s.eye1[1], s.eye1[2],
			s.look0[0], s.look0[1], s.look0[2], s.look1[0], s.look1[1], s.look1[2], s.sec);
	}
	fprintf(fp, "titleshotfade %.5f\n", m_titleShotFade);	// 鏡頭の切り替えで黒くなる時間(秒)
	fprintf(fp, "introfade %.5f\n", m_introFadeSec);	// 開始・終了の過場で黒くなる時間(秒)
	fprintf(fp, "dwarfresult %.5f %.5f\n", m_dwarfResultScreen[0], m_dwarfResultScreen[1]);	// 結算の矮人: 足元を置く画面の位置(x, y)
	fprintf(fp, "opening %d %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f\n", m_openingOn ? 1 : 0, m_openStart[0], m_openStart[1],
	        m_openDoorFront, m_openInside, m_openSpeedScale, m_openBlackSec, m_openFadeInSec, m_openCrowAt, m_openEndFadeSec, m_openSunTime);	// 開場(2026-12-18): 流すか / 歩き出す点(外・横 m) / 扉の前 / 中へ / 速さの倍率 / 黒 / 明ける / 鶏 / 終わりの黒(秒) / 時刻
	for (int i = 0; i < OPENING_SHOTS; ++i)	// 開場の鏡頭: カメラ始め/終わり, 見る所始め/終わり(横・上・外 m), 長さ(秒), 矮人を見るか
	{
		const OpeningShot& s = m_openShots[i];
		fprintf(fp, "openshot %d %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %d\n", i,
			s.eye0[0], s.eye0[1], s.eye0[2], s.eye1[0], s.eye1[1], s.eye1[2],
			s.look0[0], s.look0[1], s.look0[2], s.look1[0], s.look1[1], s.look1[2], s.sec, s.lookDwarf ? 1 : 0);
	}
	fprintf(fp, "cutfocus %.5f\n", m_focusTimeScale);	// 試し切りで集中している間の世界の速さ
	fprintf(fp, "cutsway %.5f %.5f\n", m_cutParams.sway.stiffness, m_cutParams.sway.damping);	// 藁人形の揺れ(ばね k, 減衰 c)
	fprintf(fp, "swordhold %.5f %.5f %.5f %.5f %.5f %.5f %.5f\n", m_holdHand.x, m_holdHand.y, m_holdHand.z,
	        m_holdDir.x, m_holdDir.y, m_holdDir.z, m_holdRollDeg);	// 剣の構え(前/右/上, 向きの重み, ねじり。2026-10-29)
	fprintf(fp, "swordwind %.5f %.5f %.5f %.5f %.5f\n", m_windHand.x, m_windHand.y, m_windHand.z, m_windDeg, m_hiltSeat);	// 振りかぶり(手の位置, 刃の角度) + 柄の差し込み(2026-10-29)
	fprintf(fp, "grindspread %.5f\n", m_forging.grindSpread);	// 研ぎが当たった所から広がる幅(2026-10-26)
	fprintf(fp, "grindauto %.5f\n", m_grindAutoFinish);	// この割合まで研いだら残りは自動で仕上がる(2026-11-21)
	fprintf(fp, "grindlook2 %.5f %.5f %.5f %.5f %.5f %.5f\n", m_grindUngroundTint, m_grindUngroundRough, m_grindPolishRough, m_grindThick, m_grindWave, m_grindTipRound);	// 研ぎの見た目(2026-12-13)

	fclose(fp);
}

//------------------------------------------------------------------------------------
//  可調値の「アドレス表」= 全 tunable を1箇所だけ列挙する。
//  Save/Load はキー文字列と対で書くので別物。ここは Snapshot/Restore 用に
//  「メモリ上の値そのもの」を順序どおり往復コピーするための一覧。
//  ※CAM_SHAKE_AMP / HAMMER_RECOIL_* はこの .cpp の file-static なので、
//    この関数を同じ .cpp に置くことでアドレスが取れる(他ファイルからは不可)。
//------------------------------------------------------------------------------------
void SceneForge::TuningRefs(std::vector<float*>& out)
{
	float* r[] = {
		// -- Hammer --
		&m_hammer.restLift, &m_hammerScale,
		&m_hammerRot[0], &m_hammerRot[1], &m_hammerRot[2],
		&m_hammer.stiffness, &m_hammer.damping, &m_hammer.mass,
		&m_hammer.swingSpeedMin, &m_hammer.swingSpeedGain, &m_hammer.swingAccel,
		&m_hammer.restitutionHot, &m_hammer.restitutionCold, &m_hammer.restitutionAnvil, &m_hammer.restitutionColdHit,
		&HAMMER_RECOIL_BACK, &HAMMER_RECOIL_TILT, &m_hammer.chargeRaise,
		// -- Camera (organic feel) --
		&CAM_SHAKE_AMP, &m_coldBuzzAmp, &m_coldBuzzHz, &m_coldBuzzTime, &m_camBreathAmp, &m_camBreathSpeed,
		&m_camTremorAmp, &m_camTremorSpeed, &m_camTremorRamp, &m_camLookNoise,
		// -- Aim & follow --
		&m_aimSens, &m_hammerFollow,
		// -- Camera (view / follow) --
		&m_anvilIronYaw, &m_anvilViewSkew, &m_anvilViewDist,
		&m_camFov, &m_ironSlideRate,
		// -- Title camera --
		&m_titleCamPos[0], &m_titleCamPos[1], &m_titleCamPos[2],
		&m_titleCamLook[0], &m_titleCamLook[1], &m_titleCamLook[2], &m_logoFadeTime,
		// -- Carry (tongs) --
		&m_gripOff[0], &m_gripOff[1], &m_gripOff[2], &m_carryYaw, &m_carryPitch, &m_gripAlong,
		&m_tongsBase[0], &m_tongsBase[1], &m_tongsBase[2], &m_tongsScale, &m_vmSwayLambda,
		&m_carrySpeedMul, &m_bobAmp, &m_bobSideAmp, &m_bobPerMeter,
		&m_hipOff[0], &m_hipOff[1], &m_hipOff[2],
		// -- Weapon align --
		&m_wpYaw, &m_wpPitch, &m_wpRoll, &m_wpScale,
		&m_wpOff[0], &m_wpOff[1], &m_wpOff[2],
		// -- Flip --
		&m_flipTurnSec, &m_tongsLean, &m_gripDolly, &m_gripLambda,
		&m_hammerStowOff[0], &m_hammerStowOff[1], &m_hammerStowOff[2], &m_hammerStowTilt,
		// -- Station transition --
		&m_transSpeed, &m_exitStepBack, &m_lookPad,
		// -- Stations (hearth / grindstone / trough) --
		&m_stationCamDist, &m_stationLookLift,
		&m_hearthLift, &m_grindLift, &m_troughHover,
		&m_wheel.pedalImpulse, &m_wheel.maxSpeed, &m_wheel.friction, &m_wheel.bladeDrag, &m_grindSens,
		&m_forging.strikesPerFace, &m_grindViewYaw, &m_forging.grindSecondsPerSide, &m_forging.strikeSpread,
		&m_impactFlashTime, &m_impactFlashHeat, &m_impactFlashSpread,
		&m_wpHotGain, &m_wpHotReflect, &m_wpHotTint, &m_wpHotEmisMin,
		&m_scaleTiling, &m_scaleSoft, &m_scaleOpacity, &m_scaleGlow, &m_scaleStart, &m_scaleHoldMax,
		// -- Sequence feel / hearth insert --
		&m_seqHandLag, &m_seqArcLift, &m_seqTimeJitter, &m_seqArcJitter, &m_hearthYaw, &m_hearthTipSide, &m_hearthTipDepth,
		&m_carryAvoidMaxRaise, &m_carryAvoidMargin, &m_carryAvoidLambda, &m_carryAvoidMaxPull,
		// -- F5 pacing (flip beats / sequence speed / station move / walk / cut strength) --
		&m_flipTongsOutTime, &m_flipGripTime, &m_flipPutBackTime, &m_seqTimeScale, &m_transMinTime, &m_transMaxTime,
		&m_walkSpeed, &m_cutParams.woundOpen, &m_cutStuckSec, &m_cutPullSec, &m_cutHitstopCut, &m_cutHitstopStuck, &m_focusTimeScale, &m_swordBobPerMeter, &m_grindSparkOff.x, &m_grindSparkOff.y, &m_grindSparkOff.z, &m_cutParams.sway.stiffness, &m_cutParams.sway.damping, 
		&m_holdHand.x, &m_holdHand.y, &m_holdHand.z, &m_holdDir.x, &m_holdDir.y, &m_holdDir.z, &m_holdRollDeg,
		&m_windHand.x, &m_windHand.y, &m_windHand.z, &m_windDeg, &m_hiltSeat,
		&m_forging.grindSpread, &m_grindAutoFinish,
		&m_grindUngroundTint, &m_grindUngroundRough, &m_grindPolishRough, &m_grindThick, &m_grindWave, &m_grindTipRound,
		&m_cutFeel[0], &m_cutFeel[1], &m_cutFeel[2], &m_cutFeel[3],
		&m_strikeFeel[0].shake, &m_strikeFeel[0].rumble, &m_strikeFeel[0].sparks, &m_strikeFeel[0].volume,
		&m_strikeFeel[1].shake, &m_strikeFeel[1].rumble, &m_strikeFeel[1].sparks, &m_strikeFeel[1].volume,
		&m_strikeFeel[2].shake, &m_strikeFeel[2].rumble, &m_strikeFeel[2].sparks, &m_strikeFeel[2].volume,
		&m_perfectHitstop, &m_boltLife, &m_boltCrawlSec, &m_boltWidth, &m_boltIntensity, &m_perfectSideShake, &m_boltVolume,
		&m_coldStunSec, &m_coldStunKick, &m_coldStunThrow, &m_coldStunBack, &m_coldStunRaise, &m_coldStunSide,
	};
	out.assign(r, r + _countof(r));
}

void SceneForge::SnapshotTuning()	// 現在値 → m_tuneStartup(起動時の姿を記録)
{
	std::vector<float*> refs; TuningRefs(refs);
	m_tuneStartup.resize(refs.size());
	for (size_t i = 0; i < refs.size(); ++i) m_tuneStartup[i] = *refs[i];
}

void SceneForge::RestoreTuning()	// m_tuneStartup → 現在値(一発で起動時へ戻す)
{
	if (m_tuneStartup.empty()) return;	// まだ Snapshot していなければ何もしない
	std::vector<float*> refs; TuningRefs(refs);
	for (size_t i = 0; i < refs.size() && i < m_tuneStartup.size(); ++i)
		*refs[i] = m_tuneStartup[i];
}

void SceneForge::LoadTuning()
{
	FILE* fp = nullptr;
	if (fopen_s(&fp, kTuningPath, "r") != 0 || !fp) return;	// 無ければ header の既定のまま

	char line[256];
	while (fgets(line, sizeof(line), fp))
	{
		char key[32];
		if (sscanf_s(line, "%31s", key, (unsigned)_countof(key)) != 1) continue;
		const char* v = line + strlen(key);	// キーの後ろ(数値部)

		if      (strcmp(key, "restlift")   == 0) sscanf_s(v, "%f", &m_hammer.restLift);
		else if (strcmp(key, "hscale")     == 0) sscanf_s(v, "%f", &m_hammerScale);
		else if (strcmp(key, "hrot")       == 0) sscanf_s(v, "%f %f %f", &m_hammerRot[0], &m_hammerRot[1], &m_hammerRot[2]);
		else if (strcmp(key, "stiffness")  == 0) sscanf_s(v, "%f", &m_hammer.stiffness);
		else if (strcmp(key, "damping")    == 0) sscanf_s(v, "%f", &m_hammer.damping);
		else if (strcmp(key, "mass")       == 0) sscanf_s(v, "%f", &m_hammer.mass);
		else if (strcmp(key, "hammerswing") == 0) sscanf_s(v, "%f %f %f", &m_hammer.swingSpeedMin, &m_hammer.swingSpeedGain, &m_hammer.swingAccel);
		else if (strcmp(key, "restitution") == 0) sscanf_s(v, "%f %f %f", &m_hammer.restitutionHot, &m_hammer.restitutionCold, &m_hammer.restitutionAnvil);
		else if (strcmp(key, "recoilback") == 0) sscanf_s(v, "%f", &HAMMER_RECOIL_BACK);
		else if (strcmp(key, "recoiltilt") == 0) sscanf_s(v, "%f", &HAMMER_RECOIL_TILT);
		else if (strcmp(key, "chargeraise")== 0) sscanf_s(v, "%f", &m_hammer.chargeRaise);
		else if (strcmp(key, "camshake")   == 0) sscanf_s(v, "%f", &CAM_SHAKE_AMP);
		else if (strcmp(key, "coldbuzz")   == 0) sscanf_s(v, "%f %f %f %f", &m_coldBuzzAmp, &m_coldBuzzHz, &m_coldBuzzTime, &m_hammer.restitutionColdHit);
		else if (strcmp(key, "breathamp")  == 0) sscanf_s(v, "%f", &m_camBreathAmp);
		else if (strcmp(key, "breathspd")  == 0) sscanf_s(v, "%f", &m_camBreathSpeed);
		else if (strcmp(key, "tremoramp")  == 0) sscanf_s(v, "%f", &m_camTremorAmp);
		else if (strcmp(key, "tremorspd")  == 0) sscanf_s(v, "%f", &m_camTremorSpeed);
		else if (strcmp(key, "tremorramp") == 0) sscanf_s(v, "%f", &m_camTremorRamp);
		else if (strcmp(key, "looknoise")  == 0) sscanf_s(v, "%f", &m_camLookNoise);
		else if (strcmp(key, "aimsens")    == 0) sscanf_s(v, "%f", &m_aimSens);
		else if (strcmp(key, "hfollow")    == 0) sscanf_s(v, "%f", &m_hammerFollow);
		else if (strcmp(key, "walkfloor") == 0) sscanf_s(v, "%f", &m_walkFloorY);
		else if (strcmp(key, "titlecampos")  == 0) sscanf_s(v, "%f %f %f", &m_titleCamPos[0],  &m_titleCamPos[1],  &m_titleCamPos[2]);
		else if (strcmp(key, "titlecamlook") == 0) sscanf_s(v, "%f %f %f", &m_titleCamLook[0], &m_titleCamLook[1], &m_titleCamLook[2]);
		else if (strcmp(key, "logofade")     == 0) sscanf_s(v, "%f", &m_logoFadeTime);
		else if (strcmp(key, "viewgrip")     == 0) sscanf_s(v, "%f %f %f", &m_gripOff[0], &m_gripOff[1], &m_gripOff[2]);
		else if (strcmp(key, "viewiron")     == 0) sscanf_s(v, "%f %f %f", &m_carryYaw, &m_carryPitch, &m_gripAlong);
		else if (strcmp(key, "tongsbase")    == 0) sscanf_s(v, "%f %f %f", &m_tongsBase[0], &m_tongsBase[1], &m_tongsBase[2]);
		else if (strcmp(key, "tongsscale")   == 0) sscanf_s(v, "%f", &m_tongsScale);
		else if (strcmp(key, "vmsway")       == 0) sscanf_s(v, "%f", &m_vmSwayLambda);
		else if (strcmp(key, "carrywalk")    == 0) sscanf_s(v, "%f %f %f %f", &m_carrySpeedMul, &m_bobAmp, &m_bobSideAmp, &m_bobPerMeter);
		else if (strcmp(key, "hipoff")       == 0) sscanf_s(v, "%f %f %f", &m_hipOff[0], &m_hipOff[1], &m_hipOff[2]);
		else if (strcmp(key, "anvilcam")   == 0) sscanf_s(v, "%f %f %f", &m_anvilIronYaw, &m_anvilViewSkew, &m_anvilViewDist);
		else if (strcmp(key, "camfov")     == 0) sscanf_s(v, "%f", &m_camFov);
		else if (strcmp(key, "ironslide")  == 0) sscanf_s(v, "%f", &m_ironSlideRate);
		else if (strcmp(key, "wpyaw")      == 0) sscanf_s(v, "%f", &m_wpYaw);
		else if (strcmp(key, "wppitch")    == 0) sscanf_s(v, "%f", &m_wpPitch);
		else if (strcmp(key, "wproll")     == 0) sscanf_s(v, "%f", &m_wpRoll);
		else if (strcmp(key, "wpscale")    == 0) sscanf_s(v, "%f", &m_wpScale);
		else if (strcmp(key, "wpoff")      == 0) sscanf_s(v, "%f %f %f", &m_wpOff[0], &m_wpOff[1], &m_wpOff[2]);
		else if (strcmp(key, "flipturn")   == 0) sscanf_s(v, "%f", &m_flipTurnSec);	// 旧 flipsens(マウスで回す感度)は操作の変更で廃止=読まない
		else if (strcmp(key, "tongslean")  == 0) sscanf_s(v, "%f", &m_tongsLean);
		else if (strcmp(key, "gripdolly")  == 0) sscanf_s(v, "%f", &m_gripDolly);
		else if (strcmp(key, "griplambda") == 0) sscanf_s(v, "%f", &m_gripLambda);
		else if (strcmp(key, "stowoff")    == 0) sscanf_s(v, "%f %f %f", &m_hammerStowOff[0], &m_hammerStowOff[1], &m_hammerStowOff[2]);
		else if (strcmp(key, "stowtilt")   == 0) sscanf_s(v, "%f", &m_hammerStowTilt);
		else if (strcmp(key, "transspeed") == 0) sscanf_s(v, "%f", &m_transSpeed);
		else if (strcmp(key, "exitstep")   == 0) sscanf_s(v, "%f", &m_exitStepBack);
		else if (strcmp(key, "lookpad")    == 0) sscanf_s(v, "%f", &m_lookPad);
		else if (strcmp(key, "stationview") == 0) sscanf_s(v, "%f %f", &m_stationCamDist, &m_stationLookLift);
		else if (strcmp(key, "bladelift")  == 0) sscanf_s(v, "%f %f %f", &m_hearthLift, &m_grindLift, &m_troughHover);
		else if (strcmp(key, "wheel")      == 0) sscanf_s(v, "%f %f %f %f", &m_wheel.pedalImpulse, &m_wheel.maxSpeed, &m_wheel.friction, &m_wheel.bladeDrag);
		else if (strcmp(key, "grindsens")  == 0) sscanf_s(v, "%f", &m_grindSens);
		else if (strcmp(key, "grindwork")    == 0) sscanf_s(v, "%f", &m_forging.grindSecondsPerSide);	// 旧形式の2つ目(当たる幅)は区域研ぎで不要になったので読まない
		else if (strcmp(key, "forgestrikes") == 0) sscanf_s(v, "%f", &m_forging.strikesPerFace);	// 旧 forgework(倍率)は意味が変わったので読まない
		else if (strcmp(key, "strikespread") == 0) sscanf_s(v, "%f", &m_forging.strikeSpread);
		else if (strcmp(key, "impactflash")  == 0) sscanf_s(v, "%f %f %f", &m_impactFlashTime, &m_impactFlashHeat, &m_impactFlashSpread);
		else if (strcmp(key, "grindview")  == 0) sscanf_s(v, "%f", &m_grindViewYaw);
		else if (strcmp(key, "carryavoid") == 0) sscanf_s(v, "%f %f %f %f", &m_carryAvoidMaxRaise, &m_carryAvoidMargin, &m_carryAvoidLambda, &m_carryAvoidMaxPull);	// 旧ファイル(3つ)は引き寄せが既定のまま
		else if (strcmp(key, "seqfeel")    == 0) sscanf_s(v, "%f %f %f %f", &m_seqHandLag, &m_seqArcLift, &m_seqTimeJitter, &m_seqArcJitter);
		else if (strcmp(key, "hearthlay")  == 0) sscanf_s(v, "%f %f %f", &m_hearthYaw, &m_hearthTipSide, &m_hearthTipDepth);
		else if (strcmp(key, "hammerbelt") == 0) sscanf_s(v, "%f %f %f %f", &m_hammerHipOff[0], &m_hammerHipOff[1], &m_hammerHipOff[2], &m_hammerHipYaw);	// 旧 hammerhip(構えの回転)は意味が変わったので読まない
		else if (strcmp(key, "playtesttimer") == 0) { int on = 0; sscanf_s(v, "%d", &on); m_showPlaytestTimer = (on != 0); }
		else if (strcmp(key, "stationfront") == 0) { int h = 0, t = 0; sscanf_s(v, "%d %d", &h, &t); m_hearthFrontFlip = (h != 0); m_troughFrontFlip = (t != 0); }
		else if (strcmp(key, "hotsteel")   == 0) { float unused[3]; sscanf_s(v, "%f %f %f %f", &unused[0], &unused[1], &unused[2], &m_wpHotGain); }	// 旧形式: 前3つ(背光面の明るさ/縁)は 2026-10-16 に廃止
		else if (strcmp(key, "hotsteel2")  == 0) sscanf_s(v, "%f %f %f %f", &m_wpHotGain, &m_wpHotReflect, &m_wpHotTint, &m_wpHotEmisMin);	// 旧形式(2つ)は残りが既定のまま
		else if (strcmp(key, "forgescale") == 0) sscanf_s(v, "%f %f %f %f %f %f", &m_scaleTiling, &m_scaleSoft, &m_scaleOpacity, &m_scaleGlow, &m_scaleStart, &m_scaleHoldMax);	// 足りない旧ファイルは残りが既定のまま
		else if (strcmp(key, "cuttarget")  == 0) sscanf_s(v, "%f %f %f", &m_cutPosXZ[0], &m_cutPosXZ[1], &m_cutYaw);
		else if (strcmp(key, "cutphys")    == 0) sscanf_s(v, "%f %f %f %f", &m_cutParams.physics.restitution, &m_cutParams.physics.friction, &m_cutParams.pushSpeed, &m_cutParams.sepSpeed);
		else if (strcmp(key, "fliptimes")  == 0) sscanf_s(v, "%f %f %f", &m_flipTongsOutTime, &m_flipGripTime, &m_flipPutBackTime);
		else if (strcmp(key, "seqspeed")   == 0) sscanf_s(v, "%f", &m_seqTimeScale);
		else if (strcmp(key, "transtime")  == 0) sscanf_s(v, "%f %f", &m_transMinTime, &m_transMaxTime);
		else if (strcmp(key, "walkspeed")  == 0) sscanf_s(v, "%f", &m_walkSpeed);
		else if (strcmp(key, "swordbob")   == 0) sscanf_s(v, "%f", &m_swordBobPerMeter);
		else if (strcmp(key, "grindspark") == 0) sscanf_s(v, "%f %f %f", &m_grindSparkOff.x, &m_grindSparkOff.y, &m_grindSparkOff.z);
		else if (strcmp(key, "cutwound")   == 0) sscanf_s(v, "%f %f %f", &m_cutParams.woundOpen, &m_cutStuckSec, &m_cutPullSec);
		else if (strcmp(key, "cuthitstop") == 0) sscanf_s(v, "%f %f", &m_cutHitstopCut, &m_cutHitstopStuck);
		else if (strcmp(key, "cutfeel") == 0) sscanf_s(v, "%f %f %f %f", &m_cutFeel[0], &m_cutFeel[1], &m_cutFeel[2], &m_cutFeel[3]);
		else if (strcmp(key, "strikefeel") == 0)
		{
			int t = -1; StrikeFeel f = {};
			if (sscanf_s(v, "%d %f %f %f %f", &t, &f.shake, &f.rumble, &f.sparks, &f.volume) == 5 && t >= 0 && t < TIER_COUNT) m_strikeFeel[t] = f;
		}
		else if (strcmp(key, "perfectfx") == 0) sscanf_s(v, "%f %f %f %f %f %f %f", &m_perfectHitstop, &m_boltLife, &m_boltCrawlSec, &m_boltWidth, &m_boltIntensity, &m_perfectSideShake, &m_boltVolume);	// 6つ目(横揺れ)は 12-16 に追加。古い行は5つ = 既定のまま
		else if (strcmp(key, "coldstun2") == 0) sscanf_s(v, "%f %f %f %f %f %f", &m_coldStunSec, &m_coldStunKick, &m_coldStunThrow, &m_coldStunBack, &m_coldStunRaise, &m_coldStunSide);
		else if (strcmp(key, "cutfocus")   == 0) sscanf_s(v, "%f", &m_focusTimeScale);
		else if (strcmp(key, "dwarf") == 0) sscanf_s(v, "%f", &m_dwarfYaw);
		else if (strcmp(key, "dwarfresult") == 0) sscanf_s(v, "%f %f", &m_dwarfResultScreen[0], &m_dwarfResultScreen[1]);
		else if (strcmp(key, "dwarfPose") == 0)
		{
			float tempo, window, size;
			if (sscanf_s(v, "%f %f %f", &tempo, &window, &size) == 3 && tempo > 0 && window > 0 && size > 0)
			{ m_titleTempo = tempo; m_titleFitWindow = window; m_fpArmSize = size; }
		}
		else if (strcmp(key, "dwarfTools") == 0) sscanf_s(v, "%f %f %f %f %f", &m_dwarfHammerRoll, &m_dwarfTongsOff[0], &m_dwarfTongsOff[1], &m_dwarfTongsOff[2], &m_dwarfTitleYaw);
		else if (strcmp(key, "dwarfGripIK") == 0) sscanf_s(v, "%f %f %f %f", &m_dwarfGripBlend, &m_dwarfGripTwistShare, &m_dwarfGripPoleWeight, &m_dwarfGripElbowDown);
		else if (strcmp(key, "titleshot") == 0)
		{
			int i; float f[13];
			if (sscanf_s(v, "%d %f %f %f %f %f %f %f %f %f %f %f %f %f", &i, &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6],
			             &f[7], &f[8], &f[9], &f[10], &f[11], &f[12]) == 14 && i >= 0 && i < TITLE_SHOTS)
			{
				TitleShot& s = m_titleShots[i];
				for (int k = 0; k < 3; ++k) { s.eye0[k] = f[k]; s.eye1[k] = f[3 + k]; s.look0[k] = f[6 + k]; s.look1[k] = f[9 + k]; }
				s.sec = f[12];
			}
		}
		else if (strcmp(key, "opening") == 0)
		{
			int on = 1;
			if (sscanf_s(v, "%d %f %f %f %f %f %f %f %f %f %f", &on, &m_openStart[0], &m_openStart[1], &m_openDoorFront, &m_openInside,
			             &m_openSpeedScale, &m_openBlackSec, &m_openFadeInSec, &m_openCrowAt, &m_openEndFadeSec, &m_openSunTime) >= 1)
				m_openingOn = (on != 0);
		}
		else if (strcmp(key, "openshot") == 0)
		{
			int i, look; float f[13];
			if (sscanf_s(v, "%d %f %f %f %f %f %f %f %f %f %f %f %f %f %d", &i, &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6],
			             &f[7], &f[8], &f[9], &f[10], &f[11], &f[12], &look) == 15 && i >= 0 && i < OPENING_SHOTS)
			{
				OpeningShot& s = m_openShots[i];
				for (int k = 0; k < 3; ++k) { s.eye0[k] = f[k]; s.eye1[k] = f[3 + k]; s.look0[k] = f[6 + k]; s.look1[k] = f[9 + k]; }
				s.sec = f[12];
				s.lookDwarf = (look != 0);
			}
		}
		else if (strcmp(key, "titleshotfade") == 0) sscanf_s(v, "%f", &m_titleShotFade);
		else if (strcmp(key, "introfade") == 0) sscanf_s(v, "%f", &m_introFadeSec);
		else if (strcmp(key, "cutsway")    == 0) sscanf_s(v, "%f %f", &m_cutParams.sway.stiffness, &m_cutParams.sway.damping);
		else if (strcmp(key, "swordhold")  == 0) sscanf_s(v, "%f %f %f %f %f %f %f", &m_holdHand.x, &m_holdHand.y, &m_holdHand.z, &m_holdDir.x, &m_holdDir.y, &m_holdDir.z, &m_holdRollDeg);
		else if (strcmp(key, "swordwind")  == 0) sscanf_s(v, "%f %f %f %f %f", &m_windHand.x, &m_windHand.y, &m_windHand.z, &m_windDeg, &m_hiltSeat);
		else if (strcmp(key, "grindspread") == 0) sscanf_s(v, "%f", &m_forging.grindSpread);
		else if (strcmp(key, "grindauto")   == 0) sscanf_s(v, "%f", &m_grindAutoFinish);
		else if (strcmp(key, "grindlook2")  == 0) sscanf_s(v, "%f %f %f %f %f %f", &m_grindUngroundTint, &m_grindUngroundRough, &m_grindPolishRough, &m_grindThick, &m_grindWave, &m_grindTipRound);
	}
	fclose(fp);
}

//--- 3D音の聞き手 = 今のカメラ。目の位置と視線の向きを毎フレーム Audio へ渡す
//    (振り向くと鳴っている音の左右も回る。front と up の直交化は Audio::SetListener 側でやる)
void SceneForge::UpdateListener()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;
	const XMFLOAT3 eye = cam->GetPos(), look = cam->GetLook(), up = cam->GetUp();
	Audio::SetListener(eye, XMFLOAT3(look.x - eye.x, look.y - eye.y, look.z - eye.z), up);
}
