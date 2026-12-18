// Part of SceneForge: タイトル画面(ゲーム世界そのものを固定カメラで映す)。
// This file carries a UTF-8 BOM so the Japanese comments compile correctly under MSVC.
//
// ・舞台: 金床の上に熱い鉄。鎚が一定間隔で振りかぶって打つ(火花 + 金床音)。将来ここに矮人が立つ。
// ・カメラ: 固定の標題カメラ(m_titleCamPos/Look。F4 のボタンで取景し forge_tuning.txt に保存)。
// ・決定: UpdateTitle(SceneForge.cpp) → BeginIntro。画面が黒くなる裏でゲームを開始し、明けたら工位の視点(2026-12-03)。
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "CameraBase.h"
#include "Audio.h"
#include "Model.h"
#include "Lerp.h"
#include <algorithm>
#include <random>	// ゲーム BGM をランダムに選ぶ(FinishIntro)

using namespace DirectX;

namespace
{
	const float MIN_LENGTH  = 1e-4f;	// 向きが決まらない長さ(m)
	const float MIN_SECONDS = 1e-4f;	// 0 秒で割らない
}

void SceneForge::ResetTitleStage()
{
	// 鉄・工位・工程・案内・光…1回分の状態は全部共通の1か所で戻す(ResetRunState)。
	//   鉄は赤熱(START_HEAT)、形は粗坯(m_forgeProg 0 = タイトルの鉄の形/黒皮)=前の周回の完成形を持ち越さない。
	ResetRunState();
	m_autoTimer = 0.0f;
	m_introPhase = IntroPhase::None;
	m_introTimer = 0.0f;
	m_titleShotTime = 0.0f;	// 鏡頭1の最初から(黒から明ける)
	m_titleShotIdx = 0;
	m_bgmCrossTime = -1.0f;	// 途中で戻っても続きの音量を書き込まない
	m_modeSelectOpen = false;	// タイトルに戻った時はモード選択を閉じた状態から(SPACE でまた開く)
	m_courseSelectOpen = false;	// 課程の一覧も閉じる(課程を終えて戻る時は ReturnToTitle が開き直す)
	m_diffSelectOpen = false;	// 難しさの一覧も閉じる
}

//--- 導入(2026-12-03 ユーザー: カメラが標題→金床へ飛ぶ運鏡をやめ、鏡頭の切り替えと同じ「画面が黒くなる」過場にする。
//    一人称の腕が無いので、飛ぶ運鏡は体の無さが目立つ。黒転じの方が「その場に立った」代入感がある)。
//    ① LogoFade  : 黒幕(ScreenFade)が下りる間、ロゴが消える。鏡頭のカメラと矮人の動作は止めない(タイトルのまま動き続ける)。
//    ② 真っ黒の瞬間(StartFromTitle): ゲームを開始し、工位へ入る過渡をその場で終わらせる(黒の裏で工位の視点に居る)。
//    ③ 黒幕が上がる = もう工位の視点。到着時に UpdateModeTrans が FinishIntro を呼ぶ。
//    BGM は決定の瞬間からクロスフェード: タイトル BGM 1→0 / ゲーム BGM 0→1 を、黒幕が下りて上がり切るまで(UpdateIntro)。
//    開場(Opening.cpp)は起動時に1回だけ流す(ロゴ → 開場 → タイトル)= ここでは流さない。いつも直接金床へ。
void SceneForge::BeginIntro()
{
	m_introPhase = IntroPhase::LogoFade;
	m_introTimer = 0.0f;
	Audio::Play(Audio::SE_TITLE_FADE, TITLE_FADE_SE_VOLUME);
	m_fade.Transition([this] { StartFromTitle(); }, m_introFadeSec);
	StartPlayBgmCrossfade();
}

void SceneForge::StartPlayBgmCrossfade()
{
	// ゲーム BGM を音量 0 で鳴らし始める。2 曲(Crusade / Five Armies)から遊ぶ毎にランダムに1曲(1回の遊びの中は同じ曲をループ)
	const Audio::SoundId PLAY_BGMS[] = { Audio::BGM_PLAY, Audio::BGM_PLAY_2 };
	// rand() は srand していないので起動の度に同じ順になる → 起動毎に違う種を取る乱数(random_device)で選ぶ
	static std::mt19937 bgmRng{ std::random_device{}() };
	m_playBgm = PLAY_BGMS[std::uniform_int_distribution<int>(0, (int)_countof(PLAY_BGMS) - 1)(bgmRng)];
	Audio::PlayLoop((Audio::SoundId)m_playBgm, 0.0f);
	m_bgmCrossTime = 0.0f;
}

void SceneForge::StartFromTitle()
{
	// チュートリアルの課程ならその工程の所から(鉄をその工位に置き、カメラはそこへ入る)、通常モードは最初から(金床)
	Station first = Station::Anvil;
	if (m_courseIdx >= 0 && m_recipe && m_courseIdx < (int)m_recipe->courses.size())
	{
		const int step = m_recipe->courses[m_courseIdx].firstStep;
		StartAtStep(step, false);
		first = StepStation(m_recipe->steps[step].type);
	}
	else StartGame();
	BeginEnterStation(first);
	m_transTimer = m_transDur;	// 過渡は黒の裏で即座に終わる(次の UpdateModeTrans で到着 → FinishIntro)
	m_introPhase = IntroPhase::Arrive;
}

void SceneForge::UpdateIntro(float tick)
{
	if (m_introPhase == IntroPhase::LogoFade) m_introTimer += tick;	// ロゴの淡出(DrawTitleUI)
	// BGM のクロスフェード: 長さ = 黒幕が下りる + 上がる。導入の段階とは別に最後まで進める(ゲームが始まった後も続く)
	if (m_bgmCrossTime < 0.0f) return;
	m_bgmCrossTime += tick;
	const float p = std::clamp(m_bgmCrossTime / fmaxf(m_introFadeSec * 2.0f, MIN_SECONDS), 0.0f, 1.0f);
	Audio::SetLoop(Audio::BGM_TITLE, TITLE_BGM_VOLUME * (1.0f - p), 1.0f);
	Audio::SetLoop((Audio::SoundId)m_playBgm, PLAY_BGM_VOLUME * p, 1.0f);
	if (p >= 1.0f)
	{
		Audio::Stop(Audio::BGM_TITLE);
		m_bgmCrossTime = -1.0f;
	}
}

//--- ゲームを終了する(タイトルのメニュー / 一時停止メニュー): 画面が黒くなり切ってから終わる(2026-12-03 ユーザー)。
//    真っ黒の瞬間に PostQuitMessage = メインループが抜けて Uninit(調整値の保存)も走る
void SceneForge::QuitWithFade()
{
	m_fade.Transition([] { PostQuitMessage(0); }, m_introFadeSec);
}

void SceneForge::FinishIntro()
{
	// BGM は BeginIntro で始めたクロスフェードが UpdateIntro で最後まで受け持つ(ここでは触らない)
	m_introPhase = IntroPhase::None;
}

void SceneForge::ApplyTitleCamera()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;
	XMFLOAT3 eye(m_titleCamPos[0], m_titleCamPos[1], m_titleCamPos[2]);
	XMFLOAT3 look(m_titleCamLook[0], m_titleCamLook[1], m_titleCamLook[2]);
	if (m_introPhase == IntroPhase::Opening) OpeningCamera(eye, look);	// 開場の鏡頭(Opening.cpp)
	else TitleShotFrame(eye, look);	// 矮人が居れば鏡頭の位置で上書き
	cam->SetFovY(m_camFov);
	cam->SetPos (eye);
	cam->SetLook(look);
	cam->SetUp  (XMFLOAT3(0.0f, 1.0f, 0.0f));
}


//--- 鏡頭の長さ。明ける + 暗くなる より短くしない(黒から明け切る前に暗くならない)
float SceneForge::TitleShotLen(int i) const
{
	return fmaxf(m_titleShots[i].sec, fmaxf(m_titleShotFade, MIN_SECONDS) * 2.0f);
}

//--- 今の鏡頭の位置と注視点。3つの鏡頭で軸は同じ:
//    向き = 矮人の足元 → 鎚の当たる点(水平)= 矮人が向いている方。手前 = 上 × 向き の逆。
//    左手系では「カメラの右 = 上 × 前」= −向き になる = 矮人は画面の左を向く(鏡頭1の絵)。
//    起点 + 右 * x + 上 * y + 手前 * z を、始め → 終わりへ線形に動かす(一定の速さ = 落ち着いた運鏡)。
bool SceneForge::TitleShotFrame(XMFLOAT3& eye, XMFLOAT3& look)
{
	if (!m_dwarf) return false;
	const TitleShot& s = m_titleShots[m_titleShotIdx];
	const XMVECTOR feet = DwarfWorld().r[3];
	const XMFLOAT3 hit = HammerStrikePoint();
	XMVECTOR facing = XMVectorSetY(XMLoadFloat3(&hit) - feet, 0.0f);
	if (XMVectorGetX(XMVector3Length(facing)) < MIN_LENGTH) return false;
	facing = XMVector3Normalize(facing);
	const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
	const XMVECTOR toward = -XMVector3Normalize(XMVector3Cross(up, facing));	// 手前(カメラの居る側)
	const XMVECTOR right = -facing;												// 画面の右
	XMVECTOR anchor;
	switch (s.anchor)
	{
	case ShotAnchor::Strike: anchor = XMLoadFloat3(&hit); break;
	case ShotAnchor::Coal:   { const XMFLOAT3 c = CoalPos(); anchor = XMLoadFloat3(&c); break; }
	default:                 anchor = XMVectorSetY(feet, GroundUnder(XMVectorGetX(feet), XMVectorGetZ(feet))); break;
	}
	const float t = std::clamp(m_titleShotTime / TitleShotLen(m_titleShotIdx), 0.0f, 1.0f);
	auto place = [&](const float* a, const float* b) {
		return anchor + right * Lerp::Linear(a[0], b[0], t) + up * Lerp::Linear(a[1], b[1], t) + toward * Lerp::Linear(a[2], b[2], t);
	};
	XMStoreFloat3(&eye,  place(s.eye0,  s.eye1));
	XMStoreFloat3(&look, place(s.look0, s.look1));
	return true;
}

//--- 鏡頭の時間と黒さ。終わりの m_titleShotFade 秒で 0→1、次の鏡頭の始めの同じ秒で 1→0。
//    自前の黒(ScreenFade は使わない)= 入力を止めない。メニューを開いていても鏡頭は流れ続ける。
//    SPACE の導入が始まったら鏡頭は止め、黒さだけロゴが消える間に 0 へ戻す(暗いまま金床へ行かない)。
void SceneForge::UpdateTitleShot(float tick)
{
	const float fade = fmaxf(m_titleShotFade, MIN_SECONDS);
	if (m_introPhase != IntroPhase::None)
	{
		// 導入の黒幕が下りる間もカメラは動き続ける(2026-12-03 ユーザー: 止めない)。
		// 但し次の鏡頭へは切り替えない(終わりまで来たらそこで止まる)。暗くするのは導入の黒幕だけ = 鏡頭の黒は 0 へ戻す
		m_titleShotTime = fminf(m_titleShotTime + tick, TitleShotLen(m_titleShotIdx));
		const float backSec = fmaxf(fminf(fade, m_logoFadeTime), MIN_SECONDS);
		m_titleShotBlack = Lerp::MoveTowards(m_titleShotBlack, 0.0f, tick / backSec);
		return;
	}
	m_titleShotTime += tick;
	float len = TitleShotLen(m_titleShotIdx);
	if (m_titleShotTime >= len)	// 次の鏡頭へ(3 の次は 1)
	{
		m_titleShotTime -= len;
		if (!m_titleShotHold) m_titleShotIdx = (m_titleShotIdx + 1) % TITLE_SHOTS;
		len = TitleShotLen(m_titleShotIdx);
	}
	if (m_titleShotTime < fade)              m_titleShotBlack = 1.0f - m_titleShotTime / fade;
	else if (m_titleShotTime > len - fade)   m_titleShotBlack = (m_titleShotTime - (len - fade)) / fade;
	else                                     m_titleShotBlack = 0.0f;
}
// Cross the authored impact marker even when a long frame skips over it.
void SceneForge::UpdateTitleHammer(float tick)
{
	m_aimWorld = m_barAnchor;
	UpdateHammerFollow(tick);
	if (!m_dwarf) return;
	const float duration = m_dwarf->GetAnimationDuration("title_hammer");
	if (duration <= TITLE_CONTACT_TIME) return;
	const float previous = m_autoTimer;
	const float next = previous + tick * m_titleTempo;
	m_autoTimer = fmodf(next, duration);
	if (floorf((next - TITLE_CONTACT_TIME) / duration) > floorf((previous - TITLE_CONTACT_TIME) / duration))
	{
		Strike();
		Audio::PlayAt(m_hammerAlt ? Audio::SE_ANVIL2 : Audio::SE_ANVIL1, m_aimWorld, TITLE_STRIKE_VOLUME);
		m_hammerAlt = !m_hammerAlt;
	}
}
