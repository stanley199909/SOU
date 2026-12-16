// Part of SceneForge: 走動中の互動(インタラクト)。
// This file carries a UTF-8 BOM so the Japanese comments compile correctly under MSVC.
//
// 「E」提示が出る条件 = ①範囲 かつ ②視線(Detroit: Become Human 等の互動提示と同じ考え方)。
//   ①範囲 : 玩家の足元が「互動範囲の箱」の中。箱=物件のワールドAABBを水平に reach だけ広げたもの。
//            物理の衝突(押し返し)は不要な「重なり判定(トリガー)」だけなので、衝突システムとは独立。
//   ②視線 : 目線の射線が物件の箱に当たる。鍛造の照準と同じ AimSystem::Raycast(スラブ法)を再利用。
//            角度(内積)で判定するより、物件の「大きさ」がそのまま効く=大きい物は狙いやすく小さい物は正確に。
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "CameraBase.h"
#include "Geometory.h"
#include "DebugUI.h"
#include "AimSystem.h"
#include "Lerp.h"
#include "imgui.h"
#include "Audio.h"		// 扉の音
#include "Texture.h"
#include "TextureCache.h"	// キーの絵
#include <cfloat>
#include <cmath>

using namespace DirectX;

//--- 互動できる物件の表(データ)。新しい互動は1行足す+DoInteract に行為を書くだけ。
//    reach(単位) = 物件の箱の縁から水平にどこまで離れても手が届くか。
const SceneForge::Interactable SceneForge::INTERACTABLES[] = {
	{ "StAnvil",  SceneForge::InteractAction::EnterStation, Station::Anvil,      1.0f },	// 金床 → 鍛打
	{ "StForge",  SceneForge::InteractAction::EnterStation, Station::Hearth,     1.0f },	// 炉 → 加熱(いつでも再加熱できる)
	{ "StGrind",  SceneForge::InteractAction::EnterStation, Station::Grindstone, 0.9f },	// 砥石 → 研磨
	{ "StTrough", SceneForge::InteractAction::EnterStation, Station::Trough,     1.0f },	// 水槽 → 淬火
	{ SceneForge::CUT_TARGET_KEY, SceneForge::InteractAction::EnterStation, Station::TestCut, 1.2f },	// 藁人形 → 試し切り(道具ではない: 箱は一列の藁人形 CutRowBox から)
	{ SceneForge::IRON_KEY,  SceneForge::InteractAction::GripIron,   Station::Anvil, 1.2f },	// 置いてある鉄 → 火钳で掴んで運ぶ(station は使わない)
	// 裏口の扉 → 開閉(station は使わない)。reach は他より長い: 壁が厚く(約 1.07)扉は壁の穴の奥(室内の壁面から約 0.86)に
	//   嵌まっている。1.0 だと室内の壁の前に立った足(壁から半径 0.3 離れる)が範囲に約 0.16 届かず、
	//   戸口の穴へ踏み込まないと E が効かなかった(2026-10-23 試遊「押しても開かない時がある」)。
	{ CottageDoor::DOOR_KEY, SceneForge::InteractAction::ToggleDoor, Station::Anvil, 1.8f },
};
const int SceneForge::NUM_INTERACTABLES = _countof(SceneForge::INTERACTABLES);

//--- 工位を表す道具のキー = 互動の表で「その工位に入る」行の物件(表が正。道具を差し替えても表だけ直せばよい)。
const char* SceneForge::StationPropKey(Station s) const
{
	for (const Interactable& it : INTERACTABLES)
		if (it.action == InteractAction::EnterStation && it.station == s) return it.propKey;
	return nullptr;
}

//--- モデル空間AABBの8隅を world で運び、その外接箱(ワールドAABB)を取る。
static bool TransformAABB(const XMFLOAT3& lmn, const XMFLOAT3& lmx, const XMMATRIX& world, XMFLOAT3& mn, XMFLOAT3& mx)
{
	mn = XMFLOAT3( FLT_MAX,  FLT_MAX,  FLT_MAX);
	mx = XMFLOAT3(-FLT_MAX, -FLT_MAX, -FLT_MAX);
	for (int i = 0; i < 8; ++i)
	{
		XMFLOAT3 c((i & 1) ? lmx.x : lmn.x, (i & 2) ? lmx.y : lmn.y, (i & 4) ? lmx.z : lmn.z);
		XMFLOAT3 w; XMStoreFloat3(&w, XMVector3TransformCoord(XMLoadFloat3(&c), world));
		mn.x = fminf(mn.x, w.x); mn.y = fminf(mn.y, w.y); mn.z = fminf(mn.z, w.z);
		mx.x = fmaxf(mx.x, w.x); mx.y = fmaxf(mx.y, w.y); mx.z = fmaxf(mx.z, w.z);
	}
	return mn.x <= mx.x;
}

//--- プロップのワールドAABB。
bool SceneForge::PropWorldBox(Prop& p, XMFLOAT3& mn, XMFLOAT3& mx)
{
	return TransformAABB(p.aabbMin, p.aabbMax, PropWorld(p), mn, mx);
}

//--- 扉の中心(ワールド。今の角度の扉の箱の中心)= 扉の音の声源
XMFLOAT3 SceneForge::DoorCenter()
{
	Model* door = GetObj<Model>(CottageDoor::DOOR_KEY);
	XMFLOAT3 lmn, lmx;
	if (!door || !GetProp(CottageDoor::HOUSE_KEY)) return XMFLOAT3(0, 0, 0);
	door->GetLocalAABB(lmn, lmx);
	XMFLOAT3 c;
	XMStoreFloat3(&c, XMVector3TransformCoord(XMVectorSet((lmn.x + lmx.x) * 0.5f, (lmn.y + lmx.y) * 0.5f, (lmn.z + lmx.z) * 0.5f, 1.0f), DoorWorld()));
	return c;
}

//--- 扉を開ける/閉め始める + その音(開ける / 閉める 2026-11-10)。閉まり切った時の「ドン」は UpdateDoorSound
void SceneForge::ToggleDoor()
{
	m_door.Toggle();
	if (m_door.IsOpen()) Audio::PlayAt(Audio::SE_DOOR_OPEN,  DoorCenter(), DOOR_OPEN_VOLUME);
	else                 Audio::PlayAt(Audio::SE_DOOR_CLOSE, DoorCenter(), DOOR_CLOSE_VOLUME);
}

//--- 扉が閉まり切った瞬間(角度が 0 に着いた)に「ドン」。毎フレーム扉の Update の後で
void SceneForge::UpdateDoorSound()
{
	const float angle = m_door.Angle();
	if (!m_door.IsOpen() && m_doorPrevAngle > 0.0f && angle <= 0.0f)
		Audio::PlayAt(Audio::SE_DOOR_THUD, DoorCenter(), DOOR_THUD_VOLUME);
	m_doorPrevAngle = angle;
}

//--- プロップのワールドAABBの中心(3D音の声源など「その道具の位置」が要る時)。キーが無ければ fallback
XMFLOAT3 SceneForge::PropCenter(const char* key, const XMFLOAT3& fallback)
{
	Prop* p = GetProp(key);
	XMFLOAT3 mn, mx;
	if (!p || !PropWorldBox(*p, mn, mx)) return fallback;
	return XMFLOAT3((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, (mn.z + mx.z) * 0.5f);
}

//--- 互動物件のワールドAABB。普通はプロップの箱。扉は家の部品(プロップではない)なので、
//    扉モデルの箱を「今の角度の扉の行列」で運ぶ=開いた扉は開いた位置で狙える。
bool SceneForge::InteractBox(const Interactable& it, XMFLOAT3& mn, XMFLOAT3& mx)
{
	if (it.action == InteractAction::ToggleDoor)
	{
		Model* door = GetObj<Model>(CottageDoor::DOOR_KEY);
		if (!door || !GetProp(CottageDoor::HOUSE_KEY)) return false;
		XMFLOAT3 lmn, lmx;
		door->GetLocalAABB(lmn, lmx);
		return TransformAABB(lmn, lmx, DoorWorld(), mn, mx);
	}
	if (it.action == InteractAction::GripIron)
	{
		// 鉄もプロップではない: 武器モデルの箱を「今置いてある所」の行列で運ぶ(描画/照準と同じ WeaponWorld)。
		if (!m_wpOk) return false;
		return TransformAABB(m_wpMin, m_wpMax, WeaponWorld(), mn, mx);
	}
	// 藁人形も道具ではない: 立っている部分の箱(切られると小さくなる)
	if (it.action == InteractAction::EnterStation && it.station == Station::TestCut)
		return CutRowBox(mn, mx);	// 一列の藁人形全体
	Prop* p = GetProp(it.propKey);
	if (!p || p->hidden) return false;
	return PropWorldBox(*p, mn, mx);
}

//--- 今この互動ができる状況か(物件ごとの前提条件)。
bool SceneForge::InteractEnabled(const Interactable& it) const
{
	switch (it.action)
	{
	case InteractAction::EnterStation:
		// 工位は工程では縛らない(玩家の自由)。E はいつでも押せる。ただし鉄がそこに無く、手にも持っていなければ
		// 入らずに鉄の在り処を言うだけ(DoInteract)。=縛るのは「工程」でなく「鉄が物理的にそこにあるか」。
		return true;
	case InteractAction::GripIron:
		return !m_carrying && !SwordInHand();		// 既に火钳で持っている / 柄を付けた剣を手に持っている → 掴む対象は無い
	case InteractAction::ToggleDoor:
		// 扉はいつでも開閉できる(回っている途中でも押し直せば引き返す)。
		return true;
	}
	return false;
}

//--- 視線が複数の箱に当たった時の優先度(大きい方が勝つ。同じなら手前)。
//    鉄は工位の箱の「中」に置かれている(炉の炭床、金床の上)ので、手前優先だけだと工位の箱に隠れて掴めない。
//    → 鉄に視線が当たっていれば鉄を優先する。
int SceneForge::InteractPriority(const Interactable& it) const
{
	return it.action == InteractAction::GripIron ? 1 : 0;
}

//--- 「E」の下に出す一言。押すと何が起きるかを言う(宏観の案内。KCD 未プレイの人でも流れが分かる様に)。
const char* SceneForge::PromptLabel(const Interactable& it) const
{
	switch (it.action)
	{
	case InteractAction::EnterStation:
		if (it.station == Station::TestCut)	// 藁人形: 手に持った剣で構える
			return SwordInHand() ? (const char*)u8"剣を構える" : (const char*)u8"剣はここに無い";
		if (m_carrying)             return (const char*)u8"ここに鉄を置く";
		if (m_workAt == it.station) return (const char*)u8"ここで作業する";
		return (const char*)u8"鉄はここに無い";
	case InteractAction::GripIron:   return (const char*)u8"火ばさみで鉄を掴む";
	case InteractAction::ToggleDoor: return m_door.IsOpen() ? (const char*)u8"扉を閉める" : (const char*)u8"扉を開ける";
	}
	return "";
}

//--- ①範囲 ②視線 の2判定で「今 E で互動できる物件」m_focus を決める。複数当たれば優先度が高い物、同じなら視線上で一番手前。
void SceneForge::UpdateInteract(float tick)
{
	// 「使う」(E/A: 工位・扉)と「掴む」(Q/X: 鉄)は別のキー=別々に一番を選ぶ。
	//   以前は同じキーで、視線の先が鉄か工位かで意味が変わった → 少し狙いがずれると鉄を掴むつもりが工位に入った(2026-10-15 試遊)
	int best = -1;
	int bestPri = -1;
	float bestT = FLT_MAX;
	XMFLOAT3 bestCenter(0, 0, 0);
	int grab = -1;
	float grabT = FLT_MAX;
	XMFLOAT3 grabCenter(0, 0, 0);

	if (m_state == GAME_PLAY && m_walkMode && !Transitioning() && !SequencePlaying())
	{
		// 目線の射線(ApplyWalkCamera と同じ規約で、玩家の状態から直接作る=カメラ適用順に依存しない)
		XMFLOAT3 foot = m_player.GetPosition();
		XMFLOAT3 eye(foot.x, foot.y + m_walkEyeH, foot.z);
		float cp = cosf(m_walkPitch), yaw = m_player.GetYaw();
		XMFLOAT3 fwd(sinf(yaw) * cp, sinf(m_walkPitch), cosf(yaw) * cp);

		for (int i = 0; i < NUM_INTERACTABLES; ++i)
		{
			const Interactable& it = INTERACTABLES[i];
			if (!InteractEnabled(it)) continue;
			XMFLOAT3 mn, mx;
			if (!InteractBox(it, mn, mx)) continue;

			// ① 範囲: 足元(XZ)が、物件の箱を水平に reach 広げた箱の中か(高さは問わない=床の上に立つ前提)
			bool inRange = foot.x >= mn.x - it.reach && foot.x <= mx.x + it.reach
			            && foot.z >= mn.z - it.reach && foot.z <= mx.z + it.reach;
			if (!inRange) continue;

			// ② 視線: 目線の射線が、少し膨らませた物件の箱に当たるか(区域1つ=箱1つの Raycast)
			XMFLOAT3 pmn(mn.x - m_lookPad, mn.y - m_lookPad, mn.z - m_lookPad);
			XMFLOAT3 pmx(mx.x + m_lookPad, mx.y + m_lookPad, mx.z + m_lookPad);
			AimSystem::Hit h = AimSystem::Raycast(eye, fwd, XMMatrixIdentity(), pmn, pmx, 1);
			if (!h.valid) continue;

			if (it.action == InteractAction::GripIron)	// 掴む方は別に選ぶ(一番手前の鉄)
			{
				if (h.t < grabT)
				{
					grabT = h.t;
					grab = i;
					grabCenter = XMFLOAT3((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, (mn.z + mx.z) * 0.5f);
				}
				continue;
			}

			const int pri = InteractPriority(it);
			if (pri > bestPri || (pri == bestPri && h.t < bestT))
			{
				bestPri = pri;
				bestT = h.t;
				best  = i;
				// 提示を出す点: 工位は「実際に作業する点」(炉=炭床 / 金床=砧面 / 砥石=輪の上 / 水槽=水面)。
				//   箱の中心だと、煙突の高い炉では中心が視界の上に外れて提示が見えなくなる。
				//   その他(火钳/扉)は箱の中心。
				if (it.action == InteractAction::EnterStation) bestCenter = StationBase(it.station);
				else if (it.action == InteractAction::ToggleDoor)	// 扉: 箱の中心は背の高い扉の真ん中 = 目線より上に出た(2026-12-16 審査会/ユーザー: 高すぎる) → 取っ手の高さ
					bestCenter = XMFLOAT3((mn.x + mx.x) * 0.5f, mn.y + DOOR_PROMPT_HEIGHT, (mn.z + mx.z) * 0.5f);
				else bestCenter = XMFLOAT3((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, (mn.z + mx.z) * 0.5f);
			}
		}
	}

	m_focus = best;
	if (best >= 0)	// 消える時は最後の位置/文言のままフェードアウト
	{
		m_promptPoint = bestCenter;
		m_promptLabel = PromptLabel(INTERACTABLES[best]);
	}
	m_promptAlpha = Lerp::Damp(m_promptAlpha, best >= 0 ? 1.0f : 0.0f, m_promptLambda, tick);
	m_player.SetCanInteract(best >= 0);			// Player::WantInteract の前提(両判定 true の時だけ E が効く)

	m_grabFocus = grab;
	if (grab >= 0) m_grabPromptPoint = grabCenter;	// 消える時は最後の位置のままフェードアウト
	m_grabPromptAlpha = Lerp::Damp(m_grabPromptAlpha, grab >= 0 ? 1.0f : 0.0f, m_promptLambda, tick);
}

//--- E を押された物件の行為。
void SceneForge::DoInteract(const Interactable& it)
{
	switch (it.action)
	{
	case InteractAction::EnterStation:
		// 鉄は瞬間移動しない:
		//   手に持っている     → 置く拍子表を演じ(Sequence.cpp)、終わったら置いて入る(RunSeqEnd)
		//   その工位に置いてある → そのまま入る
		//   別の所にある       → 入らない。鉄の在り処を言うだけ(玩家が自分で取りに行く。自動では動かない)
		// 砥石は鍛造が終わってから(研ぐのは形が出来た刃。ユーザー決定 2026-10-08: 鍛造中に研げてしまうのは誤り)
		if (it.station == Station::Grindstone && !StepReached(StepName::Grind))
		{
			Say((const char*)u8"まだ研げない。先に鍛造を終わらせる", IM_COL32(255, 200, 90, 255));
			break;
		}
		// 試し切りは焼き戻しまで済んでから(焼きの入っていない刃では斬れ味を確かめられない。砥石と同じ考え)。
		//   柄は試し切りの工程に入った時に付く(FitHilt)=ここへは剣を手に持って来る。E で立つ位置へ移って構える
		if (it.station == Station::TestCut)
		{
			if (!StepReached(StepName::TestCut))
			{
				Say((const char*)u8"まだ試し切りはできない。剣を仕上げてから", IM_COL32(255, 200, 90, 255));
				break;
			}
			if (SwordInHand()) BeginEnterStation(it.station);
			else               SayWhereIronIs();
			break;
		}
		if (m_carrying)                  PlaySequence(PutIronSequence(it.station), it.station);
		else if (m_workAt == it.station)  BeginEnterStation(it.station);
		else                              SayWhereIronIs();
		break;
	case InteractAction::GripIron:
		// 火钳を抜きつつ鉄を見る → 挟む → 持ち上げる(拍子表 Sequence.cpp)。終わった時に GripIron が呼ばれ、
		// 以後、鉄は手の前に付いて来る(Carry.cpp)
		PlaySequence(SEQ_GRIP_IRON, m_workAt);
		break;
	case InteractAction::ToggleDoor:
		// 開閉を切り替えるだけ。回転・衝突(扉の凸包)・提示の位置は m_door の角度に全部追従する。
		ToggleDoor();
		break;
	}
}

namespace
{
	// ワールドの点 → 画面の点(CPU 側の投影は転置しない行列 GetView(false)/GetProj(false))。カメラの後ろなら false
	bool ProjectToScreen(CameraBase* cam, const XMFLOAT3& p, ImVec2& out)
	{
		XMFLOAT4X4 v4 = cam->GetView(false), p4 = cam->GetProj(false);
		XMVECTOR clip = XMVector4Transform(XMVectorSet(p.x, p.y, p.z, 1.0f), XMLoadFloat4x4(&v4) * XMLoadFloat4x4(&p4));
		const float w = XMVectorGetW(clip);
		if (w <= 0.0f) return false;
		const ImVec2 disp = ImGui::GetIO().DisplaySize;	// 解像度非依存(画面比で配置)
		out = ImVec2(( XMVectorGetX(clip) / w * 0.5f + 0.5f) * disp.x, (-XMVectorGetY(clip) / w * 0.5f + 0.5f) * disp.y);
		return true;
	}

	// 丸いキーの印 + その下の一言(押すと何が起きるか)。見た目の寸法は画面の高さに対する比
	const float PROMPT_R_RATIO = 0.030f;	// 丸の半径
	void DrawKeyPrompt(ImDrawList* dl, ImVec2 c, float alpha, Action action, const char* label)
	{
		const ImVec2 disp = ImGui::GetIO().DisplaySize;
		const float LABEL_RATIO = 0.026f, LABEL_GAP = 0.010f;	// 一言の文字の高さ / 丸との間
		const float SHADOW_PX = 2.0f;							// キーの絵の影のずれ
		const float r = disp.y * PROMPT_R_RATIO;
		const int   a = (int)(255 * alpha);
		// 下の列(独白の欄・一言の目標・温度・操作)に掛からない様に、印と一言の下端がこの高さより下なら上へずらす
		//   (2026-12-10: 炉を見下ろすと「鉄はここに無い」の E が目標の文に重なっていた)
		const float BOTTOM_LIMIT_RATIO = 0.72f;	// 一言の暗がりの下端の上限(画面高さ比)= 独白の欄 0.75 の少し上
		const float LABEL_SCRIM_K      = 0.9f;	// 一言の下に広がる暗がりの高さ(文字の高さ比)= DrawSubtitleBox の SCRIM_PAD_Y_PER_TEXT
		const float bottom = c.y + r + disp.y * LABEL_GAP + disp.y * LABEL_RATIO * (1.0f + LABEL_SCRIM_K);
		if (bottom > disp.y * BOTTOM_LIMIT_RATIO) c.y -= bottom - disp.y * BOTTOM_LIMIT_RATIO;
		// キーの絵 = 他の案内と同じ Kenney Input Prompts の絵(2026-12-10。旧: 自前の暗い円 + キーの文字)。
		//   今の機器の絵になる(キーボード = E / パッド = A)。絵が無ければ前と同じ円 + 文字。
		const char* icon = InputPrompts::Icon(action);
		std::shared_ptr<Texture> tex = icon ? TextureCache::Get((std::string(icon) + ".png").c_str()) : nullptr;
		if (tex && tex->GetResource())
		{
			ImTextureID id = (ImTextureID)tex->GetResource();
			const ImVec2 p0(c.x - r, c.y - r), p1(c.x + r, c.y + r);
			dl->AddImage(id, ImVec2(p0.x + SHADOW_PX, p0.y + SHADOW_PX), ImVec2(p1.x + SHADOW_PX, p1.y + SHADOW_PX),
			             ImVec2(0, 0), ImVec2(1, 1), IM_COL32(0, 0, 0, (int)(a * 0.7f)));
			dl->AddImage(id, p0, p1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, a));
		}
		else
		{
			const float RING_RATIO = 0.004f, TEXT_RATIO = 0.034f;	// 外枠の太さ / キーの文字の高さ
			dl->AddCircleFilled(c, r, IM_COL32(15, 12, 10, (int)(a * 0.85f)));	// 暗い円盤
			dl->AddCircle(c, r, IM_COL32(240, 225, 200, a), 0, disp.y * RING_RATIO);	// 明るい外枠
			ImFont* f = DebugUI::FontBody() ? DebugUI::FontBody() : ImGui::GetFont();
			const float px = disp.y * TEXT_RATIO;
			const char* key = InputPrompts::ShortName(action);	// その動作に割り当てたキー/ボタンの1文字(今の機器)
			const ImVec2 ts = f->CalcTextSizeA(px, FLT_MAX, 0.0f, key);
			dl->AddText(f, px, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), IM_COL32(255, 200, 120, a), key);
		}
		if (!label || !label[0]) return;
		const float lpx = disp.y * LABEL_RATIO;
		ImFont* jp = DebugUI::FontJPFor(lpx);	// 文言は日本語(游明朝)。キーの文字だけ英字フォント
		const ImVec2 ls = jp->CalcTextSizeA(lpx, FLT_MAX, 0.0f, label);
		const ImVec2 lp(c.x - ls.x * 0.5f, c.y + r + disp.y * LABEL_GAP);
		DrawSubtitleBox(dl, lp.x, lp.y, lp.x + ls.x, lp.y + ls.y, lpx, alpha);	// 字幕の箱(明るい背景でも読める)
		DrawOutlinedText(dl, jp, lpx, lp.x, lp.y, IM_COL32(240, 225, 200, a), label);
	}
}

//--- 物件の上にキーの印を描く: 「使う」(E/A) と「掴む」(Q/X) は別々の印。
//    鉄は工位の上に置かれている(金床の砧面・炉の炭床)ので、2つの印がほぼ同じ所に出る → 重なる時は左右へ離す。
void SceneForge::DrawInteractPrompt()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImVec2 useP, grabP;
	const bool useOn  = m_promptAlpha     >= 0.01f && ProjectToScreen(cam, m_promptPoint, useP);
	const bool grabOn = m_grabPromptAlpha >= 0.01f && ProjectToScreen(cam, m_grabPromptPoint, grabP);
	const float OVERLAP_RADII = 4.0f;	// 2つの丸の中心がこれ(半径の倍数)より近いと重なって見える
	const float SPREAD_RADII  = 2.6f;	// 重なる時、それぞれを中点から左右へこれだけ離す(半径の倍数。下の一言も重ならない幅)
	const float r = disp.y * PROMPT_R_RATIO;
	if (useOn && grabOn && fabsf(useP.x - grabP.x) < r * OVERLAP_RADII && fabsf(useP.y - grabP.y) < r * OVERLAP_RADII)
	{
		const ImVec2 mid((useP.x + grabP.x) * 0.5f, (useP.y + grabP.y) * 0.5f);
		grabP = ImVec2(mid.x - r * SPREAD_RADII, mid.y);	// 掴む = 左
		useP  = ImVec2(mid.x + r * SPREAD_RADII, mid.y);	// 使う = 右
	}
	ImDrawList* dl = HudDrawList();
	if (useOn)  DrawKeyPrompt(dl, useP,  m_promptAlpha,     Action::Interact, m_promptLabel);
	if (grabOn) DrawKeyPrompt(dl, grabP, m_grabPromptAlpha, Action::Interact, (const char*)u8"火ばさみで鉄を掴む");	// 2026-11-27: 掴むも E
}

//--- F4「操作できる範囲」: 互動範囲の箱(①)を線で表示。
//    赤=今は互動できない状況(例: 火钳は鍛打工程だけ) / 灰=範囲外 / 緑=範囲内 / 黄=注視中(E が出ている)。
void SceneForge::DrawInteractBoxes()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;
	XMFLOAT4X4 id; XMStoreFloat4x4(&id, XMMatrixIdentity());
	Geometory::SetWorld(id);
	Geometory::SetView(cam->GetView());
	Geometory::SetProjection(cam->GetProj());

	XMFLOAT3 foot = m_player.GetPosition();
	for (int i = 0; i < NUM_INTERACTABLES; ++i)
	{
		const Interactable& it = INTERACTABLES[i];
		XMFLOAT3 mn, mx;
		if (!InteractBox(it, mn, mx)) continue;
		mn.x -= it.reach; mn.z -= it.reach; mx.x += it.reach; mx.z += it.reach;
		bool inRange = foot.x >= mn.x && foot.x <= mx.x && foot.z >= mn.z && foot.z <= mx.z;

		XMFLOAT4 col = !InteractEnabled(it) ? XMFLOAT4(1.0f, 0.25f, 0.2f, 1.0f)
		             : (i == m_focus || i == m_grabFocus) ? XMFLOAT4(1.0f, 0.9f, 0.2f, 1.0f)
		             : inRange                     ? XMFLOAT4(0.2f, 1.0f, 0.3f, 1.0f)
		                                           : XMFLOAT4(0.6f, 0.6f, 0.6f, 1.0f);
		Geometory::SetColor(col);
		mn.y = fminf(mn.y, foot.y);			// 範囲は足元で判定する=箱の底を足の高さまで下ろす(床の線が見える様に)
		for (int c = 0; c < 8; ++c)			// 12辺: 1ビットだけ違う隅同士を結ぶ
			for (int b = 1; b <= 4; b <<= 1)
				if (!(c & b))
				{
					int d = c | b;
					XMFLOAT3 pc((c & 1) ? mx.x : mn.x, (c & 2) ? mx.y : mn.y, (c & 4) ? mx.z : mn.z);
					XMFLOAT3 pd((d & 1) ? mx.x : mn.x, (d & 2) ? mx.y : mn.y, (d & 4) ? mx.z : mn.z);
					Geometory::AddLine(pc, pd);
				}
	}
	// 目線の射線(②視線の判定に使う線。UpdateInteract と同じ作り方)。白 = これが箱に当たれば E が出る
	if (m_walkMode)
	{
		const float GAZE_LEN = 4.0f;	// 描く長さ(単位)。互動の範囲より少し長ければ足りる
		const float cp = cosf(m_walkPitch), yaw = m_player.GetYaw();
		const XMFLOAT3 eye(foot.x, foot.y + m_walkEyeH, foot.z);
		// 目の位置から出すと画面の中心の1点にしか見えないので、目より少し下から平行に出す(線の先が狙っている所の少し下)
		const float GAZE_DROP = 0.3f;	// 単位
		const XMFLOAT3 from(eye.x, eye.y - GAZE_DROP, eye.z);
		const XMFLOAT3 to(from.x + sinf(yaw) * cp * GAZE_LEN, from.y + sinf(m_walkPitch) * GAZE_LEN, from.z + cosf(yaw) * cp * GAZE_LEN);
		Geometory::SetColor(XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f));
		Geometory::AddLine(from, to);
	}
	SetDepthTest(DEPTH_DISABLE);	// 壁越しに見える(床・壁と重なる線が隠れない様に)
	Geometory::DrawLines();
	SetDepthTest(DEPTH_ENABLE_WRITE_TEST);
}
