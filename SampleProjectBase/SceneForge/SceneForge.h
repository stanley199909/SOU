#ifndef __SCENE_FORGE_H__
#define __SCENE_FORGE_H__

#include "SceneBase.hpp"
#include "ScreenFade.h"	// 画面フェード(場面/状態遷移の黒幕。GameLogic)
#include "StateMachine.h"	// 工程(step)FSM の枠組み(statemachinechase から再利用)
#include "HeatStep.h"		// 各工程の状態(StateMachine/Player)
#include "ForgeStep.h"
#include "QuenchStep.h"
#include "TemperStep.h"
#include "TestCutStep.h"
#include "GrindStep.h"
#include "WeaponRecipe.h"	// GameData: StepName / Station / StepSetting / WeaponRecipe(データ)
#include "HammerPhysics.h"	// Physics: 鎚の弾簧-阻尼運動(自作物理)
#include "GrindWheel.h"		// Physics: 足踏み砥石の回転(力積+指数減衰)
#include "ForgingSim.h"		// Physics: 鍛造される鉄の状態と変形(自作物理)
#include "Particles.h"		// Physics: 火花・余燼の粒子シミュ(自作物理)
#include "WaterSim.h"		// Physics: 水槽の水面の波(2D 波動方程式。自作物理)
#include "Player.h"			// 鍛冶場を歩き回るプレイヤ(一人称の走動)
#include "Collision2D.h"	// Physics: 走動の衝突(上から見た2D。円×凸包/壁線)
#include "HingedDoor.h"		// GameLogic: 蝶番で開閉する扉(状態と角度)
#include "CottageDoor.h"	// 整屋の裏口の扉(データ+蝶番の幾何)
#include "InteractionMap.h"	// 真上から正射影で見た「最近押された所」の貼图(草の倒れ等)
#include "InputPrompts.h"	// GameLogic: 操作案内の絵と呼び名(今使っている機器=キーボード・マウス/手柄 に合わせる)
#include "Haptics.h"		// GameLogic: 手柄の震動(一発/持続を混ぜて送る)
#include "DebugUI.h"		// HUD の日本語フォント(FontJPFor)
#include "SunCycle.h"		// GameLogic: 太陽の時刻(小屋の周りを回る太陽)
#include "SceneForge/CutTarget.h"	// 試し切りの藁人形(切断+落ちる断片)
#include "Defines.h"		// 画質(内部解像度の倍率 RenderScale)
#include "Display.h"		// 画面モード/解像度(設定画面)
#include <DirectXMath.h>
#include <memory>
#include <vector>
#include <string>

class MeshBuffer;
class Texture;
class Model;

// 鍛造ミニゲーム《Timing Forge》
//  ・鉄を熱して(加熱)、力を溜めて(蓄力)、叩いて成形する「打鉄」の手触りを楽しむゲーム
//  ・叩いた瞬間に火花がバーストする(既存のパーティクル)
//  ・状態遷移: TITLE(タイトル) → PLAY(鍛造中) → RESULT(結果)
class SceneForge : public SceneBase
{
public:
	void Init();
	void Uninit();
	void Update(float tick);
	void Draw();
	void DrawUI();

	//--- 工程(step)状態が呼び出す窓口(StateMachine/Player の各 Step から使う) ---
	float HeatValue() const { return m_forging.Heat(); }	// 現在の温度 0..1
	bool  HeatReady() const { return m_forging.Heat() >= FORGE_FULL_TEMP; }	// 炉で十分に熱くなった=加熱工程の完了条件(旧: 火花が散る温度。火花は過熱の印へ移した)
	friend void HeatSample(float h, float& r, float& g, float& b, float& intensity);	// 熱色の表は温度ゲージと同じ線(private の温度定数)で帯を分ける
	bool  BothSidesDone() const;				// 両面とも成形完了したか(鍛打工程の完了条件)
	bool  AllSharp() const { return m_forging.AllSharp(); }	// 刃が全区域研ぎ上がったか(研磨工程の完了条件)
	bool  AtStation(Station s) const;			// 玩家が今その工位で作業中か(移動アニメ中は false)
	bool  TryQuench();							// 淬火を試みる。冷めすぎなら独白で断り false。OKなら蒸気+音を出し true
	void  StirQuench(float dt);					// 淬火: 揺する入力(マウス上下)を読み、刃を動かす(QuenchStep の揺する段階)
	float QuenchProgress() const;				// 淬火の完成度 0..1 = 入水時の温度から沸騰が止む温度までの冷え具合(100% で終幕)
	bool  QuenchStirring() const;				// 今、揺する段階か(入水〜100%。マウスを視点でなく揺すりに使う)
	void  SetQuenchTurn(float t01);				// 淬火: 刃を立てる(刃を下へ)進み 0..1(QuenchStep が時間で駆動)
	void  SetPlunge(float t01);					// 淬火: 刃が水へ沈む進み 0..1(同上)。刃が水面に触れた瞬間に音と蒸気
	void  BeginFinale();						// 終幕へ: 今の工程が配方の最後なら m_clearDecided を立てる(QuenchStep が揺すり始めに呼ぶ)
	bool  m_clearDecided = false;				// クリアが確定した(最後の工程の取り消せない演出に入った)。true の間 HUD を全部消す
	void  SetLetterbox(float t01);				// 終幕: 上下の黒帯が入る進み 0..1(同上)
	bool  IsLastStep() const;					// 今の工程が配方の最後か(終幕=黒帯の演出は最後の工程だけ)
	void  BeginCutResult();						// 試し切りの一太刀と札の後(最後の工程): 記録を書き、幕の裏で室内の結算へ(TestCutStep。TestCut.cpp)
	void  EndQuenchPose();						// 焼入れが最後の工程でない時: 水に沈めた姿勢を解いて水槽の上に戻す(次の工程へ持ち出せる様に)
	bool  TemperTakenOut();						// 焼き戻しを始めた刃を火ばさみで取り出した(TemperStep の完了条件)
	bool  TestCutSevered() const { return m_cutSevered; }	// 試し切り: 藁人形の胴を両断した(TestCutStep の完了条件)
	void  FitHilt();						// 試し切りの工程に入った: 暗転の間に柄を付け、剣を手に持つ(火ばさみを離す。TestCutStep が呼ぶ)
	static constexpr float FINALE_LETTERBOX_SEC = 1.8f;	// 終幕: 黒帯が入るまで(秒)。最後の工程(QuenchStep / TemperStep)が共通で使う
	static constexpr float FINALE_HOLD_SEC      = 2.5f;	// 終幕: 黒帯の後、結果画面まで絵を見せる秒
	void  AdvanceStep();						// 次の工程へ進む(配方の順序で遷移。無ければ完成)
	void  StartAtStep(int idx, bool placeNow);	// 配方の idx 番目の工程から始める(前の工程は済ませた状態)。placeNow=その工位に即座に立つ(F4 の Jump) / false=導入カメラで入る(チュートリアルの課程)
	int   m_debugJumpIdx = 0;					// F4 で選んでいる工程
	const StepSetting& CurrentStep() const;		// 今実行中の工程設定(HUD が instruction を表示)
	bool  StepReached(StepName type) const;		// 配方でその種類の工程まで進んだか(今その工程 or もう済んだ)

private:
	struct Prop;	// シーン装飾プロップ(定義は後方)

	//--- ゲーム状態
	enum GameState
	{
		GAME_TITLE,		// タイトル画面
		GAME_PLAY,		// 鍛造中
		GAME_RESULT,	// 結果表示(完成)
		// ※失敗(廃件/GAME_OVER)は就職版では設けない=全員が最後まで鍛造を体験できる様に(§8 決定事項5)。
	};

	// 火花/余燼の粒子型は Physics/Particles が持つ(Particles::Particle)。
	struct Vertex
	{
		DirectX::XMFLOAT3 pos;
		DirectX::XMFLOAT2 uv;
		DirectX::XMFLOAT4 col;
	};

	//--- 火花
	void Strike(float scale = 1.0f);	// 1回叩く(火花をまとめて発生, scaleで量と勢いを調整)

	//--- 炭火から立ち上る余燼(火の粉)。シミュは Particles、描画はここ。
	void DrawEmbers();				// 余燼をカメラ向きビルボードで加算描画(火花と同じシェーダー)

	//--- 状態ごとの更新
	void UpdateTitle(float tick);
	void UpdatePlay(float tick);
	void UpdateResult(float tick);

	//--- 状態ごとのUI
	void DrawTitleUI();
	void DrawPlayUI();
	void DrawResultUI();
	void DrawParchmentPanel(float yCenter, float heightRatio);	// 結果画面の下地(羊皮紙)

	//--- ゲーム進行
	void StartGame();	// タイトル → 鍛造開始
	void ResetRunState();	// 1回の鍛造の状態を全部最初へ(開始/タイトルへ戻る/結果から戻る/シーンの出入り で共通。新しい変数はここで戻す)
	void FinishGame();	// 鍛造完了 → 結果へ

	// KCD式: 「叩く場所」は指示しない。誤打(冷打/過熱/完成済みの段)は「検知して独白で知らせる」だけ。
	//   罰(廃件率の累積→失敗)は無し。検知ロジックは DoStrike の StrikeOutcome 分岐に残す。
	// 瞄準区域の可視化(デバッグ用)。既定OFF。Pキーでトグル。
	bool  m_showAimHi = false;

	//--- 鍛造(鉄塊)
	void  ApplyCamera();		// ゲーム用の固定カメラ(KCD風の見下ろし)を毎フレーム適用
	void  UpdateBarAnchor();	// 金床のAABBから砧面(上面中心)を求め、鉄条をその上に自動配置
	void  DrawDebugBoxes();	// デバッグ: 金床AABBと鉄条の箱を線で可視化
	void  DrawModelsTest();		// 鍛冶素材の3Dモデルを描画
	void  DrawModelWorld(Model* m, const DirectX::XMMATRIX& world, const char* materialKey, float highlight = 0.0f);	// 光を受ける物の描画(LitRender。材質は PropMaterials の表をキーで引く)
	//--- シーン装飾(炉/風箱/作業台/水桶/床)
	void  LoadProp(const char* key, const char* fbx, const char* tex,
	               float targetSize, float px, float py, float pz, float yaw, bool groundSnap);
	Prop* GetProp(const char* key);			// m_props からキーで検索(無ければnullptr)
	void  LoadLayout();						// stage_layout.txt を読み、プロップ/炭の配置を上書き(編集シーンと共有)
	DirectX::XMMATRIX PropWorld(Prop& p);	// アンカー方式のワールド行列(地面に自動設置)
	void  DrawScenery();		// 装飾モデルをまとめて描画
	//--- 設計者用パネル(F2〜F5)。1キー=1つの仕事。ゲームと同じ見た目(羊皮紙+日本語)
	//    (2026-10-25: 何でも入っていた F1 の調整窓を廃止し、ここへ分けた)
	bool  m_lightPanelOpen = false;	// F2 = ライティング確認。開いている間はゲームの入力と時間を止める
	bool  m_toolsPanelOpen = false;	// F4 = 検査ツール(見える化の切替・工程へ飛ぶ・進捗の確認)。クリックする為に入力を止める
	bool  m_feelPanelOpen  = false;	// F5 = 手感の調整(試遊の後に触る数値だけ)。入力を止める
	bool  m_swordPanelOpen = false;	// F6 = 剣の姿勢(試し切りの構え・溜め・柄)。入力を止める
	bool  ToolUiOpen() const { return m_lightPanelOpen || m_toolsPanelOpen || m_feelPanelOpen || m_swordPanelOpen; }	// 調整用の画面が開いている=ゲーム入力を止める(判定はここ1つ)
	bool  SegLowEndOnRight();		// 工程リストの区域の格子を画面の刃の左右に合わせる(HUD.cpp)
	void  DrawToolsPanel();			// F4 パネル(HUD.cpp)
	void  DrawFeelPanel();			// F5 パネル(HUD.cpp)
	void  DrawSwordPanel();			// F6 パネル(HUD.cpp)
	void  BeginToolWindow(const char* id, const char* title, const char* hint, float leftRatio, float widthRatio);	// F4/F5 共通: 羊皮紙の imgui 窓を開く(HUD.cpp)
	void  EndToolWindow();
	bool  m_showPropBoxes = false;	// F4「道具の箱」: 金床の AABB と鉄条の箱を線で描く(DrawDebugBoxes)
	void  DrawLightPanel();			// F2 パネルの描画とクリック処理(HUD.cpp)
	bool  m_profilerPanelOpen = false;	// F3 = 処理の重さ(GPU の各段階の時間)。見るだけ=ゲームは止めない
	void  DrawProfilerPanel();		// F3 パネル(HUD.cpp)
	int   m_lightPanelDrag = -1;	// F2 パネルで今ドラッグしている強さのつまみ(-1 = 無し)
	bool  m_lightPanelSaved = false;	// 「この明るさを保存」を押した直後(保存済みの表示)
	//--- 太陽の時刻(昼夜)。小屋の周りを回る太陽 = 光の筋・窓の光・影が時間で動く
	SunCycle m_sun;
	DirectX::XMFLOAT3 m_sunApplied = { 0.0f, 1.0f, 0.0f };	// 描画に渡している向き(前フレームの値=動いた角度を測る為)
	bool  m_sunAppliedSet = false;
	float m_sunSinceCaptureDeg = 0.0f;	// 前に反射の写真を撮ってから太陽が動いた角度
	static constexpr float SHADOW_RANGE_M = 20.0f;			// 太陽の影を作る範囲(カメラ中心の正方形, m)。小さい=影が細かい/遠くの影は出ない。カメラが屋内の時
	static constexpr float SHADOW_HOUSE_MARGIN_M = 2.0f;	// 屋内の範囲 = 家の対角線 + これ(m)。屋根の張り出しの影まで入る様に
	static constexpr float SHADOW_RANGE_OUTDOOR_M = 48.0f;	// カメラが屋外の時の範囲(m)。20m だと見ている家が範囲から半分はみ出し、歩くと影の境目が家の上を這った(2026-10-23 試遊)
	bool  m_showInteract = false;		// F4「互動の範囲」: 互動範囲の箱と目線を F4 を閉じても表示(F4 中は入力が止まるので、歩いて試す用)
	bool  m_showShadowRange = false;	// F4「影の範囲」:影の地図が掛かる正方形を地面に水色で描く(壁越しに透視)
	bool  ShadowCameraIndoors();		// カメラが家の中(=反射プローブの部屋の箱の中)か。影の範囲 20m / 48m の切り替えに使う
	void  DrawShadowRange();			// m_showShadowRange の時、影の範囲の正方形を描く(Scenery.cpp)
	//--- 屋外の地面(yard, y=0.5m の大きな平面)は家の地基の上面(0.514m)と 1.4cm しか離れていない=戸口の敷居で Z-fighting。
	//    地面だけ深度バイアス(depth bias)で奥へ押し、深度比較で必ず家に負ける様にする(物は動かさない)
	bool  m_yardDepthBias = true;		// F4「地面の深度バイアス」(OFF にすると戸口の敷居がチラつく=原因の確認用)
	bool  m_hideYard = false;			// F4「地面を隠す」(地面を描かない=チラつきが地面との重なりか確認する)
	int   m_yardBiasUnits = YARD_DEPTH_BIAS_UNITS;	// F4 で調整(固定バイアス。D32 の 1 単位 ≒ 深度 6e-8)
	static constexpr int   YARD_DEPTH_BIAS_UNITS = 200;	// 20m 先で約 2.4cm 奥へ(1.4cm の隙間+補間誤差を越える)。近くはほぼ 0
	static constexpr float YARD_SLOPE_DEPTH_BIAS = 1.0f;	// 斜めに見る(地面を寝た角度で見る)ほど足す分。画素ごとの深度の傾き × これ
	void  SetYardRaster(bool on);		// 地面を描く間だけ深度バイアス付きのラスタライザへ差し替え / 戻す(Scenery.cpp)
	static constexpr float PROBE_RECAPTURE_DEG = 8.0f;		// 太陽がこれだけ動いたら反射の写真を撮り直す(6面の描画は重いので毎回はしない)
	void  UpdateSun(float dt);		// 時刻を進め、描画に渡す太陽を決める(Scenery.cpp)
	bool  m_capturingProbe = false;	// 反射の写真を撮っている最中(DrawScenery が影の地図を作り直さない)
	void  CaptureReflectionProbe();	// 反射プローブ(IBL): 金床の上から部屋を 360° 撮る(開始時に1回 + 太陽が動いた時 / F2 で光を切り替えた時)。Scenery.cpp
	float m_probeLift = 0.4f;		// プローブを砧面から上げる高さ(m)。刃・ハンマーが反射する辺りの視点
	void  UpdateProbeRoomBox();		// ボックスプロジェクション用の「部屋の箱」= 家の境界箱を内側へ縮めた物(毎フレーム。変わった時だけ GPU へ)
	float m_probeBoxInset = 0.25f;	// 家の境界箱から内側へ縮める量(m)。壁の厚み・屋根の張り出し分。F4「反射の部屋の箱」の橙の箱を壁の内面に合わせる
	void  DrawHammer3D();		// 3Dハンマー(蓄力で上がり打撃で振り下ろす。金床を離れたら右腰)
	DirectX::XMMATRIX HammerWorld(Model* hammer, bool withRecoil = true);	// 金床で構える/打つハンマーの行列(描画と火花で共用。火花は反冲無しの落ちた所)
	DirectX::XMMATRIX HammerHipWorld(Model* hammer);	// 右腰に下げたハンマーの行列
	DirectX::XMFLOAT3 HammerStrikePoint();				// ハンマーの頭の真下の鉄の上面(打撃の火花の出る所)
	DirectX::XMFLOAT3 m_lastStrikeOrigin = { 0, 0, 0 };	// 最後に打撃の火花が出た点(F4「道具の箱」で十字を描く)
	DirectX::XMFLOAT3 m_hammerHeadLocal = { 0, 0, 0 };	// ハンマーの頭の中心(モデル空間。初回に頂点から求めて覚える)
	DirectX::XMFLOAT3 m_hammerGripEndLocal = { 0, 0, 0 };	// 柄の端(頭と反対の端の帯の中心。モデル空間)。矮人の手が握る所の基準(Dwarf.cpp)
	bool  m_hammerHeadReady = false;
	std::vector<DirectX::XMFLOAT3> m_hammerHeadVerts;	// 頭の頂点(モデル空間)。構えた向きで一番低い点 = 打つ面(FindHammerHeadLocal が埋める)
	DirectX::XMFLOAT3 FindHammerHeadLocal(Model* hammer);	// 長軸の両端で断面の広い方 = 頭
	float IronTopAt(float x, float z) const;			// 鉄の上面の高さ(打撃点の真下。今の変形後の頂点から)
	bool  HammerOnHip() const;							// 右腰に下げているか(金床で作業していない時)
	int   BuildBarMesh();		// 高さ場 m_h[][] から3D鉄板の頂点を生成(戻り値=頂点数)
	void  Draw3DBillet();		// 3Dの光る鉄板を描画
	void DrawHeatGauge();	// 温度ゲージ(HUD)
	bool HeatGaugeZone(float& lo, float& hi, StepName* forStep = nullptr) const;	// 今の工程で見せる温度の幅(温度が関係ない工程は false=ゲージを出さない)。forStep=どの工程の幅か
	bool HeatGaugeInUse() const;	// 今いる所で温度を見て判断するか(炉 / 鍛造中の金床 / 焼入れ中の水槽)。それ以外はゲージを薄くする
	float m_gaugeAlpha = 1.0f;		// 温度ゲージの濃さ(使う所=1 / 使わない所=GAUGE_IDLE_ALPHA へなめらかに)
	void DoStrike(float power);	// 錘が鉄に届いた瞬間の1打(変形＋フィードバック)。power = 当たった速さ 0..1(HammerPhysics::ImpactPower)
	bool m_strikePending = false;	// 離した後、錘がまだ振り下ろし中(届いたら DoStrike。工位を離れたら取り消し)

private:
	//--- 火花・余燼の粒子シミュ(状態と運動は Physics/Particles が所有)。描画はこのクラス。
	Particles m_particles;
	//--- 余燼発生器の調整値(編集シーンで調整→stage_layout.txtの E 行で読む)
	float m_emberPos[3]  = { 3.20f, 0.60f, 1.80f };	// 発生中心(既定は炭付近)
	float m_emberArea[2] = { 0.45f, 0.60f };		// 発生半径(X,Z)
	float m_emberRate    = 45.0f;					// 1秒あたりの発生数
	float m_emberRise    = 0.8f;					// 上昇初速
	std::vector<Vertex> m_vtx;
	std::shared_ptr<MeshBuffer> m_mesh;
	std::shared_ptr<Texture>    m_glow;
	std::shared_ptr<Texture>    m_uiParchment;	// UI: 羊皮紙パネル(結果/失敗画面の下地。抠いた透明PNG)
	std::shared_ptr<Texture>    m_uiFrame;		// UI: 飾り枠付き羊皮紙(工程リストの下地。ナインスライスで描く)
	std::shared_ptr<Texture>    m_uiStrip;		// UI: 横長の紙片(説明文・案内文の下地。3スライスで描く)。Assets/UI/paper_strip.png を差し替えれば見た目が変わる
	std::shared_ptr<Texture>    m_gaugeFrame;	// UI: 温度ゲージの金属外框(槽の暗い地を含む=一番下の層)
	std::shared_ptr<Texture>    m_gaugeOverlay;	// UI: 槽をくり抜いた外框(一番上の層。金の縁が範囲の紋理の端を覆う)
	std::shared_ptr<Texture>    m_gaugeMarker;	// UI: 温度ゲージの指針(表示サイズへ縮小済み)
	std::shared_ptr<Texture>    m_gaugeIdeal;	// UI: 適温帯の紋理(範囲は IDEAL_MIN..IDEAL_MAX を程序で切り出す)
	std::shared_ptr<Texture>    m_gaugeOver;	// UI: 過熱帯の紋理(OVERHEAT..1)

	float m_time      = 0.0f;
	float m_autoTimer = 0.0f;	// タイトルの雰囲気用に自動で火花を出す間隔
	int   m_burst     = 140;	// 1回の火花数
	float m_power     = 1.0f;	// 飛び散る勢い

	//--- ゲーム状態
	GameState m_state    = GAME_TITLE;
	int       m_score    = 0;		// スコア
	ScreenFade m_fade;				// 画面フェード(起動時の淡入・状態遷移の黒幕)

	//--- 工程(step)状態機: PLAY 内部の下位 FSM。上位=GameState(TITLE/PLAY/RESULT)=階層型(HSM)。
	//    枠組みは statemachinechase の StateMachine を再利用。SceneForge が owner(chase の Enemy 役)。
	//    「どの工程か」は状態機、「工程の順序」は配方(データ)。両者は SceneForge だけが繋ぐ。
	StateMachine        m_stepMachine;				// 工程 FSM
	const WeaponRecipe* m_recipe  = &ShortSword;	// 製作中の武器配方(データ駆動)
	int                 m_stepIdx = 0;				// m_recipe->steps 内の現在位置
	std::unique_ptr<HeatStep>   m_heatStep;			// 各工程状態(owner=this を渡して生成)
	std::unique_ptr<ForgeStep>  m_forgeStep;
	std::unique_ptr<GrindStep>  m_grindStep;
	std::unique_ptr<QuenchStep> m_quenchStep;
	std::unique_ptr<TemperStep> m_temperStep;
	std::unique_ptr<TestCutStep> m_testCutStep;
	void SetupSteps();								// 各状態を生成し m_stepMachine へ登録(Init で一度)

	//--- 工位(Station): 金床/炉/砥石/水槽。走動中に物件を見て E で入る。工程ごとに使う工位は
	//    StepStation(工程) が決める(データ)。刃は「最後に入った工位」に置かれ、工位を出ると手に持つ。
	Station m_station  = Station::Anvil;			// 今(または移動アニメの到着先で)作業している工位
	Station m_workAt   = Station::Anvil;			// 刃が置かれている工位(開始時は金床の上)
	bool    m_carrying = false;						// 刃を火钳で掴んで手に持っている(カメラの前に描く・炉で熱されない)。Carry.cpp
	DirectX::XMFLOAT3 m_grindSparkOff = { 0.0f, 0.0f, 0.0f };	// grind sparks: offset from the wheel's contact point (m): beyond the wheel / along the axle / up. F5
	DirectX::XMFLOAT3 m_stationViewDir = { 0, 0, -1 };	// 工位(金床以外)の視点方向=入った時に玩家が居た側(水平単位)
	float m_stationCamDist   = 1.00f;				// 工位カメラ: 作業点から手前へ離れる水平距離
	float m_stationLookLift  = 0.00f;				// 工位カメラ: 注視点の高さ補正
	float m_hearthLift  = 0.04f;					// 炉: 炭床の上に刃を置く高さ(差し込んだ切っ先の高さ)
	// 炉は炭床に平らに、斜めに寝かせる(先端は炭床の奥、掴んだ端は炉口から斜め手前へはみ出す。ユーザー指定 2026-10-05)。
	float m_hearthYaw      = 0.27925f;					// 炉: 炭床の長辺から奥へ振る角(rad, 水平面)。forge_tuning.txt の hearthlay
	float m_hearthTipSide  = 0.80f; 					// 炉: 先端が炭床の中心から長辺方向へずれる距離(m)
	float m_hearthTipDepth = 0.28f;					// 炉: 先端が炭床の中心から奥へ入る距離(m)
	DirectX::XMFLOAT3 HearthDir() const;			// 炉に寝かせた鉄の長軸(水平。+側=奥の先端)
	float m_grindLift   = 0.0f;						// 砥石: 刃の一番低い点と砥石の上端の隙間(m)。刃の高さ自体は BladeDepthBelowCentre で自動
	float BladeDepthBelowCentre() const;			// 刃の中心から一番低い点までの深さ(今の回転で。砥石に食い込まない高さを出す)
	float m_troughHover = 0.30f;					// 水槽: 水面の上に刃を構える高さ
	DirectX::XMFLOAT3 StationBase(Station s);		// 工位の作業点(刃を置く点。砥石の滑り/淬火の沈みは含まない)
	DirectX::XMFLOAT3 StationRight() const;			// 工位カメラから見た右方向(刃の長軸をこれに揃える。炉だけは奥へ向ける)
	DirectX::XMFLOAT3 StationInto() const { return DirectX::XMFLOAT3(-m_stationViewDir.x, 0.0f, -m_stationViewDir.z); }	// 工位の奥へ向かう水平方向
	// 砥石だけは「近づいた側」でなく砥石自身の向きから視点を決める(どこから入っても刃の置き方が同じ)。
	//   視点 = 輪の軸に直交する水平方向 → 刃の長軸(StationRight)は輪の軸に沿う=刃が輪の縁を横切る置き方。
	bool  m_hearthFrontFlip = false;				// 炉の正面の自動判定(SetupStationView)を逆にする。forge_tuning.txt の stationfront
	bool  m_troughFrontFlip = false;				// 水槽の〃(前後対称なら近づいた側。それを逆にする)
	static constexpr float STATION_FRONT_MIN_OFFSET = 0.05f;	// 道具の中心と作業点がこれ(m)以上ずれていたら「正面がある」とみなす
	float m_grindViewYaw = 0.0f;					// その視点方向に足す回転(rad)。反対側から見たい時は π。forge_tuning.txt の grindview
	DirectX::XMFLOAT3 GrindViewDir();				// 砥石の固定視点方向(水平単位)
	float StationAlignYaw() const;					// 刃の長軸を StationRight に揃える追加 yaw(金床では 0)
	void  StationView(Station s, DirectX::XMFLOAT3& eye, DirectX::XMFLOAT3& target);	// 工位の視点と注視点
	void  ApplyWorkCamera();						// 金床以外の工位の固定カメラ
	float ShakeOffsetY() const;						// 衝撃の縦揺れ(m_shake の減衰振動。金床カメラと工位カメラで共用)
	float ShakeOffsetX() const;						// PERFECT の横揺れ(m_shakeSide の減衰振動。金床カメラ。カメラの右方向へ)
	float m_shakeSide = 0.0f;						// 横揺れの残り(PERFECT で m_perfectSideShake、m_shake と同じ速さで減る。この回の状態)
	float m_perfectSideShake = 1.0f;				// PERFECT の横揺れの大きさ(0 = 無し。F5)
	static constexpr float CAM_SHAKE_SIDE_AMP  = 0.045f;	// 横揺れの振幅(m)。縦(CAM_SHAKE_AMP)より少し小さい
	static constexpr float SHAKE_SIDE_OSC_FREQ = 31.0f;	// 横揺れの振れの速さ(縦の 42 と違う値 = 縦横が揃わず、ぶれて見える)

	//--- 炉(加熱)。ニュートンの冷却(加熱)則: 鉄の温度は「火の温度」へ指数的に近づく。
	//      dT/dt = k * (T_fire - T)   →  1フレームの厳密解: T += (T_fire - T) * (1 - exp(-k*dt))
	//    炭火だけでも火は過熱(OVERHEAT)より熱い=炉に置いたままなら上がり続け、いずれ過熱する(現実と同じ。取り出すのは玩家)。
	//      旧: 炭火を 0.87(過熱の手前)にしていた → 炉が勝手に温度を保つ様に見えた(2026-10-08 ユーザー指摘で修正)。
	//    風箱(R長押し) = 火が更に熱くなり(T_fire↑)、速く(k↑)近づく=早いが、すぐ過熱する。
	static constexpr float COAL_FIRE_TEMP    = 0.98f;	// 炭火だけの火の温度(過熱より上)
	static constexpr float BELLOWS_FIRE_TEMP = 1.00f;	// 風箱で煽った火の温度(白熱)
	static constexpr float COAL_HEAT_K       = 0.05f;	// 炭火だけの熱の入り方(1/秒)。0→燃える(0.80)まで約34秒、→過熱(0.92)まで約56秒
	                                                	//   2026-10-22 試遊「ふいごを踏む必要が無い」: 炭火だけで速く熱くなると R を押す理由が無い。
	                                                	//   炭火はゆっくり、ふいご(BELLOWS_HEAT_K)で一気に=熱くするのは玩家の仕事(全工程で同じ規則)
	static constexpr float BELLOWS_HEAT_K    = 0.60f;	// 風箱を踏んでいる時(1/秒)。0→燃えるまで約3秒
	//--- ふいご(R を押している間だけ風を送る。2026-10-22)。風は押すとだんだん強まり、離すとだんだん弱まる
	float m_bellowsAir = 0.0f;								// 炉に送っている風 0..1(1 = 押し続けて一番熾った)
	static constexpr float BELLOWS_AIR_RISE = 2.0f;			// 押している間、風が強まる速さ(Damp率, 1/秒)。約1秒で 9 割弱
	static constexpr float BELLOWS_AIR_FALL = 3.0f;			// 離した後、風が弱まる速さ(同)。約1秒で炭火だけの速さへほぼ戻る
	// 押し続けた時の音の繰り返しと板の動きは音(bellows_pump.wav)から測った値に揃える=耳で聞く節奏と、ふいごが動く節奏が同じになる。
	//   音を差し替えたら、この3つを新しい音の「フーッ」の始まり/終わりに合わせ直す。
	static constexpr float BELLOWS_BLOW_START_SEC  = 0.2f;	// 踏んでから「フーッ」が始まるまで(秒)=板が下がり始める
	static constexpr float BELLOWS_BLOW_END_SEC    = 1.8f;	// 「フーッ」が終わる(秒)=板が下がり切る(2.1秒まで余韻)
	static constexpr float BELLOWS_REFILL_SEC      = 0.4f;	// 離してから板が戻る(秒)=空気を吸い込む間
	static constexpr float BELLOWS_PUMP_INTERVAL   = BELLOWS_BLOW_END_SEC + BELLOWS_REFILL_SEC;	// 押し続けている間、「フッ」を鳴らし直す間隔(秒)=音1回分
	static constexpr float BELLOWS_PUMP_RUMBLE_SEC = 0.35f;	// 1回踏んだ時の手柄の震動の長さ(秒)=踏み込みの重さ
	static constexpr float BELLOWS_SOUND_MIN       = 0.02f;	// これ以下の風なら炉火の唸りを止める
	static constexpr float BELLOWS_SOUND_VOLUME    = 0.5f;	// 風が満タンの時の唸りの大きさ(旧: 押している間 0.5)
	//--- ふいごの動き(踏む毎に上の板が押し下がり、ゆっくり戻る=吸い込み)と「フッ」の音
	float m_bellowsPumpAt = -1000.0f;				// 最後に踏んだ時刻(m_time)
	float m_bellowsSquash = 0.0f;					// 今の押し下げ量 0..1(1 = 一番押し下げた)
	// 板の動き = 「フーッ」の間ずっと押し下がり(風が出ている=潰れている)、その後 BELLOWS_REFILL_SEC で戻る。
	//   Damp は 3/λ 秒で目標の 95% に届く(e^−3 ≒ 0.05)ので、λ を「その区間の長さ」から決める=音の長さを変えても動きが付いて来る
	static constexpr float DAMP_SETTLE_RATE      = 3.0f;	// Damp が 95% まで進む「時間 × λ」
	static constexpr float BELLOWS_PRESS_LAMBDA  = DAMP_SETTLE_RATE / (BELLOWS_BLOW_END_SEC - BELLOWS_BLOW_START_SEC);	// 押し下げる速さ(1/秒)
	static constexpr float BELLOWS_REFILL_LAMBDA = DAMP_SETTLE_RATE / BELLOWS_REFILL_SEC;	// 戻る速さ(1/秒)
	static constexpr float BELLOWS_SQUASH        = 0.22f;	// 一番押し下げた時に縦へ縮む割合(ふいごの高さに対する比)
	static constexpr float BELLOWS_PUMP_VOLUME   = 0.8f;	// 「フッ」の大きさ
	bool  m_overheatWarned = false;					// 過熱の独白を一度だけ出す(冷めたら再武装)

	//--- 鋼が燃える(火花を噴く)演出。温度 >= ForgingSim::BURN_TEMP の間、刃の表面から火花を出す。
	float m_burnSparkAcc = 0.0f;					// 端数の火花数を次フレームへ持ち越す
	bool  m_burnSndOn    = false;					// 燃焼ループ音が鳴っているか
	static constexpr float BURN_SPARK_RATE  = 30.0f;	// 1秒あたりの火花数
	void  UpdateBurnFx(float tick);					// 燃焼の火花+音
	DirectX::XMFLOAT3 RandomBladePoint() const;		// 刃の上のランダムな点(ワールド。火花の発生点)

	//--- 研磨(砥石)。右クリックを「点按」=足踏み1回。左長押し=刃を押し当てる。マウス左右=刃を滑らす。
	GrindWheel m_wheel;								// 足踏み砥石の回転物理(力積+指数減衰)
	float m_grindU      = 0.5f;						// 砥石に当たっている刃の長手位置 0..1(区域 = U*NSEG)
	float m_grindSens   = 0.0012f;					// マウス1pxあたりの滑り量(長手の割合)
	//--- 研ぎ角(bevel angle): 刃は決まった角度で砥石に当てる。当てると(m_grindPress)自動でその角へ傾く。
	//    2026-10-26: 玩家が マウス上下で角度を合わせる操作は廃止(踏む・当てる・滑らせる・裏返すと同時は多すぎた。10-23 試遊)。
	//    研ぐ面は F で裏返して選ぶ(鍛造の F と同じ操作。ユーザー指定 2026-10-07)。両方研ぎ上がって研磨完了。
	float m_grindAngle       = 0.0f;				// 今の傾き(rad)。0 = 平らに寝ている / 当てている間は GRIND_IDEAL_ANGLE
	int   m_grindFace        = 0;					// 今研いでいる面(0 = 表 / 1 = 裏)。F で切り替え
	bool  m_grindFaceInit    = false;				// この回で砥石に置いた最初に「表を砥石へ」を済ませたか(StartGame で false)
	float m_grindFlipRoll    = 0.0f;				// 裏返しの見た目の回転(rad。m_grindFace × π へ追従)
	static constexpr float GRIND_FLIP_LAMBDA = 10.0f;	// 裏返さない時に清潔な角へ落ち着く速さ(Damp率, 1/秒)
	//    研ぎの裏返しも金床と同じ「F を押し続ける」(2026-10-12 統一。旧=1回押しで即切替=同じ F なのに操作が違った)。
	//    押した長さ m_grindFlipHold が半回転の再生位置。押している間 +dt / 離すと −dt×FLIP_REWIND_RATE で戻る。
	//    刃は手に持っている(火钳の運鏡が無い)ので、半回転だけ=短い。
	bool  m_grindFlipping    = false;				// 裏返しの途中(押している or 巻き戻している)
	bool  m_grindFlipNeedRelease = false;			// 裏返し切った後、F を一度離すまで次の裏返しを始めない(2回裏返る事への保護。2026-10-26)
	float m_grindFlipHold    = 0.0f;				// 再生位置(秒)。GRIND_FLIP_SEC で裏返り切る
	float m_grindFlipStart   = 0.0f;				// 押し始めた時の回転(=今の面の清潔な角)
	static constexpr float GRIND_FLIP_SEC = 0.6f;	// 押し続けて裏返り切るまでの秒
	static constexpr float GRIND_ANGLE_FOLLOW = 14.0f;	// 刃が研ぎ角へ傾く速さ(Damp率, 1/秒)
	static constexpr float GRIND_IDEAL_ANGLE  = 0.35f;	// 研ぎ角(rad, 約20°)
	static constexpr float GRIND_TILT_DIR     = 1.0f;	// 研ぎ角で傾く向き(画面に対して一定。+1/-1。逆に見えたら符号を反す)
	int   GrindSide() const;							// 今研いでいる刃の面(0 = 表 / 1 = 裏)= 砥石へ向いている面(WeaponRender.cpp)
	bool  PlusIsFront() const;						// モデルの厚み軸の + 側の面が表か
	float m_grindSparkAcc = 0.0f;
	bool  m_grindSndOn  = false;						// 研磨ループが流れているか(砥石の工位にいる間は流しっぱなし)
	float m_grindVol    = 0.0f;						// 研磨音の現在の大きさ 0..1(Damp で目標へ)
	static constexpr float GRIND_SND_VOLUME = 2.0f;		// 全速で押し当てた時の音量(1超=素材を増幅。素材が小さめのため)
	static constexpr float GRIND_SND_MIN_LEVEL = 0.4f;	// 押し当てて回っていれば、遅くてもこの割合は鳴る
	static constexpr float GRIND_PITCH_MIN  = 0.7f;		// 回転がほぼ止まっている時の音程(再生速度倍率)
	static constexpr float GRIND_PITCH_MAX  = 1.4f;		// 全速の時の音程(XAudio2 の上限 2.0 未満)
	static constexpr float GRIND_SND_LAMBDA = 10.0f;	// 音量の追従の速さ(Damp率。大=機敏)
	static constexpr float GRIND_SND_OFF    = 0.01f;	// これ未満まで消えたらループを止めてよい
	static constexpr float GRIND_WORK_MIN_SPEED = 0.3f;	// 砥石の回転(0..1)がこれ以上で研げる。未満は当てても削れない(踏んで回す意味)
	float GrindLenCoord();							// 砥石の接点 → 刃のローカル長手位置(セル単位 0..NL)
	float m_grindPress = 0.0f;						// 押し当て 0..1(Damp)。0 = 砥石の少し上に構える / 1 = 砥石に当てる
	static constexpr float GRIND_HOVER        = 0.03f;	// 押し当てていない時、刃の一番低い点を砥石から浮かせる高さ(m)
	static constexpr float GRIND_PRESS_DEPTH  = 0.003f;	// 押し当てている時、刃が砥石へ食い込んで見える深さ(m)。丸い輪の頂点だけが少し重なる = 「押し付けて研いでいる」が見える
	static constexpr float GRIND_PROBE_RADIUS = 0.03f;	// 砥石の接点の真上で刃の頂点を探す半径(水平, m)。頂点の間隔より広く、輪の厚みより狭く
	static constexpr float GRIND_SNAP_RATE    = 20.0f;	// 刃の実際の高さへの追い付き(Lerp::Damp の lambda)。滑らせて幅が変わる時に跳ねない
	float m_grindSnap      = 0.0f;	// 箱で求めた深さと、接点の真上の実際の頂点の深さの差(m)。2026-12-02: 刃は手元ほど幅が広く、箱(一番広い所)で
								// 高さを決めると細い所では刃口が砥石から浮いた。毎フレーム実際の頂点で測り直す
	float m_grindAnchorY   = 0.0f;	// 今のフレームで刃を置いた中心の高さ(測る時の基準)
	float m_grindBoxDepth  = 0.0f;	// 〃 箱で求めた中心から最低点までの深さ
	static constexpr float GRIND_PRESS_LAMBDA = 14.0f;	// 押し当て/持ち上げの速さ(Damp率, 1/秒)
	static constexpr float GRIND_SPARK_RATE   = 240.0f;	// 全速時の研ぎ火花(個/秒)。1つ1つは細い粉=数で密な扇を作る(2026-10-26: 90 → 240。旧は粗い大粒が少数)
	//--- 研ぎの分段進捗(2026-10-19 試遊「研ぎが単調」→ ユーザー決定): 区域(NSEG)が研ぎ上がった瞬間に、その刃先に光芒(スターグリント)+小さな音。
	//    その後も、研ぎ上がった区域の刃先は時々きらっと光る(磨いた斜面が光を拾う)=見落としても「どこが済んだか」が刃を見れば分かる。
	//    工程リストの棒も区域の数の格子に分ける。面全体の完成は従来どおり SE_FACE_DONE(意味を分ける: 小=区域 / 大=面)。
	bool  m_grindSegWasDone[ForgingSim::NSIDES][ForgingSim::NSEG] = {};	// 前のフレームに研ぎ上がっていたか(立ち上がりの検出)
	struct Glint
	{
		int   seg;		// どの区域の刃先か
		float lenT;		// 区域の中の長手の位置 0..1
		float bornAt;	// 出た時刻(m_time)
		float life;		// 出ている秒
		float scale;	// 大きさ・明るさの倍率(仕上がった瞬間 = 1 / 時々のきらめき = 小)
		bool  atWheel;	// true = 砥石に当たっている側の刃先 / false = カメラに近い側の刃先
		bool  atHammer = false;	// true = 鎚の頭に付いて動く(溜めが PERFECT に届いた合図。seg/lenT/atWheel は使わない)
	};
	std::vector<Glint> m_glints;					// 今出ている光芒
	float m_twinkleTimer = 0.0f;					// 次の「時々のきらめき」までの秒
	void  ResetGrindSegments();						// 上を初期化(ResetRunState)
	void  SpawnGlint(int seg, float lenT, float life, float scale, bool atWheel);
	void  UpdateGlints(float dt);					// 寿命切れを消し、研ぎ上がった区域に時々きらめきを出す(砥石の工位にいる間)
	static constexpr float GRIND_SEG_FLASH_SEC   = 0.5f;	// 区域が仕上がった瞬間の光芒が出ている秒(膨らんで消える)
	static constexpr float GLINT_TWINKLE_SEC     = 0.35f;	// 時々のきらめきが出ている秒(仕上がりの光より短い)
	static constexpr float GLINT_TWINKLE_SCALE   = 0.45f;	// 時々のきらめきの大きさ・明るさ(仕上がりの光=1 に対する比)
	static constexpr float GLINT_TWINKLE_GAP_MIN = 0.8f;	// きらめきの間隔(秒)の下限。毎回ランダム=規則的に点滅しない
	static constexpr float GLINT_TWINKLE_GAP_MAX = 2.0f;	// 〃 上限
	static constexpr int   GLINT_MAX             = 16;		// 同時に出る光芒の上限(念のため)
	//--- 研ぎの自動仕上げ(2026-11 審査会: 初めての人が「最後の数か所」を探して止まった)。面の研ぎが m_grindAutoFinish に届いたら、
	//    残りは刃の根元 → 切っ先へ GRIND_SWEEP_SEC かけて1セルずつ仕上がる(磨いた面が根元から光って走る + 光芒が付いて行く)。
	float m_grindAutoFinish = 0.85f;					// この割合まで研いだら残りは自動で仕上がる(F5 で調整。1 = 自動仕上げなし)
	//--- 研ぎの見た目(2026-12-13 審査会 12-12「研いでも変化が見えない」→ UI なしで進み具合が分かる様に)。F5 で調整、forge_tuning.txt "grindlook2"(旧 "grindlook" は4値=値の意味が違うので読まない)
	//    研ぎの工程に入ってから磨くまで(焼き戻しの前)、研いでいない鋼は暗く艶なし / 研いだ所は明るく艶あり = 研いだセルが刃の長手で光って見える
	float m_grindUngroundTint  = 0.55f;	// 研いでいない鋼の明るさ(鍛えた肌の色に掛ける。小 = 暗い = 研いだ所との差が大きい)
	float m_grindUngroundRough = 0.60f;	// 研いでいない鋼の粗さ(大 = 艶なし)
	float m_grindPolishRough   = 0.12f;	// 研いだ鋼の粗さ(小 = 炉の火や部屋がくっきり映る)。焼き戻し前の「磨き」の粗さ(PS_Wp POLISHED_ROUGH)とは別
	float m_grindThick     = 2.0f;	// 研ぐ前の刃の厚み(完成形の何倍か)。研ぐほど 1 倍へ。砥石の上でだけ(線の太さ = 厚みとして見える)
	float m_grindWave      = 0.15f;	// 研ぐ前の厚みのうねり(倍率の揺れ。0 = 平ら)= 表面がまだ整っていない
	float m_grindTipRound  = 0.5f;	// 研ぐ前の切っ先の丸さ(切っ先の帯を引っ込める割合。0 = 尖ったまま)
	static constexpr float GRIND_TIP_ZONE   = 0.06f;	// 切っ先の帯(刃の長さ比)= 引っ込める範囲
	static constexpr float GRIND_TIP_CAP    = 0.04f;	// 丸い切っ先が厚み 0 からいっぱいに立ち上がる長さ(刃の長さ比)
	static constexpr float GRIND_WAVE_COUNT = 3.0f;	// うねりの山の数(刃の長さあたり)
	float m_grindSweepAt[ForgingSim::NSIDES] = { -1.0f, -1.0f };	// その面の仕上げが始まった時刻(m_time)。負 = まだ / もう済んだ
	bool  m_grindSweepDone[ForgingSim::NSIDES] = {};	// その面の自動仕上げをもう使ったか(1回だけ。済んだ面を2度走らせない)
	static constexpr float GRIND_SWEEP_SEC        = 0.8f;	// 根元 → 切っ先 を走り切る秒
	static constexpr int   GRIND_SWEEP_GLINT_STEP = 2;		// 光芒を何セルごとに出すか(全セルだと上限 GLINT_MAX に当たる)
	void  UpdateGrindSweep(int faceSide);			// 自動仕上げの開始判定と、走っている間のセルの仕上げ
	bool  GrindRootAtLowEnd();						// 刃の根元(幅の広い端)が長手の小さい側(セル 0)にあるか。モデルの形から1回だけ求める
	int   m_grindRootLow = -1;						// その答えの記録(-1 = まだ求めていない / 0 / 1)
	void  DrawGrindGlints();							// 光芒(スターグリント, PS_Glint)を刃先に、カメラ向きの板で加算
	bool  GrindSegGlintPos(int seg, float lenT, bool atWheel, DirectX::XMFLOAT3& out);	// 光芒を出す点 = 区域の長手の lenT の位置 × 刃先
	static constexpr float GLINT_SIZE        = 0.10f;	// 光芒の大きさ(半径, m)。一番大きくなった時
	static constexpr float GLINT_SPIN        = 0.6f;	// 出ている間に回る角度(rad)=きらっと光る動き
	static constexpr float GLINT_BRIGHT      = 6.0f;	// 光芒の明るさ(HDR。加算でブルームに乗る)
	static constexpr float GLINT_TOWARD_CAM  = 0.03f;	// 刃の表面からカメラ側へ浮かせる距離(m)=刃にめり込んで半分隠れない様に
	static constexpr float GRIND_SEG_SE_VOLUME = 1.0f;	// 区域が仕上がった時の音の大きさ。研ぎのループ音(シャー)に埋もれない様に最大(音そのものの大きさは合成音の LEVEL)
	static constexpr float GRIND_DONE_SPARK_FACTOR = 0.15f;	// 研ぎ上がった所を研ぐと火花はこの割合まで細る(削る金属がもう無い)
	static constexpr float GRIND_PARTIAL_DULL      = 0.5f;	// 研ぎの途中の接点は、進みのこの割合まで火花が鈍る(研ぎ上がった所 = 1 と段差を付ける=済が一目で分かる)
	static constexpr float GRIND_DONE_VOL_MUL      = 0.5f;	// 〃 研ぐ音の大きさの倍率(手応えが無い)
	static constexpr float GRIND_DONE_PITCH_MUL    = 1.3f;	// 〃 研ぐ音の高さの倍率(上滑りする軽い音)
	static constexpr float GRIND_SPARK_DIP       = -0.25f;	// 火花の向きの下向き成分(接線の少し下へ。砥石の縁に沿って落ちる)
	static constexpr float GRIND_SPARK_SPREAD    = 0.10f;	// 火花が広がる円錐の半角(rad)。研ぎの火花は砥石の接線に沿った細い扇(2026-10-26: 0.30 → 0.10)
	static constexpr float GRIND_SPARK_SPEED_MIN = 4.0f;	// 火花の速さ(m/秒)。砥石の縁の速さで弾き出される=速い(2026-10-26: 2..4.5 → 4..8)
	static constexpr float GRIND_SPARK_SPEED_MAX = 8.0f;
	void  UpdateGrind(float tick, bool inputOn);	// 研磨の入力・物理・火花・音

	//--- 淬火と終幕(QuenchStep が進みを渡し、ここが見た目/音を担当)
	// 淬火の動き(ユーザー同意 2026-10-06): ①刃を下へ立てる(長軸まわりに90°) ②刃から水へ切り込む ③水中で刃の向きに上下に揺する(左右に振ると刃が曲がる=上下が正しい。2026-10-06 訂正: 長手の前後は槽の両端に当たった)。
	//   ③の理由: 入った直後の鋼は蒸気の膜に包まれて冷えにくい(蒸気膜段階 / vapor blanket。ライデンフロスト現象)。
	//   揺すって膜を破ると、泡立って一気に冷える段階(核沸騰)へ早く進み、冷え方が均一になる。
	float m_quenchTurn = 0.0f;						// 刃を立てた割合 0..1(①)
	float m_plunge    = 0.0f;						// 刃が水へ沈んだ割合 0..1(②)
	float m_agitate   = 0.0f;						// 上下の揺すりの今のずれ(m)(③)
	bool  m_quenchContact = false;					// 刃が水面に触れたか(音/蒸気/急冷はここから)
	static constexpr float QUENCH_TURN_ANGLE   = DirectX::XM_PIDIV2;	// 立てる角(長軸まわり)。90° = 刃が真下
	static constexpr float QUENCH_TURN_LIFT    = 0.06f;	// 立てる時に少し持ち上げる高さ(m。予備動作 / anticipation)
	//--- ③ 揺するのは玩家(ユーザー決定 2026-10-07): マウスの上下 = 刃の上下。持続して揺すると蒸気の膜が破れ核沸騰へ。
	//    揺すらなくても膜は温度が下がれば自然に破れる=止まらない(失敗の仕組みは作らない)。ただ遅く、評価が少し下がる。
	float m_stirTarget = 0.0f;						// マウスで動かした刃の高さの目標(m)。m_agitate は水の抵抗でこれを追う
	float m_filmBreak  = 0.0f;						// 膜沸騰中に刃が動いた道のりの合計(m)。FILM_BREAK_WORK で膜が破れる
	float m_filmTime   = 0.0f;						// 膜沸騰が続いた秒(評価: 早く破るほど良い)
	float m_stir01     = 0.0f;						// 今の揺する速さ 0..1(核沸騰の激しさと冷えの速さに効く)
	float m_quenchStartHeat = 0.0f;					// 入水した時の温度(淬火の完成度 % の起点)
	static constexpr float QUENCH_STIR_RANGE   = 0.04f;	// 刃を上下できる幅(m。片側)。上げても刃が水から出ない程度
	static constexpr float QUENCH_STIR_SENS    = 0.0006f;	// マウス 1px → 刃の高さ(m)
	static constexpr float QUENCH_STIR_FOLLOW  = 12.0f;	// 刃が目標を追う速さ(Damp率, 1/秒。水の抵抗で少し遅れる)
	static constexpr float QUENCH_STIR_RETURN  = 1.5f;	// 手を止めると目標が中央へ戻る速さ(Damp率, 1/秒)
	static constexpr float FILM_BREAK_WORK     = 0.25f;	// 膜を破るのに要る刃の道のり(m)
	static constexpr float STIR_FULL_SPEED     = 0.25f;	// この速さ(m/秒)で揺すると m_stir01 = 1
	static constexpr float STIR_SPEED_LAMBDA   = 8.0f;	// m_stir01 の追従(Damp率, 1/秒)
	float QuenchScore() const;						// 淬火の出来 0..1(膜を早く破るほど高い。出来栄えに小さく効く)

	//--- 焼き戻し(2026-10-19 ユーザー決定 / 現実の工程): 焼入れで硬く脆くなった刃を、炉の炭の「上」で軽く温める。
	//    表面の酸化膜の色が 銀 → 麦わら → 茶 → 紫 → 青 と進み、刃の中央(背)から両側の刃先へ流れる(差別焼き戻し)。
	//    玩家は「刃先の色」を見て、火ばさみで取り出して(Q)止める。温度は上げない(赤くなるまで熱すると焼入れが消える)。
	//    2026-10-19 玩法(ユーザー決定): 刃を炭の上で左右(長手方向)に滑らせる。色が進むのは「炭の一番熱い所の真上」の所だけ
	//    =止めていると一か所だけ青くなる。刃先全体を同じ色に揃え、全部が麦わら〜茶の間で取り出す(現実の鍛冶も刃を動かし続ける)。
	//    m_temperCell[c] = 長手のセル c の刃先の色の位置 0..1(0 = 銀 … 1 = 灰)。色の表は TEMPER_COLOR_TABLE(PS_Wp も同じ表を読む)
	float m_temperCell[ForgingSim::NL] = {};
	float m_temperU      = 0.5f;					// 刃の滑り位置 0..1(どこが炭の中心の上に来るか。マウス左右/左スティック)
	float m_temperPoseW  = 0.0f;					// 焼き戻しの構え(火ばさみで持ち上げて起こす)の重み 0..1。工位で持っている間 1 へ、離れると 0 へなめらかに=置いた/取った瞬間に跳ばない
	bool  m_temperStarted = false;					// 焼き戻しで刃を炉の上に置いた(取り出し=完了の判定はこの後だけ。水槽から運ぶ時は関係ない)
	bool  Tempering() const;						// 今の工程が焼き戻しか(炉の工位の振る舞いを工程で分ける=加熱と衝突しない)
	bool  TemperHolding() const;					// 焼き戻しで火钳で刃を炭の上に構えている(工位にいる間 + 出入りの過渡中)。火钳の描画と構えの重みが使う
	bool  m_exitFromTemper = false;				// 構えたまま工位を出た → 出終わったら専用の拍子表(Q = 持ち上げ / E = 置いて火钳を腰へ)
	float TemperAvg() const;						// 刃先の色の平均(取り出してよいかの判定)
	float TemperCellScore(float t) const;			// 1セルの出来 0..1(麦わら〜茶 = 1 / 銀に近い = 脆い / 紫・青 = 柔らかい)
	float TemperScore() const;						// 焼き戻しの出来 0..1 = 全セルの平均(揃っていないと下がる=ムラも評価)
	float TemperLenCoord();							// 炭の中心の真上に来ている刃のローカル長手位置(セル単位 0..NL)。研ぎの GrindLenCoord と同じ考え方
	void  UpdateTemper(float tick, bool inputOn);	// 滑らせる入力 + 炭の上での色の進み(炉の工位・焼き戻しの工程だけ)
	void  DrawTemperChart();						// 色見本(焼き戻しの色の並び + 良い範囲。指針は無い=色は刃を見て判断する)
	// 焼き戻しの色の表 { 位置 t, R, G, B }(線形の色。鋼の地色に掛ける)。並びは現実の順: 銀→淡い麦わら→濃い麦わら→茶→紫→濃い青→淡い青→灰
	static constexpr int   TEMPER_KEYS = 8;
	static constexpr float TEMPER_COLOR_TABLE[TEMPER_KEYS][4] = {
		{ 0.00f, 1.00f, 1.00f, 1.00f },	// 銀(まだ膜が無い)
		{ 0.20f, 0.95f, 0.85f, 0.55f },	// 淡い麦わら(約220℃)
		{ 0.35f, 0.85f, 0.65f, 0.30f },	// 濃い麦わら(約240℃)
		{ 0.45f, 0.65f, 0.40f, 0.20f },	// 茶(約260℃)
		{ 0.60f, 0.45f, 0.22f, 0.40f },	// 紫(約280℃)
		{ 0.75f, 0.18f, 0.22f, 0.55f },	// 濃い青(約300℃)
		{ 0.90f, 0.35f, 0.55f, 0.75f },	// 淡い青(約320℃)
		{ 1.00f, 0.55f, 0.58f, 0.62f },	// 灰(色を過ぎた)
	};
	static constexpr float TEMPER_RATE        = 0.055f;	// 炭の中心の真上での色の進み(1/秒)。動かし続けると各セルは約3割の時間だけ真上に来る→全体が茶まで約23秒(2026-10-22: 0.032=約40秒 → 1回3分に短縮)
	static constexpr float TEMPER_HEAT_SPREAD = 3.0f;	// 熱い所の広がり(セル数, ガウスのσ)。小=一点だけが進む(揃えるのが難しい)
	static constexpr float TEMPER_U_MIN       = 0.0f;	// 滑らせ位置の範囲(0 = 一番奥へ押し込んだ所)
	static constexpr float TEMPER_U_MAX       = 1.0f;	// 1 = 一番手前へ引き出した所
	static constexpr float TEMPER_PUSH_FRAC   = 0.6f;	// u = 0 で加熱の置き場所より奥へ押し込む量(全長比)=手前の端も炭の中心の上へ来る(2026-10-19: 手前が焼けなかった)
	static constexpr float TEMPER_PULL_FRAC   = 0.6f;	// u = 1 で加熱の置き場所より手前へ引き出す量(全長比)
	static constexpr float TEMPER_POSE_LAMBDA = 4.0f;	// 構えに入る/戻る速さ(Damp率, 1/秒)
	static constexpr float TEMPER_TONGS_OUT   = 0.35f;	// 火ばさみの柄を炉口の外(カメラ側)へ出す長さ(m)
	static constexpr float TEMPER_TONGS_RISE  = 0.25f;	// 〃 上へ上げる高さ(m)=柄が炭床・炉の縁を突き抜けない
	static constexpr float TEMPER_TILT        = 0.6f;	// 刃を長軸まわりに傾けてカメラへ面を向ける角度(rad)=色が見える。鍛冶も刃を起こして色を見る
	static constexpr float TEMPER_FILM_FULL   = 0.2f;	// 色の膜がこの位置で「はっきり付いた」とみなす(PS_Wp: 膜の部分は光を拡散=周りが暗くても色が見える)
	static constexpr float TEMPER_BELLOWS_MUL = 2.5f;	// ふいごを踏むと速く進む倍率(速い分、行き過ぎやすい)
	static constexpr float TEMPER_SPINE_LEAD  = 0.6f;	// 刃の中央(背)は刃先よりこの割合だけ先に進む(差別焼き戻し: 背は青=粘り / 刃先は麦わら=硬さ)
	static constexpr float TEMPER_IDEAL_MIN   = 0.25f;	// 刃先の色の良い範囲の下限 = 麦わら色(淡い麦わら 0.20 と濃い麦わら 0.35 の間)
	static constexpr float TEMPER_IDEAL_MAX   = 0.50f;	// 〃 上限 = 茶。これを越えると紫・青(柔らかすぎ)
	static constexpr float TEMPER_COUNT_MIN   = 0.15f;	// これ未満で取り出しても「まだ色が変わっていない」=工程は終わらない。淡い麦わらが見え始める所(0.10 では銀のままで終われて「何も起きない」と見えた)
	static constexpr float TEMPER_LIFT        = 0.08f;	// 焼き戻しの間、刃を炭床の上へ浮かせる高さ(m)=火の中に入れない
	static constexpr float QUENCH_FILM_TIME_BEST  = 1.0f;	// 膜沸騰がこれ以下で破れたら満点(秒)
	static constexpr float QUENCH_FILM_TIME_WORST = 6.0f;	// これ以上(=放置で自然に破れた位)なら 0 点(秒)
	float IronLowestY();							// 今の鉄の一番低い点の高さ(箱の8隅をワールドへ。水面に触れたかの判定)
	bool  HoldingAtTrough() const;					// 水槽で火钳が鉄を挟んで構えている(水槽の工位、または入る途中)
	// 水槽での火钳の柄の向き = 口から「上へ RISE・手前へ OUT」の点へ(比 = 傾き。約60°で手前の縁を越える)
	static constexpr float TROUGH_TONGS_RISE = 0.60f;
	static constexpr float TROUGH_TONGS_OUT  = 0.35f;
	float m_letterbox = 0.0f;						// 上下黒帯の入り具合 0..1
	static constexpr float QUENCH_MIN_TEMP  = 0.55f;	// これ未満では淬火できない(焼きが入らない)
	static constexpr float PLUNGE_DEPTH     = 0.40f;	// 構え位置から沈む深さ(水面の下まで)

	//--- 淬火の沸騰(ユーザー要望 2026-10-07:「熱い物を水に入れた爆発感」)。見た目は全部「鉄の温度と沸騰の段階」から出す
	//    (アニメのフレームに紐付けない=状態駆動の VFX)。実際の焼入れの冷え方の3段階:
	//      蒸気膜段階(膜沸騰 / film boiling): 入った直後、鋼が蒸気の膜に包まれて冷えにくい(ライデンフロスト現象)。
	//                                       揺すり始める(膜が破れる)か、温度が LEIDENFROST_TEMP を下回るまで。
	//      核沸騰(nucleate boiling)          : 膜が破れ、表面で泡が激しく沸く。一番速く冷え、蒸気も一番多い。
	//      対流(convection)                  : BOIL_END_TEMP を下回ると沸騰が止み、水の流れでゆっくり冷える。
	enum class BoilStage { None, Film, Nucleate, Convection };
	BoilStage m_boilStage = BoilStage::None;
	float m_boil         = 0.0f;					// 沸き立ちの強さ 0..1(蒸気の量・水面の泡立ちが読む)
	DirectX::XMFLOAT3 m_bladeLineA = { 0, 0, 0 };	// 刃が水面を切る線の両端(蒸気/水しぶき/泡立ちの位置)
	DirectX::XMFLOAT3 m_bladeLineB = { 0, 0, 0 };
	static constexpr float LEIDENFROST_TEMP     = 0.45f;	// これを下回ると蒸気の膜が保てない(温度は 0..1 の正規化値)
	static constexpr float BOIL_END_TEMP        = 0.15f;	// これを下回ると沸騰が止む
	static constexpr float FILM_COOL_RATE       = 0.04f;	// 膜沸騰中の冷え(/秒。膜が断熱するので遅い)
	static constexpr float NUCLEATE_COOL_RATE   = 0.08f;	// 核沸騰中の冷え(/秒。揺すらない時)
	static constexpr float NUCLEATE_STIR_BONUS  = 1.0f;		// 全力で揺すると核沸騰の冷えがこの割合だけ速くなる(新しい冷水が刃に当たる)
	static constexpr float NUCLEATE_CALM_BOIL   = 0.6f;		// 揺すらない時の核沸騰の激しさ(全力で揺すると 1)
	static constexpr float CONVECTION_COOL_RATE = 0.05f;	// 対流の冷え(/秒)
	static constexpr float FILM_BOIL            = 0.35f;	// 膜沸騰の沸き立ち(核沸騰の最大 = 1 に対して。静かに「シュー」)
	static constexpr float BOIL_FOLLOW_LAMBDA   = 6.0f;		// m_boil が段階の目標へ追従する速さ(Damp率, 1/秒)
	static constexpr float STEAM_RATE           = 220.0f;	// 沸き立ち 1 の時の蒸気(個/秒)
	static constexpr float STEAM_SPREAD         = 0.06f;	// 刃の線から蒸気が湧く幅(m)
	static constexpr int   STEAM_BURST          = 160;		// 入水の瞬間に一度に噴く蒸気(個)
	static constexpr float STEAM_BURST_SPEED    = 2.2f;		// その噴き出しの速さ(通常の蒸気に対する倍率)
	static constexpr int   SPLASH_COUNT         = 120;		// 入水の瞬間に跳ねる水しぶき(個)
	static constexpr float SPLASH_SPEED         = 2.5f;		// 水しぶきの速さ(m/秒)
	static constexpr float QUENCH_SHAKE         = 0.6f;		// 入水の瞬間のカメラの揺れ(m_shake。打撃と同じ減衰振動)
	void  UpdateBoil(float tick);					// 段階の遷移・段階ごとの冷え・沸き立ちの追従(UpdatePlay)
	void  UpdateBladeWaterline();					// 刃の長軸の両端を水面の高さへ(m_bladeLineA/B)
	void  OnQuenchContact();						// 刃が水面に触れた瞬間: 音・噴き出す蒸気・水しぶき・揺れ・水面の大波

	//--- 水槽の水面 = 2D 波動方程式の高さ場(Physics/WaterSim。ユーザー要望 2026-10-07:「本物の水の波」)。
	//    刃が入る/揺する/沸騰の泡 が水面を押し、波は自分で広がって槽の壁で跳ね返る。高さは毎フレーム
	//    小さな貼图(R32_FLOAT)で GPU へ送り、VS_Water が格子の頂点を上下させ、PS_Water が法線を求める。
	WaterSim m_waterSim;
	std::unique_ptr<Texture> m_waterHeightTex;		// その高さ(WaterSim::NX × NZ)
	float m_bubbleAcc    = 0.0f;					// 沸騰の泡の端数(フレームをまたいで持ち越す)
	float m_prevAgitate  = 0.0f;					// 前フレームの揺すりのずれ(刃が上下に動いた量で水を押す)
	static constexpr float WATER_ENTRY_PUSH    = -0.035f;	// 刃が入った瞬間に刃の線で水面を押し下げる量(m)
	static constexpr float WATER_PUSH_RADIUS   = 0.05f;		// 刃が押す幅(m)
	static constexpr float WATER_STROKE_PUSH   = 0.8f;		// 揺すり: 刃が上下に動いた量(m) → 水面を押す量(m)の比(刃が下がると周りの水が押し上がる)
	static constexpr float WATER_BUBBLE_RATE   = 70.0f;		// 沸き立ち 1 の時の泡(個/秒)
	static constexpr float WATER_BUBBLE_PUSH   = 0.006f;	// 泡1つが水面を持ち上げる量(m)
	static constexpr float WATER_BUBBLE_RADIUS = 0.025f;	// 泡1つの大きさ(m)
	static constexpr float WATER_BUBBLE_SPREAD = 0.04f;		// 泡が湧く、刃の線からの幅(m)
	void  UpdateWaterSim(float tick);				// 刃/泡で水面を押し、波を進める(Update。どの状態でも)
	void  WorldToWaterLocal(const DirectX::XMFLOAT3& p, float& u, float& v) const;	// ワールド → 水面の板のローカル(-1..1)
	static constexpr float LETTERBOX_RATIO  = 0.12f;	// 黒帯1本の最大の高さ(画面高さ比)
	void  DrawSteam();								// 蒸気を柔らかいビルボードで描く
	void  DrawLetterbox();							// 上下の黒帯(映画的な終幕)

	//--- 主人公の独白(負向フィードバック)。打撃ポップアップと同じ枠を使う。
	void  Say(const char* text, unsigned int col);

	//--- 温度(0=冷たい 〜 1=白熱)は鉄そのものの状態なので m_forging(ForgingSim)が所有する。
	//    読むのは m_forging.Heat()。玩家がどこに居ても(走動中も)自然冷却が進む。

	//--- 鍛造される鉄の状態＋物理は Physics/ForgingSim に切り出した。
	//    (格子・高さ場・目標形・成形進捗・損傷、および打撃による変形演算を全て所有)
	//    SceneForge は m_forging へ「打撃を適用/状態を読む」だけ。玩家の動作は ForgeStep。
	ForgingSim m_forging;
	float m_match  = 0.0f;			// 成形の進捗(平均) 0..1。表示用に SceneForge が保持
	//--- 照準: 金床では鎚は打撃点(画面中心)に固定、鉄が滑って来る(KCD2式 "Move workpiece")。ハンマーの真下のセル
	int   m_aimI = ForgingSim::NL / 2, m_aimJ = ForgingSim::NW / 2;	// 現在照準しているセル
	bool  m_aimValid = false;					// 準心が板の上にあるか(金床は常に true=空振り無し。フォールバックの射線判定のみ外れ得る)
	DirectX::XMFLOAT3 m_aimWorld = { 0, 0, 0 };	// 打撃点のワールド座標(金床では砧面の中心に固定)
	DirectX::XMFLOAT3 m_camFwd = { 0, 0, 1 };	// 現在のカメラ正前方(照準射線に使う)
	void  UpdateMouseLook();		// マウス移動を視角(yaw/pitch)へ累積(再センタリング方式)
	void  UpdateCursorVisibility();	// OS の光標を出すか(毎フレーム1か所で決める): メニュー/タイトルでキーボード・マウス操作中 or 設計者用パネル(F2/F4/F5)
	bool  ReadMouseDelta(float& dx, float& dy);	// このフレームのマウスの移動量(px)。光標を中心へ戻す。スティックは使う側が InputActions から足す
	void  UpdateAim();				// 準心射線を板と交差させ m_aimI/J/World を更新

	//--- 一人称の「走動モード」(工位に着く前に工坊を歩く) ---
	// 二模式切替: 走動中=ApplyWalkCamera(玩家目線), 工位=ApplyCamera(調校済みの鍛造framing)。
	Player m_player;					// 歩き回るプレイヤ本体(位置/向き/速度/可互動を持つ)
	bool   m_walkMode   = false;		// true=走動モード / false=工位(鍛造)モード。E互動で工位へ入る
	float  m_walkPitch  = 0.0f;			// 走動カメラの上下(pitch)累積。左右(yaw)は m_player が持つ
	float  m_walkFloorY = 0.0f; // Stage floor elevation, loaded from forge_tuning.txt.
	float  m_walkEyeH   = 1.45f;			// 目線の高さ(玩家足元からカメラまで, m)。2026-11-30 ユーザー: 主人公は矮人 = 1.45(1.3 は低すぎた。旧 1.6 = 人)。全工位・走動・試し切りがこの1つの値を使う
	float  GroundUnder(float x, float z);	// その場所の足元の高さ: 家の中 = 床(m_walkFloorY) / 外 = 外の地面(CutGroundY。床より約16cm低い)
	static constexpr float FOOT_FOLLOW_RATE = 12.0f;	// 足の高さが地面の段差へ追い付く速さ(Lerp::Damp の lambda)。敷居を越える時に目が瞬間移動しない様に
	float  m_walkSens   = 0.0017f;		// 走動時マウス感度(rad/px)。UpdateMouseLook と同値で統一
	float  m_walkPitchLim = 1.3f;		// 上下視角の制限(rad)≒74°。真上/真下でひっくり返るのを防ぐ
	float  m_walkSpeed  = 4.0f;			// 走動速度(単位/秒)。2026-10-22: 3.0 → 4.0(1回3分に短縮)。毎フレーム m_player へ渡す(F5で調整)
	void   UpdateWalkLook();			// 走動時: マウスを玩家yaw(左右)とカメラpitch(上下)へ
	void   ApplyWalkCamera();			// 走動時: カメラを玩家の目線に置く一人称カメラ

	//--- 走動 ⇔ 工位 の過渡(移動アニメ)。E で入る/E で出る。取り消し不可(入力は捨てる)。
	//    カメラを「開始時に画面に映っていた視点」から「到着先の視点」へ補間する。
	//    位置は線形補間、向きは yaw/pitch 角で補間(ベクトルの線形補間だと真後ろ向き時に潰れて跳ぶ)。
	//    到着先は毎フレーム実際のカメラ関数(ApplyCamera/ApplyWalkCamera)から取る=着いた瞬間に画が跳ばない。
	enum class ModeTrans { None, Enter, Exit };
	ModeTrans m_modeTrans = ModeTrans::None;
	float  m_transTimer = 0.0f;				// 経過秒
	float  m_transDur   = 1.0f;				// 今回の長さ(秒)=距離 / m_transSpeed を MIN..MAX に収める
	DirectX::XMFLOAT3 m_transFromEye = { 0,0,0 }, m_transFromFwd = { 0,0,1 };	// 開始時の視点(スナップショット)
	//    2026-10-25 試遊(10-23)の「過渡が遅い」で短縮: 速さ 2→3、最短 1.0→0.6、最長 2.0→1.2。F5「動き」で調整・tuning に保存
	float  m_transSpeed    = 3.0f;			// 過渡の移動速さ(単位/秒)。遠いほど長くなる
	float  m_exitStepBack  = 0.6f;			// 退出時、工位の視点から金床と反対側へ下がる距離(=一歩)
	float  m_transMinTime  = 0.6f;			// 過渡の最短(秒。近くても一瞬で飛ばない)
	float  m_transMaxTime  = 1.2f;			// 過渡の最長(秒。遠くても待たせすぎない)
	bool   Transitioning() const { return m_modeTrans != ModeTrans::None; }
	//--- 家の中から藁人形へ入る時の道(2026-11-10 ユーザー: チュートリアルの試し切りで、カメラが壁を突き抜けて飛んだ)。
	//    扉の前へ歩いて扉の方を向く → 扉が開く(本物の扉 m_door を開ける)→ 外へ出る → 藁人形の正面へ回り込む。
	static constexpr float ROUTE_DOOR_STAND = 1.3f;		// 扉の前に立つ距離(m)。扉は室内へ開くので、扉の幅より離れて立つ
	static constexpr float ROUTE_DOOR_OUT   = 1.2f;		// 扉を出てから立つ距離(m)
	static constexpr float ROUTE_DOOR_HOLD  = 0.25f;	// 扉が開き切ってから歩き出すまでの間(秒)
	bool  m_doorRoute       = false;			// この過渡は扉を通る
	bool  m_doorRouteOpened = false;			// 扉を開けた(1回だけ)
	DirectX::XMFLOAT3 m_routeIn{ 0, 0, 0 }, m_routeOut{ 0, 0, 0 }, m_routeDoor{ 0, 0, 0 };	// 扉の内側・外側に立つ点 / 扉の中心
	float m_routeSeg[4] = {};					// 区間の秒: 扉の前へ / 扉が開く間 / 外へ / 藁人形の正面へ
	bool  PlanDoorRoute();						// 家の中から試し切りへ入る時だけ道を作る(作れたら true)
	void  ApplyDoorRouteCamera();				// その道に沿ったカメラ
	bool   m_gripAfterExit = false;	// 工位を Q/X で出た=出終わったら続けて鉄を掴む(E で出た時は false)
	void   BeginEnterStation(Station s);	// 走動→工位の過渡を開始(刃もその工位へ置く)
	static DirectX::XMFLOAT3 BedLongAxis(float yaw, const float size[2]);	// 炭床/水面の四角の長辺の水平方向
	void   SetupStationView(Station s);		// 工位の視点方向などを玩家の今の位置から決める(置く拍子表が置き場所の向きを先に知る為にも使う)
	void   BeginExitStation();			// 工位→走動の過渡を開始(玩家を工位の一歩手前へ置き、刃を手に持つ)
	void   UpdateModeTrans(float tick);	// 計時を進め、終わったら walkMode を切り替える
	void   ApplyViewCamera();			// 今の状態のカメラを適用(過渡中は補間、他は走動/工位)
	void   ApplyTransCamera();			// 過渡中のカメラ(開始視点→到着先の補間)
	void   TargetViewPose(DirectX::XMFLOAT3& eye, DirectX::XMFLOAT3& fwd);	// 過渡の到着先の視点を計算
	float  TransDuration();				// 開始視点→到着先の距離から過渡の長さを決める

	//--- 走動中の互動(インタラクト, SceneForge/Interaction.cpp)。
	//    2つの判定が両方 true の物件だけ「E」提示を出し、E で互動できる:
	//      ①範囲: 玩家の足元が物件の「互動範囲の箱」(物件のワールドAABBを水平に reach だけ広げた箱)の中
	//      ②視線: 目線の射線が物件の箱(m_lookPad だけ膨らませた)に当たる(照準と同じ AimSystem::Raycast)
	//    物件と行為の対応は表 INTERACTABLES(データ)。新しい互動は表に1行足す+行為を1つ書くだけ。
	enum class InteractAction { EnterStation, GripIron, ToggleDoor };
	struct Interactable
	{
		const char*    propKey;	// どのプロップか(配置は stage_layout.txt に従う=箱も自動で追従)。扉は家の部品なので DOOR_KEY
		InteractAction action;	// E で何をするか
		Station        station;	// EnterStation の時に入る工位(他の行為では使わない)
		float          reach;	// 互動範囲: 物件の箱から水平にどこまで離れても届くか(単位)
	};
	static const Interactable INTERACTABLES[];
	static const int          NUM_INTERACTABLES;
	int   m_focus = -1;							// 今 E(使う)で互動できる物件(INTERACTABLES の番号。鉄以外)。-1=無し
	int   m_grabFocus = -1;						// 今 Q(掴む)で掴める鉄(INTERACTABLES の番号)。-1=無し。キーを分けた=狙いが少しずれても誤って工位に入らない
	DirectX::XMFLOAT3 m_grabPromptPoint = { 0,0,0 };	// 「Q 掴む」の提示を出す点(鉄の中心)
	float m_grabPromptAlpha = 0.0f;				// 同 フェード 0..1
	DirectX::XMFLOAT3 m_promptPoint = { 0,0,0 };	// 提示を出すワールド点(最後に注視した物件の中心)
	float m_promptAlpha  = 0.0f;				// 提示のフェード 0..1(出る/消えるをなめらかに)
	const char* m_promptLabel = "";				// 「E」の下の一言(最後に注視した物件の文言。PromptLabel)
	float m_promptLambda = 12.0f;				// フェードの速さ(Damp率, 1/秒)
	float m_lookPad      = 0.12f;				// 視線判定の箱を膨らませる量(細い鉄でも狙える様に)
	static constexpr float DOOR_PROMPT_HEIGHT = 0.9f;	// 扉の E の印を出す高さ(扉の下端から, m)= 取っ手の辺り。目の高さ 1.45 より下 = 画面の下寄りに出る
	bool  InteractEnabled(const Interactable& it) const;	// 今この互動ができる状況か(例: 鉄は手に持っていない時だけ掴める)
	int   InteractPriority(const Interactable& it) const;	// 視線が複数に当たった時の優先度(鉄は工位の箱の中にあるので鉄を優先)
	const char* PromptLabel(const Interactable& it) const;	// 「E」の下に出す一言(何が起きるか)
	bool  PropWorldBox(Prop& p, DirectX::XMFLOAT3& mn, DirectX::XMFLOAT3& mx);	// プロップのワールドAABB
	DirectX::XMFLOAT3 PropCenter(const char* key, const DirectX::XMFLOAT3& fallback);	// プロップのワールドAABBの中心(3D音の声源)。無ければ fallback
	DirectX::XMFLOAT3 CoalPos() const { return DirectX::XMFLOAT3(m_coalPos[0], m_coalPos[1], m_coalPos[2]); }	// 炉の火床(炉火の唸りの声源)
	void  UpdateListener();	// 3D音の聞き手=今のカメラ(ApplyViewCamera の後に毎フレーム)
	bool  InteractBox(const Interactable& it, DirectX::XMFLOAT3& mn, DirectX::XMFLOAT3& mx);	// 互動物件のワールドAABB(扉は今の角度で)
	void  UpdateInteract(float tick);			// 2判定→m_focus を決める(走動中のみ)
	void  DoInteract(const Interactable& it);	// E を押された物件の行為を実行
	void  DrawInteractPrompt();					// 物件の上に「E」ボタンを描く(HUD)
	void  DrawInteractBoxes();					// F4: 互動範囲の箱を線で表示(範囲内=緑)

	//--- 走動中の衝突(SceneForge/Collision.cpp)。玩家=足元の円。ぶつかる相手は形で2種類(Physics/Collision2D):
	//      道具=上から見た2Dの凸包 / 建物(整屋)=腰の高さで水平に切った断面の線分(壁線)。
	//    どちらも読込時にモデルから自動で作る(手で箱を置かない)=モデル差替え/配置変更で再調整不要。
	//    どの道具がぶつかるかは表 COLLIDERS(データ, キーの前方一致)。小物(火钳/鎚/廃鉄)は入れない。
	enum class HullShape { Whole, PerPiece };	// 凸包1つで包む / 繋がった塊ごとに1つずつ(石の山=石の間を塞がない)
	struct Collider
	{
		const char* keyPrefix;	// プロップキーの前方一致
		HullShape   shape;
	};
	static const Collider COLLIDERS[];
	static const int      NUM_COLLIDERS;
	Collision2D::World m_collision;				// 今フレームのワールドの衝突形状(XZ)。Player::Update に渡す
	bool  m_showCollision = false;				// 衝突の可視化(F4「衝突の形」。F4を閉じても表示し続ける。壁越しでも見える)
	static constexpr float PLAYER_BODY_HEIGHT = 1.7f;	// 人の背丈。これより高い部分(樹冠/梁)はぶつからない=凸包から外す。可視化の柱の高さも同じ
	static constexpr float COLLISION_DRAW_LIFT   = 0.02f;	// 可視化: 床と重ならない様に少し浮かせる(Zファイト防止)
	static constexpr float COLLISION_TOUCH_MARGIN = 0.02f;	// 可視化: 玩家の円がこの距離まで近ければ「接触中」(赤)
	static constexpr int   PLAYER_CIRCLE_SEGMENTS = 32;		// 可視化: 玩家の円を何角形で近似して描くか
	const Collider* FindCollider(const std::string& key) const;	// 表 COLLIDERS の行(載っていなければ nullptr=ぶつからない)
	void  BuildPropHull(Prop& p);				// 背丈以下の頂点(+動く部品)を床へ投影し、モデル空間の凸包を作る
	void  BuildPropHulls();						// 全プロップの凸包を作る(配置が決まった後=LoadLayout の後に1回)
	void  BuildCollisionWorld();				// 凸包/壁線/扉を今の配置でワールドへ運ぶ(毎フレーム。点が少ないので軽い)
	void  DrawCollision();						// 凸包の柱・壁線・玩家の円を線で描く(m_showCollision の時)
	//--- 建物の壁線: 家の三角形(扉を除く)を、体の高さ(床+m_wallSliceLowHeight〜背丈)の間で m_wallSliceStep ごとに切って合わせた線。
	//    切る高さ(家のモデル空間)は家の配置で変わるので、変わった時だけ切り直す(三角形は保持)。
	std::vector<DirectX::XMFLOAT3>     m_houseTris;		// 家の三角形(モデル空間, 3頂点ずつ)。Init で1回取得
	std::vector<Collision2D::Segment>  m_wallSegLocal;	// 断面の線分(家のモデル空間 XZ)
	float m_wallSliceLocalY = -1e30f;				// 一番低い切り口(家のモデル空間)。変化検出用
	float m_wallSliceStepUsed = -1.0f;				// 切った時の刻み。変化検出用
	float m_wallSliceLowHeight = 0.3f;				// 一番低い切り口(床から, m)。床の段差/敷居は拾わない高さ
	float m_wallSliceStep      = 0.3f;				// 切り口の間隔(m)。これより薄い張り出しは間をすり抜け得る
	static constexpr float WALL_RESLICE_EPS = 1e-3f;	// 切る高さがこれ以上変わったら切り直す(家のモデル空間)
	void  UpdateWallSlice(const DirectX::XMMATRIX& houseWorld);	// 必要なら壁線を切り直す
	void  InitBuildingCollision();					// 家の三角形・扉の蝶番/凸包を用意する(Init で1回)

	//--- 鉄の運搬(SceneForge/Carry.cpp)。鉄は「置かれた工位」から瞬間移動しない: 玩家が火钳で掴んで運ぶ。
	//    状態は m_carrying の1つだけ(手に持っている/いない)。火钳は普段は左腰に掛けてあり(ユーザーの設定)、
	//    鉄を掴む時に抜き、鉄を置くと腰へ戻る。
	//      掴む : 走動中に鉄を見て E(火钳は腰から自動で抜く)
	//      運ぶ : 鉄と火钳をカメラの前に描く(HeldPoint)
	//      置く : 工位を見て E → その工位に置いて入る
	//      鉄が無い工位で E → 入れない。主人公が鉄の在り処を言う(自動では動かない=玩家が自分で歩く)
	static constexpr const char* IRON_KEY = "Iron";	// 互動の表での鉄のキー(プロップではない)
	static constexpr const char* CUT_TARGET_KEY = "CutTarget";	// 互動の表での藁人形のキー(プロップではない。StationPropKey(TestCut) もこれ)
	//    手に持った時の見た目 = 一人称のビューモデル(first-person viewmodel)。鉄も火钳もカメラ基準で置く
	//    =どこを見ても画面上の構図が同じ(ユーザーの絵コンテ: 鉄は左下から右奥へ斜めに伸び、火钳は画面下から伸びて
	//    鉄の手前寄りを挟む)。
	float m_gripOff[3]    = { -0.20f, -0.30f, 0.70f };	// 火钳が鉄を挟む点(カメラから 右/上/前, world)
	float m_carryYaw      = 0.70f;					// 鉄の向き: 視線から右へ振る角(rad)。0=真っ直ぐ前
	float m_carryPitch    = 0.10f;					// 鉄の向き: 上へ起こす角(rad)
	float m_gripAlong     = 0.20f;					// 挟む位置: 鉄の手前の端から何割の所か(0=端 .. 1=奥の端)
	float m_tongsBase[3]  = { 0.10f, -0.85f, 0.20f };	// 火钳の柄の根元(カメラから 右/上/前)。画面の下の外=手元
	DirectX::XMFLOAT3 m_heldDir = { 0, 0, 1 };		// 手に持った鉄の長軸の向き(HeldPoint が毎回計算。WeaponRot が読む)
	//    ① 武器の揺れ(weapon sway): ビューモデルの「前方」はカメラの前方を Damp で少し遅れて追う
	//       =視点を振ると手の物が一瞬遅れて付いて来る(腕の重さ)。値が大きいほど機敏(遅れが小さい)。
	//    ② めり込み防止(depth range hack): ビューモデルは深度範囲を [0, VIEWMODEL_DEPTH_RANGE] に詰めて最後に描く
	//       =深度が常に場面より手前になり、床や壁にめり込まない(Quake/Source 系の古典的手法)。
	DirectX::XMFLOAT3 m_vmFwd = { 0, 0, 1 };		// ビューモデル用の(遅れて追う)前方
	bool  m_vmFwdInit = false;						// 初回/掴んだ瞬間はカメラの前方へ即合わせる
	float m_vmSwayLambda = 14.0f;					// 揺れの追従の速さ(Damp率, 1/秒。小=重く遅れる)
	static constexpr float VIEWMODEL_DEPTH_RANGE = 0.02f;	// ビューモデルの深度の上限(0..1 の手前 2%)
	void  UpdateViewmodelSway(float tick);			// m_vmFwd をカメラの前方へ追わせる(Update で毎フレーム)
	//    ③ 運んでいる時の歩き: 重い鉄を持つので遅くなる + 歩みに合わせて手の物が上下に揺れる(view bobbing)。
	//       揺れの位相は「時間」でなく「歩いた距離」で進める=速く歩けば速く揺れ、止まれば止まる(足取りと一致)。
	//       上下は1歩に1回、左右はその半分の周波数=小さな∞字を描く(日本のゲームでよく見る歩きの手応え)。
	float m_carrySpeedMul = 0.75f;					// 運んでいる時の歩く速さの倍率(1=普段通り)。2026-10-22: 0.6 → 0.75(1回3分に短縮)
	float m_bobAmp        = 0.015f;					// 上下の揺れ幅(world)
	float m_bobSideAmp    = 0.008f;					// 左右の揺れ幅(world)
	float m_bobPerMeter   = 1.6f;					// 1m 歩く間の揺れ(上下)の回数=歩幅の逆数
	float m_bobPhase      = 0.0f;					// 揺れの位相(回数。歩いた距離 × m_bobPerMeter)
	float m_bobWeight     = 0.0f;					// 揺れの強さ 0..1(歩き出し/止まりで Damp=急に始まらない)
	static constexpr float BOB_FADE_LAMBDA = 8.0f;	// 揺れの出入りの速さ(Damp率, 1/秒)
	static constexpr float BOB_MOVE_EPS    = 1e-4f;	// 1フレームにこれ未満しか動いていなければ「止まっている」
	void  UpdateCarryBob(float tick, float walked);	// 歩いた距離から揺れの位相と強さを進める
	// 足音(2026-11-09): 歩いた距離が1歩分たまる毎に1回。家の中 = 木の床 / 外 = 土(カメラが家の箱の中か)
	static constexpr float STEP_STRIDE      = 0.75f;	// 1歩の長さ(m)
	static constexpr float STEP_VOLUME      = 0.45f;
	static constexpr float STEP_PITCH_JITTER = 0.06f;	// 1歩ごとに音程をこれだけ揺らす(同じ音の繰り返しに聞こえない様に)
	float m_stepDist = 0.0f;						// 前の1歩から歩いた距離(m)
	bool  m_stepAlt  = false;						// 次は2つ目の音
	void  UpdateFootsteps(float walked);
	//--- 手の鉄の「めり込み回避」(FPS の武器の壁めり込み回避 / weapon wall-clipping avoidance と同じ考え方)。
	//    視線の水平方向へ 2D レイを飛ばし(Collision2D::RayCast = 歩きの衝突と同じ凸包/壁線)、
	//    鉄の先端がそこへ届かない様に ①まず手元へ引き寄せる(m_carryPull) ②それでも足りなければ上へ起こす(m_carryRaise)。
	//    (ユーザー選択 2026-10-05: 起こすだけだと歩く度に鉄が上下に揺れた。FPS の「壁際で銃を引く」と同じ順序)
	//    起こす角は二分探索で求め、どちらも Damp で滑らかに追従。
	float m_carryPull          = 0.0f;				// 今の引き寄せ量(m。挟む点を鉄の水平方向の逆へ)
	float m_carryAvoidMaxPull  = 0.35f;				// 引き寄せの上限(m)。これを超える分だけ起こす
	float m_carryRaise         = 0.0f;				// 今の追加の起こし角(rad。m_carryPitch に足す)
	float m_carryAvoidMaxRaise = 1.2f;				// 起こす角の上限(rad)。これでも当たる時は諦める(壁に張り付いている時)
	float m_carryAvoidMargin   = 0.08f;				// 道具/壁の手前に空ける隙間(m)
	float m_carryAvoidLambda   = 10.0f;				// 追従の速さ(Damp率, 1/秒)
	static constexpr int CARRY_AVOID_ITERATIONS = 12;	// 二分探索の回数(角度の誤差 = 上限 / 2^回数)
	DirectX::XMFLOAT2 m_carryAvoidOrigin = { 0, 0 };	// 最後のレイ(デバッグ表示用): 始点 XZ
	DirectX::XMFLOAT2 m_carryAvoidDir    = { 0, 1 };	//   向き XZ
	float             m_carryAvoidFree   = 0.0f;	//   当たるまでの距離
	void  UpdateCarryAvoid(float tick);				// 起こし角の目標を求めて追従(走動中、運んでいる時)
	float HeldReach(float raise, DirectX::FXMVECTOR eye, const DirectX::XMFLOAT2& dirH);	// その起こし角で鉄の先端が視線の水平方向へ届く距離
	DirectX::XMVECTOR ViewmodelBob(DirectX::FXMVECTOR right, DirectX::FXMVECTOR up) const;	// 今の揺れ(カメラ基準のずれ)
	void  DrawViewmodel();							// 手に持った鉄と火钳を、深度範囲を詰めて最後に描く
	float m_tongsScale    = 1.0f;					// 手/腰の火钳の大きさ(台上のプロップの大きさに対する倍率)
	//    火钳モデルの形はモデルから自動で読む(手で向きを合わせない。InitTongsGeometry):
	//      長軸 = 箱の最長辺 / 開閉の平面 = 長軸と2番目に長い辺 / 薄い軸 = 残り(鉄はこの向きに輪を通る)
	//      要(かなめ)の鋲 = 一番小さい部品(繋がった三角形の塊)。口 = 長軸の端のうち鋲に近い方。
	//      挟む点 = 口の先端と鋲の間(TONGS_JAW_CENTER_FRAC)= 口が作る輪の中心。
	bool  m_tongsGeomOk   = false;
	int   m_tongsLongAx   = 2, m_tongsThinAx = 1;	// 長軸 / 薄い軸(0=x,1=y,2=z)
	float m_tongsJawSign  = -1.0f;					// 口がある端(長軸の -端=-1 / +端=+1)
	DirectX::XMFLOAT3 m_tongsGripLocal = { 0, 0, 0 };	// 挟む点(火钳モデル空間)
	static constexpr float TONGS_JAW_CENTER_FRAC = 0.5f;	// 挟む点 = 口の先端→鋲 のこの割合の所
	void  InitTongsGeometry();						// 上の値を火钳モデルから求める(Init で1回)
	float m_hipOff[3]     = { 0.28f, 0.86f, 0.12f };	// 腰の火钳の位置(体から 左/足元からの高さ/前, world)。高さ = 人の 0.95 × 矮人の目 1.45 / 1.6(2026-11-30)
	// 右腰のハンマー(ユーザー要望 2026-10-08: 金床を離れてもハンマーが金床に残って見えた → 左腰=火钳 / 右腰=ハンマー)。forge_tuning.txt の hammerbelt
	float m_hammerHipOff[3] = { 0.28f, 0.86f, 0.0f };	// 腰帯の輪(頭が掛かる所): 体から 右/足元からの高さ/前(m)。高さは火钳と同じく矮人の背丈へ(2026-11-30)。前 0 = 体の真横=見下ろしても視野に入らない
	float m_hammerHipYaw    = 0.0f;						// 垂れた柄の軸まわりの向き(rad)。頭の打つ面を前後/左右どちらへ向けるか(見た目だけ)
	DirectX::XMFLOAT3 HeldPoint();					// 手に持った鉄の中心(挟む点から m_heldDir へずらした所)。m_heldDir も更新
	DirectX::XMFLOAT3 HeldGrip();					// 火钳が鉄を挟む点(カメラ基準)
	bool  CameraBasis(DirectX::XMVECTOR& eye, DirectX::XMVECTOR& fwd, DirectX::XMVECTOR& right, DirectX::XMVECTOR& up);	// 今のカメラの位置と向き
	DirectX::XMFLOAT3 BodyForward();				// 体の水平前方(走動=玩家の向き / 工位=その工位の既定カメラの水平視線)
	DirectX::XMFLOAT3 BodyPosition();				// 体の位置(走動=玩家の足元 / 工位=その工位の既定カメラの真下)。腰の道具はここ基準
	void  StationBodyPose(DirectX::XMFLOAT3& eye, DirectX::XMFLOAT3& target);	// 今の工位の既定カメラ(= StationView)
	DirectX::XMFLOAT3 HipPoint();					// 左腰の点(火钳を掛ける所。翻面の運鏡もここを見る)
	DirectX::XMMATRIX TongsWorld(const DirectX::XMFLOAT3& approach, const DirectX::XMFLOAT3& barDir,
	                             const DirectX::XMFLOAT3& gripAt);	// 挟む点を gripAt に、柄→口を approach へ、輪を barDir が通る様に
	void  GripIron();								// 鉄を火钳で掴む(手に持つ)

	//--- 拍子表(スクリプトシーケンス, Sequence.cpp)。過渡動画を「拍(ビート)の表=データ」で書き、1つの再生器で流す。
	//    1拍 = 「カメラがどこを見るか」+「火钳がどこへ行くか」+「鉄がどこへ行くか」+ 秒数。
	//    拍の始めの姿勢から、拍の目標へイージングで補間する。目標は毎フレーム解決する(カメラが動いても追従)。
	//    再生中は入力を受けない(移動アニメと同じ)。最後の拍が終わると onEnd の行為(例: 鉄を手に持つ)を実行。
	//    新しい動作 = 表を1つ足すだけ(Unity の Timeline / UE の Sequencer と同じ考え方の最小版)。
	//    腰は見ない(ユーザー判断 2026-10-04: 腰の物を取る時に人は下を向かない。遊びのテンポを削るだけ)。
	enum class SeqLook  { Iron, Home };				// カメラの注視先: 鉄の置き場所 / 再生開始時に見ていた方向
	enum class SeqTongs { Hip, Iron, Held };		// 火钳の行き先: 腰に下げた所 / その拍の鉄を挟む所 / 手元(ビューモデルの位置)
	enum class SeqIron  { Rest, Approach, Held };	// 鉄の行き先: 目標工位に置いた所 / その手前の中継点(ウェイポイント) / 手に持った所
	enum class SeqEnd   { GripIron, PutIron, None };	// 再生し終えた時の行為: 手に持つ / 目標工位に置いてその工位へ入る / 何もしない(火钳を腰へ戻すだけ)
	// 拍の補間曲線(スローイン・スローアウト / slow in & slow out)。動作ごとに速さの付き方を変える。
	enum class SeqEase  { InOut, Out };				// InOut = 出だしも止まりもゆっくり(smoothstep) / Out = 速く出て、ゆっくり着く(置く・挟む)
	struct SeqBeat
	{
		SeqLook  look;
		SeqTongs tongs;
		SeqIron  iron;
		float    seconds;	// この拍の長さ(再生ごとに m_seqTimeJitter だけ揺らぐ)
		SeqEase  ease;		// 手(火钳/鉄)の補間曲線
	};
	struct Sequence
	{
		const SeqBeat* beats;
		int            count;
		SeqEnd         onEnd;
		float          approachBack;	// 中継点(SeqIron::Approach) = 置き場所から玩家側へ水平に戻した距離(m)
		float          approachUp;		// 〃 置き場所より上へ持ち上げた高さ(m)。金床=真上から下ろす(高い)
		bool           approachAlongIron;	// true = 中継点を「玩家側へ水平」でなく「鉄の長軸に沿って手元側」へ戻す(炉: 斜めの鉄をそのまま差し込む)
		bool           startsOnIron = false;	// true = 最初から火钳が鉄を挟んでいる(焼き戻しで炭の上に構えた刃をそのまま持ち上げる/放す。腰から抜かない)
	};
	static const SeqBeat  GRIP_IRON_BEATS[];		// その拍の表(Sequence.cpp)
	static const Sequence SEQ_GRIP_IRON;			// 火钳を抜きつつ鉄を見る → 挟む → 持ち上げる
	static const SeqBeat  PUT_IRON_BEATS[];			// 置く拍の表(炉/金床/砥石で共通。工位ごとの違いは中継点だけ)
	static const SeqBeat  HOLD_IRON_BEATS[];		// 水槽: 置かずに火钳で挟んだまま水面の上に構える(淬火は手で持ったまま行う)
	static const Sequence SEQ_PUT_HEARTH, SEQ_PUT_ANVIL, SEQ_PUT_GRIND, SEQ_PUT_TROUGH;	// 炉/金床/砥石/水槽へ置く
	// 焼き戻し(2026-10-19 ユーザー: 加熱の出入りを流用すると、火钳が消えて腰から出直して不自然) = 火钳を離さない専用の出入り
	static const SeqBeat  TEMPER_LIFT_BEATS[], TEMPER_RELEASE_BEATS[];
	static const Sequence SEQ_HOLD_HEARTH;		// 炉の上へ挟んだまま運んで構える(置かない。水槽と同じ表)
	static const Sequence SEQ_TEMPER_LIFT;		// 構えた刃を挟んだまま持ち上げて手元へ(Q)
	static const Sequence SEQ_TEMPER_RELEASE;	// 刃を炉に置き、火钳を腰へ戻す(E で離れる)
	const Sequence& PutIronSequence(Station s) const;	// 工位 → その工位へ置く拍子表(焼き戻しの炉は離さずに構える)
	bool  m_heldFlip = false;						// 手に持った鉄の前後を入れ替える(掴んだ端=手元側。掴んだ時に決める)
	bool  m_restFlip = false;						// 工位に置いた鉄を水平に半回転(掴んだ端=玩家側。置く時に決める。火钳を離さずに置ける向き)
	struct TongsPose { DirectX::XMFLOAT3 grip, approach, barDir; };	// TongsWorld の3引数(挟む点/柄→口/輪を通る向き)
	const Sequence* m_seq = nullptr;				// 再生中の拍子表(nullptr=再生していない)
	Station m_seqStation = Station::Anvil;			// SeqIron::Rest の工位(掴む=今鉄がある工位 / 置く=置き先)
	int   m_seqBeat  = 0;							// 今の拍
	float m_seqTimer = 0.0f;						// 今の拍の経過秒
	float m_seqBeatDur = 0.0f;						// 今の拍の長さ(表の秒数 × 揺らぎ)
	float m_seqArcK    = 0.0f;						// 今の拍の弧の高さ(水平移動距離に対する比。m_seqArcLift × 揺らぎ)
	bool  m_seqAttached = false;					// 今の拍で火钳が鉄を挟んだまま(火钳の姿勢を鉄から求める=ずれない)
	bool  m_seqPrevGrip = false;					// 前の拍の終わりに火钳が鉄を挟んでいたか
	// 人の動きらしさ(ディズニーの12原則のうち4つ。forge_tuning.txt の seqfeel)
	float m_seqHandLag    = 0.18f;	// フォロースルーとオーバーラップ: 目が先、手は拍の長さのこの割合だけ遅れて動き出す
	float m_seqArcLift    = 0.25f;	// アーク: 手で運ぶ物は弧を描く。中間で水平移動距離のこの割合だけ持ち上がる
	float m_seqTimeJitter = 0.10f;	// 揺らぎ: 拍の長さが再生ごとに ±この割合ばらつく(毎回同じ機械的な動きにしない)
	float m_seqArcJitter  = 0.30f;	// 揺らぎ: 弧の高さの ±ばらつき
	float m_seqTimeScale  = 0.6f;	// 拍の長さ全体の倍率(表の秒数 × これ)。拍どうしの比は表のまま。2026-10-25 試遊で 1.0→0.6
	float m_seqBreathW    = 0.0f;	// 再生中だけ走動カメラに手持ちの呼吸を乗せる重み(0..1。急に付いたり消えたりしない様に追従)
	static constexpr float SEQ_BREATH_FADE_TIME = 0.35f;	// その重みが追従する時定数(秒)
	void  UpdateSeqBreath(float tick);				// m_seqBreathW を再生中=1 / それ以外=0 へ近づける
	DirectX::XMFLOAT3 m_seqHomeFwd  = { 0, 0, 1 };	// 再生開始時の視線(SeqLook::Home)
	DirectX::XMFLOAT3 m_seqBodyFwd  = { 0, 0, 1 };	// 再生中の体の向き(固定)。腰の点は体の向きから決まるので、
													// 視線で体まで回すと腰が逃げて視線が追い続けてしまう→再生中は首だけ回す
	DirectX::XMFLOAT3 m_seqFromFwd  = { 0, 0, 1 };	// 今の拍の開始時の視線
	TongsPose         m_seqFromTongs = {};			// 今の拍の開始時の火钳
	TongsPose         m_seqTongs     = {};			// 今フレームの火钳(描画用)
	DirectX::XMFLOAT4X4 m_seqFromIron = {};			// 今の拍の開始時の鉄のワールド行列
	bool  m_seqIronOverride = false;				// true の間 WeaponWorld/WeaponRot は下の値を返す(鉄が拍子表で動いている)
	DirectX::XMFLOAT4X4 m_seqIronWorld = {};
	DirectX::XMFLOAT4X4 m_seqIronRot   = {};
	bool  SequencePlaying() const { return m_seq != nullptr; }
	void  PlaySequence(const Sequence& seq, Station target);	// 再生開始(走動中に呼ぶ)。target = SeqIron::Rest の工位
	void  UpdateSequence(float tick);				// 拍を進め、カメラ/火钳/鉄を補間する
	void  StopSequence();							// 途中で打ち切る(状態遷移時の後始末。onEnd は実行しない)
	void  BeginSeqBeat();							// 拍の開始姿勢を記録
	void  RunSeqEnd(SeqEnd onEnd, Station target);	// 再生し終えた時の行為を実行
	void  IronEnds(DirectX::FXMMATRIX world, DirectX::XMVECTOR& gripped, DirectX::XMVECTOR& other) const;	// 鉄の長軸の両端(火钳が掴む端/反対の端)をワールドへ
	DirectX::XMFLOAT3 SeqLookTarget(SeqLook l);		// 注視先のワールド点
	TongsPose SeqTongsPose(SeqTongs t, SeqIron iron);	// 火钳の行き先の姿勢(Iron = 鉄の行き先 iron の所を挟む)
	TongsPose TongsOnIron(DirectX::FXMMATRIX ironWorld);	// その姿勢の鉄を、掴んだ端から m_gripAlong の所で挟む火钳
	TongsPose TemperTongsPose();						// 焼き戻しで炭の上に構えている火钳(柄は炉口の外・上へ)。描画と拍子表の始まりで共通
	void  DrawTongsModel(Model* tongs, DirectX::FXMMATRIX world, const DirectX::XMFLOAT3& jaw);	// 火钳を描く(口が熱ければ口の周りだけ暗い赤に光る)
	float m_tongsHeat = 0.0f;						// 火钳の口の熱さ 0..1。焼き戻しで口が炭の真上に来ると上がり、離れると冷める(一時的な色の変化)
	static constexpr float TONGS_HEAT_RATE   = 0.35f;	// 口が炭の中心の真上にある時の熱くなる速さ(1/秒)。約3秒で暗い赤
	static constexpr float TONGS_HEAT_SPREAD = 0.15f;	// 炭の中心からこの距離(m, ガウスのσ)ほど離れると熱くなりにくい
	static constexpr float TONGS_COOL_LAMBDA = 0.5f;	// 冷める速さ(Damp率, 1/秒)。数秒かけて元の色へ
	static constexpr float TONGS_HOT_RADIUS  = 0.12f;	// 光るのは口からこの距離(m)まで(柄は熱くならない)
	DirectX::XMMATRIX SeqIronWorld(SeqIron i);		// 鉄の行き先のワールド行列(置いた所/中継点/手に持った)
	void  PutIronAt(Station s);						// 手の鉄を工位に置く
	void  SayWhereIronIs();							// 鉄の在り処を独白で知らせる(鉄の無い工位で E)
	void  DrawCarry();								// 火钳(手/腰)を描く

	//--- インタラクティブ草(SceneForge/InteractiveGrass.cpp)。草は玩家を避けて倒れ、離れると戻る。
	//    InteractionMap(真上から正射影で見た「最近押された所」の貼图)に毎フレーム玩家の足元を押し、
	//    草の頂点シェーダー(VS_Grass)がそれを読んで葉先を動かす。草に衝突は無い(踏み込める)。
	InteractionMap m_grassMap;
	float m_grassMapDt       = 0.0f;			// Update で溜めた経過時間 → Draw の Fade へ(GPU の処理は Draw で行う)
	float m_grassStampRadius = 0.7f;			// 足元で草を押し分ける円の半径(world)。体(円 0.3)より広い=周りの草も避ける
	float m_grassLean        = 0.6f;			// 横へ倒れる量(草の高さに対する割合。坂が最も急な所で約1.5倍)
	float m_grassPress       = 0.5f;			// 足元で葉先が沈む量(草の高さに対する割合)
	bool  m_showGrassMap     = false;			// F4: 貼图そのものを画面に表示(押した跡が見える)
	static constexpr UINT GRASS_MAP_RESOLUTION = 512;	// 貼图の解像度(一辺)。範囲は屋外の地面から自動
	static constexpr const char* GRASS_KEY_PREFIX = "StOutdoorGrass";	// このキーで始まるプロップを草として描く
	struct GrassParams { DirectX::XMFLOAT4 area, bend, slope; };	// VS_Grass の cbuffer b1 と同じ並び
	void  InitGrassMap();						// 屋外の地面の範囲で貼图を作る(Init で1回)
	void  UpdateGrassMap();						// Draw の最初: 薄める → 足元を押す → 描画先を元に戻す
	bool  IsGrass(const std::string& key) const;
	void  BindGrassParams(VertexShader* vs, Prop& p);	// 草1株ぶんの cbuffer と貼图を VS へ
	void  DrawGrassMapPreview();				// F4: 貼图を ImGui で表示

	//--- 整屋の裏口の扉(開閉する独立物件。CottageDoor.h / GameLogic/HingedDoor)。E で開閉。
	//    絵(DoorWorld で描く)・衝突(扉の凸包を同じ行列で運ぶ)・互動(扉の箱)が全部同じ角度を読む。
	HingedDoor         m_door;					// 開閉の状態と角度
	CottageDoor::Hinge m_doorHinge;				// 蝶番の軸と「室内へ開く」回転方向(読込時に自動計算)
	Collision2D::Hull  m_doorHullLocal;			// 扉板の凸包(家のモデル空間 XZ。閉じた姿勢)
	DirectX::XMMATRIX  DoorWorld();				// 扉のワールド行列 = 蝶番の回転 × 家の配置
	DirectX::XMFLOAT3  DoorCenter();			// 扉の箱の中心(ワールド)= 扉の音の声源
	void  ToggleDoor();							// 開閉を切り替え + 開ける/閉める音(E で開ける時も、試し切りへ向かう道で開ける時も)
	void  UpdateDoorSound();					// 閉まり切った瞬間の「ドン」
	float m_doorPrevAngle = 0.0f;				// 前のフレームの扉の角度(閉まり切った瞬間を捉える)
	static constexpr float DOOR_OPEN_VOLUME  = 0.8f;
	static constexpr float DOOR_CLOSE_VOLUME = 0.7f;
	static constexpr float DOOR_THUD_VOLUME  = 0.9f;

	//--- 調整値の永続化(Assets/forge_tuning.txt)。Initで読み, Uninit/Saveボタンで書く。
	void  LoadTuning();
	void  SaveTuning();

	//--- 起動時スナップショット(メモリのみ・ファイルは触らない)。
	// 全ての可調値の「アドレス」を一覧にし(TuningRefs=列挙は1箇所だけ)、
	// Init 完了時に現在値を m_tuneStartup へコピー(Snapshot)。F8/ボタンでコピーし戻す(Restore)。
	// 目的: 調整で滅茶苦茶にしても起動時の状態へ一発で戻せる(存档は汚さない)。
	void  TuningRefs(std::vector<float*>& out);	// 可調値のアドレス表(唯一の列挙点)
	void  SnapshotTuning();						// 現在値 → m_tuneStartup へ保存
	void  RestoreTuning();						// m_tuneStartup → 現在値へ復元
	std::vector<float> m_tuneStartup;			// 起動時の全可調値のコピー

	//--- 3Dモデル描画のON/OFF(Scenery のガード)
	bool  m_show3D  = true;

	//--- ゲーム用固定カメラ(KCD風の見下ろし)
	// KCD2の一人称に寄せる(2026-11 審査会): 歩く時と同じ目の高さ(m_walkFloorY + m_walkEyeH)から打撃点を見下ろす。
	//   入っても視点が上がらない(旧: 金床だけ高いカメラ=「背が伸びた」と言われた)。視線は打撃点=鎚が画面中心の照準になる。
	//   構図(KCD2): 鉄は金床を斜めに横切り、画面では手前下から奥右へ斜めに伸びる。滑らせる向きも鉄の長手(斜め)。
	float m_anvilIronYaw   = 0.50f;					// 金床の上の鉄の向き: 金床の yaw からの水平角(rad)。0 = 世界Z(旧の向き)
	float m_anvilViewSkew  = 0.60f;					// 視線の水平方向が鉄の長手から左へずれる角(rad)。大=鉄が画面で寝る / 0=鉄が画面で縦
	float m_anvilViewDist  = 1.25f;					// 目から打撃点までの距離(m)。目の高さは固定なので、見下ろす角はこの距離から決まる(近い=真下寄り)
	DirectX::XMFLOAT3 AnvilIronDir() const;			// 金床の上の鉄の長手(水平・奥向き)
	float AnvilViewYaw() const;						// 金床カメラの水平の向き(atan2(x,z))。鎚もこの向きに構える
	float DepthBelowCentre(DirectX::FXMMATRIX rot) const;	// 刃の中心から一番低い点までの深さ(与えた回転で)
	float m_camFov     = 0.8901f;					// 縦画角(rad)≒51°。KCDの画角に近い(狭すぎない)
	// --- 鉄を滑らせる(KCD2 "Move workpiece") ---
	// マウス縦で m_aimRail(0=手前/near, 1=奥/far)を動かす = 鉄のどこを鎚の下へ持って来るか。鎚もカメラも動かない。
	float m_aimRail       = 0.5f;					// 目標: 鎚の下へ持って来たい鉄の位置(0..1)
	float m_aimRailSmooth = 0.5f;					// 鉄が実際に滑った位置(m_aimRail を追う)= 今ハンマーの真下にある所。打撃・高亮はこれ
	float m_ironSlideRate = 12.0f;					// 鉄がマウスに付いて来る速さ(小=重くゆっくり, 大=機敏)
	float m_camSway    = 0.30f;					// マウスに応じた視点の揺れ幅
	bool  m_cursorShown = true;					// OSカーソルの表示状態(PLAY中は隠す)
	//--- 一時停止メニュー(ESC。2026-10-08 ユーザー要望)。開いている間は世界の更新を止める。
	enum class PauseItem { Resume, Options, Title, Quit, Count, None = -1 };	// 並び順 = メニューの上から

	//--- 設定(一時停止メニューの「設定」。2026-10-12 ユーザー要望: 設計者用パネルと分けて、玩家が自分で調整できる所)
	//    今は「教学アニメの速さ」だけ。段階の中から選ぶ(◀ ▶)。選んでいる間は横に瞄準の指示図を実際の速さで動かして見せる。
	//    保存 = Assets/options.txt(調整値 forge_tuning.txt とは別=玩家の好み)。
	//    2026-10-26: 画面モード / 解像度 / 音量(全体・BGM・効果音)を追加(ユーザー要望)。
	enum class OptionItem { DisplayMode, Resolution, Quality, TimeOfDay, VolMaster, VolBgm, VolSe, LessonSpeed, Rumble, Back, Count };
	// 時刻(2026-11-09 ユーザー: 夜は暗いので嫌な人が多い → 自分で選べる)。設定とタイトルの左下の両方で変えられる。
	//   0 = 時間が流れる(既定 = 今までと同じ動き) / 1.. = 朝 / 昼 / 夕方 / 夜 でその時刻に止める。
	//   「流れる」を先頭に置く(2026-11-09 F5: 末尾だと既定から左へ1つ押すだけで夜になった)
	static constexpr float TIME_OF_DAY_STEPS[] = { 0.08f, 0.25f, 0.44f, 0.75f };	// SunCycle::time01(0 = 日の出, 0.25 = 正午, 0.5 = 日の入り)
	static constexpr int   TIME_OF_DAY_FLOW  = 0;	// 「流れる」の番号
	static constexpr int   TIME_OF_DAY_COUNT = (int)_countof(TIME_OF_DAY_STEPS) + 1;
	int   m_timeOfDayIdx  = TIME_OF_DAY_FLOW;
	int   m_titleTimeStep = 0;					// タイトルの左下の ◀/▶ のクリック(−1 / +1)。UpdateTitle で実行
	void  ApplyTimeOfDay();						// 選んだ時刻を太陽へ(止める / 流す)
	bool  StepTimeOfDay(int step);				// 1段動かす(端で止まる)。変わったら太陽へ渡して保存
	const char* TimeOfDayName(int idx) const;
	void  DrawTitleTimeOfDay(float alpha);		// タイトルの左下: ◀ 時刻 ▶
	int   m_displayMode    = (int)Display::Mode::Windowed;	// Display::Mode(窓 / 無枠の全画面 / 全画面)
	int   m_displaySizeIdx = 0;					// Display の解像度一覧の番号(LoadOptions で起動時の窓 1280x720 に一番近い物から)
	static constexpr int VOLUME_STEP_COUNT = 11;	// 音量の段階 0%, 10% … 100%
	static constexpr int VOLUME_DEFAULT    = VOLUME_STEP_COUNT - 1;	// 既定 = 100%
	int   m_volMasterIdx = VOLUME_DEFAULT, m_volBgmIdx = VOLUME_DEFAULT, m_volSeIdx = VOLUME_DEFAULT;
	static float VolumeOf(int idx) { return (float)idx / (float)(VOLUME_STEP_COUNT - 1); }
	void  ApplyDisplayAndVolume();				// 今の設定を Display / Audio へ渡す(読み込み時と変更時)
	int   DisplaySizeCount() const;				// この画面に収まる解像度の数(大きすぎる物は選べない)
	bool  m_optionsOpen    = false;				// 設定の画面を開いているか(一時停止の中)
	int   m_optionsSel     = 0;					// 選んでいる行
	int   m_optionsRequest = -1;				// 決定された行(描画側のクリック / キー)。UpdateOptions で実行
	int   m_optionsStep    = 0;					// 描画側の ◀/▶ のクリック(−1 / +1)。UpdateOptions で実行
	static constexpr float LESSON_SPEED_STEPS[] = { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f };	// 選べる速さ(倍)
	static constexpr int   LESSON_SPEED_DEFAULT = 2;	// 既定 = 1.0 倍
	int   m_lessonSpeedIdx = LESSON_SPEED_DEFAULT;
	float LessonSpeed() const { return LESSON_SPEED_STEPS[m_lessonSpeedIdx]; }
	static constexpr float RUMBLE_STEPS[] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };	// 選べる震動の強さ(0 = オフ)
	static constexpr int   RUMBLE_DEFAULT = 4;	// 既定 = 100%(手応え表の値そのまま)
	int   m_rumbleIdx = RUMBLE_DEFAULT;
	static constexpr float QUALITY_STEPS[] = { RENDER_SCALE_STANDARD, RENDER_SCALE_HIGH };	// 画質 = 3D の内部解像度の倍率(Defines.h)。標準 = 内顯で 60fps / 高画質 = 細部がくっきり
	int   m_qualityIdx = 0;					// 既定 = 標準(軽い)
	static constexpr Rumble RUMBLE_PREVIEW     = { 0.6f, 0.4f, 0.0f, 0.6f };	// 設定で強さを変えた時に一度震わせる見本(変えた結果がその場で分かる)
	static constexpr float  RUMBLE_PREVIEW_SEC = 0.25f;
	float m_lessonClock    = 0.0f;				// 教学アニメの時計(秒)= 経過 × 速さ。一時停止中も進む(設定の見本が動く)
	void  UpdateOptions();
	void  DrawOptionsMenu();
	void  LoadOptions();
	void  SaveOptions() const;
	bool      m_paused       = false;
	int       m_pauseSel     = 0;					// 今選んでいる項目(マウスのホバー / 上下キー)
	PauseItem m_pauseRequest = PauseItem::None;	// 決定された項目(描画側のクリック or キー)。次の UpdatePause で実行
	bool  CanPause() const;
	void  OpenPause();
	void  ClosePause();
	void  UpdatePause();
	void  DrawPauseMenu();						// HUD.cpp
	// 羊皮紙の選択パネル(一時停止メニューとタイトルのモード選択で共用)。クリックされた項目の番号を返す(無ければ -1)。
	//   sel = 今選んでいる項目(マウスのホバーで書き換わる)。centerY = パネルの中心の縦位置(画面高さ比)。
	//   marks = 項目ごとの右端の印(nullptr = 無し): 0 = 無し / 1 = ○(まだ) / 2 = ○に✓(済)。チュートリアルの課程の一覧が使う。
	//   icons = 項目ごとの左の絵の画像パス(nullptr = 無し。要素が nullptr の項目も無し)。白い剪影を文字のインク色で描く。難しさの選択が使う(鎚の大きさ=身分)。
	int   DrawChoicePanel(const char* head, const char* const* labels, int n, int& sel, float centerY, bool dimBack, const int* marks = nullptr,
	                      const char* const* icons = nullptr, const float* iconScales = nullptr);	// iconScales = 項目ごとの絵の大きさ(1 = 列いっぱい。nullptr = 全部 1)

	//--- チュートリアル(2026-10-09 ユーザー要望: 初めての人向け)。タイトルで「チュートリアル / 通常モード」を選ぶ。
	//    チュートリアルの時だけ: 右の説明パネル / 刃の未完成の所を青く光らせる / 温度ゲージの「ここで叩く」/ 研ぎの角度計 /
	//    研ぎの誤りの案内をすぐ出す。通常モードの遊び方・判定は一切変えない(表示を足すだけ)。
	//    2026-12-13 (12-12 審査会): 難しさ3つを「ゲームを始める」1つにまとめ、選ぶと難しさの一覧が開く(チュートリアル → 課程の一覧と同じ形)。
	enum class ModeItem { Start, Tutorial, Quit, Count };	// 並び順 = 選択パネルの上から(終了は一番下=誤って選びにくい)
	//    難しさの一覧の行 = Difficulty の並び(0..2) + 最後の行 = 戻る
	bool  m_diffSelectOpen = false;				// タイトルで難しさの一覧を開いているか
	int   m_diffSel        = 0;					// 一覧で選んでいる行
	int   m_diffRequest    = -1;				// 決定された行(描画側のクリック or キー)。次の UpdateTitle で実行
	static constexpr int DIFFICULTY_COUNT = 3;	// Difficulty の数(一覧の「戻る」の行番号)
	bool  TitleMenuOpen() const { return m_modeSelectOpen || m_courseSelectOpen || m_diffSelectOpen; }	// タイトルで何かの一覧を開いているか
	//--- 難しさ = 鍛冶の身分(2026-11 審査会: 初心者向けの易しい道 + 上手い人と差が付く罰 + KCD2 の様に UI を消した道)。
	//    見習い  = 遊びながら操作を教わる(旧「ガイド付き」= チュートリアルの課を順に出す)。冷打の罰なし
	//    職人    = 案内は最小限(課は迷った時の救急だけ)。冷打で出来栄えが下がる
	//    マイスター = 温度ゲージ・一言の目標・課なし(KCD2 の様に鉄の色で読む)。冷打で出来栄えが下がる
	//    チュートリアル(課程を選ぶ)は見習いの規則。タイトルで選んだ値を次に選ぶまで保つ。
	enum class Difficulty { Apprentice, Craftsman, Meister };
	Difficulty m_difficulty = Difficulty::Craftsman;
	bool  ShowHeatGauge()    const { return m_difficulty != Difficulty::Meister; }		// 温度ゲージ(焼き戻しの色見本も)を出すか。マイスター = 鉄の色で読む
	bool  ShowGoalLine()     const { return m_difficulty != Difficulty::Meister; }		// 一言の目標(今何をするか)を出すか
	bool  LessonsAllowed()   const { return m_difficulty != Difficulty::Meister; }		// 課(チュートリアル・救急)を出してよいか
	bool  ColdHitPenalized() const { return m_difficulty != Difficulty::Apprentice; }	// 冷打で打撃の品質を下げるか(見習い = 下げない)
	bool  TrackerAlwaysShown() const { return m_difficulty == Difficulty::Apprentice; }	// 工程リストを Tab 無しでいつも出すか(見習い = 出す)
	bool  GuideNeverStops()  const { return m_difficulty == Difficulty::Apprentice; }	// 行き先の工位にいない間も、押すボタンと行き先を案内し続けるか(2026-12-16 ユーザー: 見習いは最後まで止めない)
	const char* DifficultyName() const;			// 記録用の名前(playtest_log)
	//    Guided(ガイド付き。2026-10-27, 10-23 試遊の要望): 通常の一通りを、チュートリアルの課(教える順・覚えた合図)付きで遊ぶ
	//    = m_tutorial かつ課程なし(m_courseIdx = -1)。新しい教え方は作らず、チュートリアルの仕組みをそのまま使う
	bool  Guided() const { return m_tutorial && m_courseIdx < 0; }
	bool  m_tutorial       = false;				// この回はチュートリアルか(タイトルで選んだ値。次に選ぶまで保つ)
	bool  m_modeSelectOpen = false;				// タイトルでモード選択を開いているか
	int   m_modeSel        = 0;					// 選んでいる項目
	int   m_modeRequest    = -1;				// 決定された項目(描画側のクリック or キー)。次の UpdateTitle で実行

	//--- チュートリアルの課程(2026-10-12 ユーザーの絵): タイトル → チュートリアル → 課程の一覧(鍛造/研ぎ/焼入れ, ○/✓)。
	//    1つ選ぶと、その工程の所からその工程だけを遊ぶ(操作の案内つき)。終わると「レッスン完了」→ 一覧へ戻り ✓ が付く。
	//    課程の区切りは配方のデータ(WeaponRecipe::courses)。
	//    ✓ は審査の展示用に「次の人」が来たら消える(2026-10-22 ユーザー決定。ファイル保存はやめた=起動の度に空):
	//      自動 = 起動時 / 全課程を終えた / 通常モードを最後まで遊んだ / タイトルで TITLE_IDLE_RESET_SEC 何も触られない
	//      手動 = タイトルで Shift+Delete を PROGRESS_RESET_HOLD_SEC 長押し
	int   m_courseIdx        = -1;				// 遊んでいる課程(-1 = 通常の一通り)
	bool  m_courseSelectOpen = false;			// タイトルで課程の一覧を開いているか
	int   m_courseSel        = 0;				// 一覧で選んでいる行(最後の行 = 戻る)
	int   m_courseRequest    = -1;				// 決定された行(描画側のクリック or キー)。次の UpdateTitle で実行
	std::vector<bool> m_courseDone;				// 課程ごとの済(✓)
	bool  m_courseComplete   = false;			// 今の課程を終えて「レッスン完了」を見せている
	float m_courseCompleteAt = 0.0f;			// その時刻(m_time)
	static constexpr float COURSE_DONE_SHOW_SEC = 2.5f;	// 「レッスン完了」を見せてから一覧へ戻るまでの秒
	void  CompleteCourse();						// 課程の最後の工程が済んだ: ✓ を付けて「レッスン完了」
	void  ReturnToTitle(bool openCourses);		// 黒幕の裏でタイトルへ(一時停止の「タイトルへ」と課程の完了で共通)
	void  ResetCourseProgress();				// ✓ を全部外す(=次の人の為に「まだ」へ)
	bool  AllCoursesDone() const;				// 全課程に ✓ が付いた
	void  UpdateProgressReset(float tick);		// タイトル: 放置の自動リセットと Shift+Delete 長押しの手動リセット
	bool  TitleInputThisFrame();				// タイトルで何か触られたか(キー/マウス/手柄)。放置の判定用
	float m_titleIdleSec        = 0.0f;			// タイトルで何も触られていない秒
	float m_progressResetHold   = 0.0f;			// Shift+Delete を押し続けている秒
	float m_progressResetNoteAt = -1.0e9f;		// 手動リセットした時刻(m_time)=「リセットしました」を少し見せる
	float m_titleMouseX = 0.0f, m_titleMouseY = 0.0f;	// 前フレームのマウス位置(動いた=触られた)
	static constexpr float TITLE_IDLE_RESET_SEC    = 60.0f;	// タイトルでこの秒数何も触られなければ ✓ を消す(=前の人が去った)
	static constexpr float PROGRESS_RESET_HOLD_SEC = 2.0f;	// 手動リセットの長押し秒(審査員の誤操作を防ぐ)
	static constexpr float PROGRESS_RESET_NOTE_SEC = 2.5f;	// 「リセットしました」を見せる秒
	static constexpr float TITLE_MOUSE_MOVE_PX     = 2.0f;	// これ以上マウスが動いたら「触られた」(手の震え程度は無視)
	void  DrawCourseComplete();					// 「レッスン完了」の羊皮紙

	//--- プレイテスト計時(2026-10-11 ユーザー要望): 工程ごとの所要時間を測る=時間配分(タイムバジェット)を決める材料。
	//    「感覚」でなく計測で、どこに時間が掛かっているか(操作か / 歩きか)を見る。遊び方・判定は一切変えない(測って見せるだけ)。
	//    時間は「世界が動いている間」だけ数える: 一時停止・調整パネル・画面フェード・導入カメラの間は止まる。
	static constexpr float PLAYTEST_BUDGET_SEC = 180.0f;	// 1プレイの目標時間(3分。2026-10-11 決定。後で伸ばす予定)
	struct StepTime
	{
		float total = 0.0f;		// その工程に居た時間(秒)
		float move  = 0.0f;		// うち「歩く+工位への出入り」の時間(秒)=操作していない移動の時間
	};
	std::vector<StepTime> m_stepTimes;			// 配方の工程と同じ数(StartGame で作り直す)
	//--- 結算演出(ResultStage.cpp / 文字は HUD.cpp DrawResultUI。2026-11-09 方向C)。
	//    金床の上の剣を1つの鏡頭で見せる(約12秒、決定で飛ばせる): 淡入 → 切っ先から柄へ滑る → 引いて全体 →
	//    羊皮紙に工程ごとの時間と評価を1行ずつ → 一拍(音楽を下げる) → 刀身を光が走る → 称号が叩き付けられる → キー待ち。
	//    時間は見せるだけで評価に入れない。
	static constexpr float RESULT_BGM_VOLUME = 0.5f;	// 結果画面の BGM
	static constexpr float RESULT_FADE_SEC   = 0.8f;	// 黒からの淡入
	static constexpr float RESULT_SLIDE_SEC  = 3.0f;	// 切っ先 → 柄へ滑る(淡入と同時に始まる)
	static constexpr float RESULT_PULL_SEC   = 1.0f;	// 引いて剣の全体を見せる
	static constexpr float RESULT_LINE_GAP   = 0.6f;	// 羊皮紙の1行ごとの間隔
	static constexpr float RESULT_LINE_FADE  = 0.25f;	// 1行が書かれて浮かび上がる時間
	static constexpr float RESULT_BEAT_SEC   = 0.8f;	// 最後の行の後の一拍
	static constexpr float RESULT_GLINT_SEC  = 0.6f;	// 光が柄から切っ先まで走る
	static constexpr float RESULT_SLAM_SEC   = 0.18f;	// 称号が大きい所から叩き付けられる
	static constexpr float RESULT_DISPLAY_LIGHT_LIFT = 0.3f;	// 刀身の展示用の光: カメラからこれだけ上(m)
	static constexpr float RESULT_DISPLAY_LIGHT_GAIN = 1.0f;	// 〃 炉の火の強さの倍率(1.5 では暖色が強すぎて、刃が燃える金の様に見えた。2026-11-10)
	float m_resultTime = 0.0f;					// 結算が始まってからの秒(飛ばすと最後の時刻へ)
	int   m_resultLinesWritten = 0;				// 書き終えた行の数(行ごとに筆の音)
	bool  m_resultGlintPlayed  = false;			// 刀身の光の音を鳴らした
	bool  m_resultTitleLanded  = false;			// 称号が着地した(震え+音は1回)
	bool  m_resultHilt         = false;			// 柄を付けた剣か(試し切りまで進んだ)
	std::shared_ptr<MeshBuffer> m_resultGlintMesh;	// 刀身を走る光の板
	std::vector<Vertex> m_resultGlintVtx;
	void  StartResultStage();					// FinishGame から: 剣を金床の上へ置き、時間を 0 から
	void  UpdateResultStage(float tick);		// 時間・音・音楽の一拍・称号の着地
	void  SkipResultStage();					// 決定: 最後(称号が出た所)まで飛ばす
	void  ApplyResultCamera();					// 1つの鏡頭(切っ先 → 柄 → 全体)
	void  ResultShotBasis(DirectX::XMVECTOR& grip, DirectX::XMVECTOR& tip, DirectX::XMVECTOR& side);	// 結算の鏡頭の基準(金床の上の剣の両端 + カメラが立つ横の向き)。矮人の立ち位置も同じ物を使う
	void  ResultFarShot(DirectX::XMVECTOR& eye, DirectX::XMVECTOR& look);	// 結算の鏡頭の最後の引き(高い所から見下ろす)。矮人の立ち位置もここから
	void  DrawResultGlint();					// 刀身を走る光(加算。3D)
	bool  ResultSwordEnds(DirectX::XMFLOAT3& grip, DirectX::XMFLOAT3& tip);	// 金床の上の剣の柄側の端と切っ先(ワールド)
	static constexpr float RESULT_ROW_MIN_SEC = 0.5f;	// これより短い工程は記録に載せない(最初の加熱は開始時に済んでいる)
	bool  ResultRowShown(int step) const;		// その工程を羊皮紙に載せるか
	int   ResultLineCount() const;				// 羊皮紙の行数(載せる工程 + 合計)
	//--- 展示(2026-11-10 ユーザーの絵): 過場(切っ先→柄→引き)の後、剣が金床から浮かんで画面の左に立ち、
	//    玩家が自分で回して全ての角度を見られる(右スティック / 右クリック+マウス)。右には紀録のカード。
	static constexpr float RESULT_RISE_SEC = 0.7f;	// 金床から展示の位置へ浮かぶ秒
	float m_showYaw = 0.0f, m_showPitch = 0.0f;	// 玩家が回した角度(rad。画面の上下軸 / 左右軸まわり)
	float m_showcaseOldDepth[2] = {};			// 深度範囲を詰める前の値(PushShowcaseDepth)
	float ResultShowcase() const;				// 展示の進み 0(金床)..1(展示の位置)
	bool  SwordShowcased() const { return m_state == GAME_RESULT && ResultShowcase() > 0.0f; }	// 剣は m_swordPose で置く
	void  UpdateResultShowcase();				// 回す入力 + 展示の姿勢(m_swordPose)
	bool  PushShowcaseDepth();					// 展示中の剣と柄を場面より手前に描く(深度範囲を詰める)。詰めたら true
	void  PopShowcaseDepth();
	float ResultLinesAt() const;				// 最初の行が書かれる時刻
	float ResultGlintAt() const;				// 光が走り始める時刻
	float ResultTitleAt() const;				// 称号が出始める時刻
	float ResultEnd() const;					// 称号が着地する時刻(=演出の終わり)
	bool  m_showPlaytestTimer = false;			// F4 で切替。F4 を閉じても表示は残る(試遊してもらう時に出しておく)。調整値と一緒に保存
	void  TickPlaytestTimer(float dt);			// 今の工程に時間を足す(毎フレーム, Update)
	void  DrawPlaytestTimer();					// 右下の羊皮紙: 工程ごとの時間 / 合計と目標
	void  WritePlaytestLog() const;				// 完成時に1行追記(Assets/playtest_log.txt)=何回分も後で見比べられる
	bool  TutorialAtAnvil() const;				// チュートリアルで金床の工位にいて鍛造できる状態か(温度ゲージの「ここで叩く」を出す)

	//--- 調整用パラメータ(試遊で触る物は F5、それ以外は forge_tuning.txt / ここの既定)
	float m_strikeCDMax = 1.25f;	// 打撃後クールダウン(秒)
	// 自然冷却速度は鉄の物理なので m_forging.coolRate に移した。

	//--- 武器モーフ(Blenderで作った同拓扑の各段FBXを頂点補間して成形する) ---
	// uv は真の鋼テクスチャ採样用。morphでUVは不変なので stage0 の値を全段で使う。
	// フィールド順は VS_Wp の VIN 宣言順(pos→nrm→uv→col→sharp)と一致させること(入力レイアウトが宣言順で焼かれる)。
	// sharp = 研いだ刃先の度合い 0..1(=その区域の鋭さ × 刃先への近さ)。PS が研ぎ面の見た目に使う。
	// work = この頂点が属する面(表/裏)の鍛造進捗 0..1。PS が氧化皮(黒皮)を「叩いた分だけ」剥がすのに使う。
	//   ※並びは VS の入力(POSITION/NORMAL/TEXCOORD0..3)と一致させる(入力レイアウトは D3DReflect で順に詰めて作る)。
	struct WpVtx { DirectX::XMFLOAT3 pos; DirectX::XMFLOAT3 nrm; DirectX::XMFLOAT2 uv; DirectX::XMFLOAT4 col; float work; float temper; float polish; };	// temper = 焼き戻しの色の位置 0..1(並びは VS_Wp の VIN と同じ)
	struct WpStage { std::vector<DirectX::XMFLOAT3> pos, nrm; std::vector<DirectX::XMFLOAT2> uv; };	// 1段分の生頂点(ローカル)
	std::vector<WpStage>        m_wpStage;		// stage_0 .. stage_final
	std::vector<unsigned int>   m_wpIdx;		// インデックス(全段共通)
	std::vector<WpVtx>          m_wpVtx;		// 補間後の頂点(毎フレーム再構築)
	std::shared_ptr<MeshBuffer> m_wpMesh;
	std::shared_ptr<Texture>    m_wpTex;		// 真の鋼テクスチャ(BaseColor=冷鋼の地色)。発光は温度(m_forging.Heat())駆動
	std::shared_ptr<Texture>    m_wpScaleMask;	// 氧化皮(黒皮)の厚みマスク(灰度: 白=厚い / 黒=地金)。無縫で UV に繰り返し貼る
	//--- 氧化皮(黒皮)。熱い鋼の表面にできる黒い酸化膜。叩いた面ほど剥がれる=表と裏が見て分かる(UI に頼らない)
	float m_scaleTiling  = 10.0f;				// マスクを UV に何回繰り返すか(大=細かい皮)
	float m_scaleSoft    = 0.08f;				// 剥がれ際のぼかし幅(マスクの灰度単位)
	float m_scaleOpacity = 0.9f;				// 黒皮の不透明度(1=地金を完全に隠す)
	float m_scaleGlow    = 0.25f;				// 熱い時、黒皮がどれだけ光るか(地金の発光に対する比)。同じ温度でも皮は断熱層で表面が冷たい=暗い赤の斑に見える。地金と見分けがつく暗さ(2026-10-17)
	float m_scaleStart   = 0.35f;				// 叩く前から剥がれている薄い皮(マスク灰度)。大=開局から地金が多く見える=斑な黒皮
	float m_scaleHoldMax = 0.70f;				// 長手セルが完成するまでの剥がれ具合の上限(0..1)。小=未完成の所に皮が多く残る=見分けやすい
	//--- 打撃の跡の光(2026-10-08): 叩いた所だけが一瞬明るくなる=「今どこを打ったか」を鉄の上で見せる(UI でない)。
	//    物理の根拠: 塑性変形の仕事は熱に変わる=叩いた所はわずかに温度が上がる(見かけだけ。m_forging の温度は変えない)。
	float m_impactCoord = 0.0f;					// 最後に打った長手位置(セル単位 0..NL。ForgingSim/描画と同じローカル長手規約)
	float m_impactTime  = -1000.0f;				// 最後に打った時刻(m_time)
	float m_impactFlashTime   = 0.35f;			// 光が消えるまでの秒数(forge_tuning.txt の impactflash)
	float m_impactFlashHeat   = 0.25f;			// 光る所の見かけの温度の上乗せ(HeatRGB の温度単位。大=白く光る)
	float m_impactFlashSpread = 1.0f;			// 光の長手方向の広がり(セル単位の標準偏差)
	float StrikeLenCoord();						// ハンマーの頭が落ちる所 → 刃のローカル長手位置(セル単位 0..NL)
	static constexpr float FACE_DONE_VOLUME      = 0.8f;	// 面(表/裏)が仕上がった瞬間の「完成」の合図(SE_FACE_DONE)の音量
	static constexpr float FACE_DONE_FINAL_PITCH = 1.12f;	// 両面とも済んだ(工程の完了)時は一段高く鳴らす(連続撃破音の様に上がっていく)
	static constexpr float GROOVE_RING_PITCH = 1.12f;		// リズムに乗った打撃の金床音の音程倍率(少し高い=澄んだ「キン」)
	float m_wpHotGain    = 1.0f;				// 熱い鋼の発光全体の明るさ。2026-11-21: 2.53 → 1.0(黄白に飛んで色で温度が読めなかった)。適温帯の赤・橙が ACES の肩を越えて白くならない明るさに
	float m_wpHotTint    = 0.15f;				// 発光に混ぜる地の明るさ。低=鋼のテクスチャの濃淡が発光に出る(光っていても金属に見える)
	float m_wpHotEmisMin = 0.35f;				// 発射率の下限。低=法線マップと角度で発光に凹凸が出る / 高=どの角度でも同じ明るさ(平ら)
	int   m_wpN = 0;							// 1段の頂点数
	bool  m_wpOk = false;						// 読み込み成功&段間で頂点数一致
	float m_forgeProg = 0.0f;					// 全体進捗 0..1(=各区域の平均。表示/プレビュー用)
	//--- 成形進度は m_forging が所有(長手セルごとの連続値。区域 NSEG はその集計=HUD/完成判定用)。
	int   m_aimSeg = 0;							// 現在照準している区域(AimSystemが更新)
	// 照準している区域番号。AimSystem(射線×区域ボックス)が決めた値をそのまま返す。
	int   AimSeg() const { return m_aimSeg; }
	DirectX::XMFLOAT3 m_wpMin = { 0,0,0 }, m_wpMax = { 0,0,0 };	// stage0のローカルAABB(配置用)
	DirectX::XMFLOAT3 m_wpFinMin = { 0,0,0 }, m_wpFinMax = { 0,0,0 };	// 完成形のローカルAABB(刃先=幅方向の端の判定用)
	//--- 両面の形の分解(軸分解モーフ): 輪郭(長さ/幅)は両面で共有=両面進捗の平均、
	//    厚み方向だけは各面が自分の進捗で動く(叩いた面だけ刃の斜面が付く)。
	int   m_wpThickAxis = -1;					// 刃の表裏を貫くローカル軸(0=x,1=y,2=z)。Loadで完成形から判定
	static constexpr float FACE_BLEND_BAND = 1.0f;	// 表/裏の面の混ぜ幅(厚みの正規化座標)。小=境目が急	//--- 配置調整(向き/大きさをここで合わせて焼き込む)
	float m_wpScale = 0.70f;					// 追加スケール倍率(AABBフィットにさらに掛ける)。ユーザーが決めた値(2026-10-07: 水槽に収まる+短剣らしい長さ)
	float m_wpYaw = 0.0f, m_wpPitch = 0.0f, m_wpRoll = 0.0f;	// 向き(0=前後/屏幕奥行き。90°で左右横向き)
	float m_wpOff[3] = { 0.0f, 0.0f, 0.0f };	// 砧面アンカーからの微調整
	//--- 翻面(裏返し)の見た目: 長軸まわりに 0→180°を回転。
	float m_flipAngle = 0.0f;					// 現在の回転角(rad)。0=表が上, π=裏が上
	static constexpr float FLIP_TURN_LAMBDA = 8.0f;	// 定面後、清潔な角(0/π)へ落ち着く速さ(Damp率, 1/秒)

	//--- 翻面の子状態機(鍛打工程の内部)。命名 enum + switch(軽量な下層FSM)。
	//    操作は「F を押し続ける」だけ(2026-10-12 試遊で変更。旧=F で入る→左クリックで掴む→マウスで回す→…で迷う人が多かった)。
	//    参考=『鬼武者 Way of the Sword』の剛力: 押している間だけ動作が進み、離すと動作が自然に巻き戻る。最後まで押し切ると完成の動作。
	//    仕組み: 押した長さ m_flipHold(秒)を「動作の再生位置」にする。押している間は増え、離すと減る(巻き戻し)。
	//      火钳へ振り向く→手に取る→刃を掴む→半回転 の全部が m_flipHold の関数=同じ値なら同じ画(前にも後ろにも滑らかに動く)。
	//      [0, TONGS)           火钳へ振り向いて手に取り、刃の方へ戻る(m_flipTongsOutTime)
	//      [TONGS, TONGS+GRIP)  刃へ寄って掴む(m_flipGripTime)
	//      [TONGS+GRIP, 全長]    半回転(m_flipTurnSec)。半分を越えると面が替わる
	//      0 まで巻き戻った → 何も無かった事に(None) / 全長に達した → 裏返し完成 → 火钳を戻す(PutBack: 時間で進む・巻き戻せない完成の動作)
	//    None=鍛打中 / Holding=押している or 巻き戻している途中 / PutBack=完成して火钳を戻す運鏡
	enum class FlipPhase { None, Holding, PutBack };
	enum class FlipBeat  { Tongs, Grip, Turn };		// Holding の中のどの区間か(案内文・運鏡が使う。m_flipHold から決まる)
	FlipPhase m_flipPhase = FlipPhase::None;
	bool  m_flipNeedRelease = false;			// 金床で裏返し切った後、F を一度離すまで次の裏返しを始めない(2回裏返る事への保護。2026-10-26)
	//    裏返しが終わった直後も少しの間 F を読まない(2026-10-26 ユーザー: 裏返しの途中で急いでもう一度押すと2回裏返った。
	//    途中の押下は元々読んでいないが、終わった瞬間の次の押下が新しい裏返しを始めていた)。金床=火钳を戻し終えてから / 砥石=裏返り切ってから。
	static constexpr float FLIP_RELOCK_SEC = 0.2f;	// 裏返しが終わってから F を受け付けない秒(0.4 は連続で裏返す時に引っ掛かった。2026-10-26)
	float m_flipLockout      = 0.0f;			// 金床: 残りの受け付けない秒
	float m_grindFlipLockout = 0.0f;			// 砥石: 同上
	float m_flipTimer = 0.0f;					// PutBack の経過秒
	float m_flipHold  = 0.0f;					// 動作の再生位置(秒)。押している間 +dt / 離すと −dt×FLIP_REWIND_RATE
	float m_flipStartAngle = 0.0f;				// 押し始めた時の刃の角度(=今の面の清潔な角)。巻き戻すとここへ戻る
	void  UpdateFlip(float tick, bool inputOn);	// 翻面子状態機を駆動(押した長さ→再生位置→画)
	float FlipHoldTotal() const { return m_flipTongsOutTime + m_flipGripTime + m_flipTurnSec; }	// 押し切るまでの秒
	FlipBeat CurrentFlipBeat() const;			// 今の再生位置がどの区間か
	static constexpr float FLIP_REWIND_RATE    = 2.0f;	// 離した時の巻き戻りの速さ(押して進む速さの何倍)。速め=「やめた」がすぐ分かる
	//--- 翻す手感(F5「裏返し」で調整・forge_tuning.txt に保存)
	float m_flipTurnSec  = 0.8f;				// F を押し続けて半回転(裏返る)するのに掛かる秒。大=重い鉄をゆっくり返す
	//    運鏡の各区間の長さ。2026-10-25 試遊(10-23)の「翻面が遅い」で短縮: 2.5/1.0/2.0 → 1.2/0.5/1.0(1回 6.3→3.5秒)
	float m_flipTongsOutTime = 1.2f;			// 火钳へ振り向いて手に取る区間の長さ(秒)
	float m_flipGripTime     = 0.5f;			// 刃を掴む区間の長さ(秒)
	float m_flipPutBackTime  = 1.0f;			// 火钳を戻す運鏡の長さ(秒)

	//--- 翻面の運鏡(火钳アニメの代替)。カメラは2つの「寄り」を重み付きで混ぜる:
	//    tongs=左腰に掛けた火钳(HipPoint)の方へ振り向く / grip=刃(砧面アンカー)へ寄って見下ろす。
	//    目標点は体の位置/アンカーから取る=配置を変えても運鏡が自動で追従(座標のベタ書き無し)。
	float m_camTongsW = 0.0f;					// 火钳方向への重み 0..1(Tongs 区間 / PutBack の曲線で決まる)
	float m_camGripW  = 0.0f;					// 刃への寄りの重み 0..1(Grip 区間で上がり、完成後に戻る)
	bool  m_tongsInHand = false;				// 翻面で火钳を手に取っている(=腰の火钳モデルを描かない)
	float m_tongsLean = 0.20f;					// 火钳へ振り向く時、カメラ本体も寄る割合(体を傾ける)
	float m_gripDolly = 0.30f;					// 夹む時、カメラ本体が刃へ寄る割合
	float m_gripLambda = 5.0f;					// 寄り→元の視点へ戻る速さ(Damp率, 1/秒)
	//--- 翻面中はハンマーを置く(火钳に持ち替える)。重み 0=構え / 1=置いた。
	//    Tongs 区間の「振り向く」所で置き、PutBack の「戻る」区間で取り上げる(火钳運鏡と同じ時間割)。
	float m_hammerStowW = 0.0f;
	float m_hammerStowOff[3] = { 0.45f, -0.55f, -0.25f };	// 置いた位置=構え位置からのずれ(forge_tuning.txt の stowoff)
	float m_hammerStowTilt = 1.2f;				// 置く時に寝かせる角度(rad。錘頭の pitch に加算)
	// 火钳運鏡の時間割(ビート長に対する比率 0..1): [0,REACH)=振り向く / [REACH,RETURN)=手に取る(静止) / [RETURN,1]=戻る
	static constexpr float FLIP_REACH_FRAC  = 0.35f;
	static constexpr float FLIP_RETURN_FRAC = 0.55f;
	void  UpdateFlipCamera(float tick);			// 翻面の段階から運鏡の重みを更新(UpdateFlipの後)
	//--- 刀身の質感: 粗さ・金属度は材質表(GameData/PropMaterials の "Weapon")、光はシーンと同じ(LitRender::Lights)。
	//    旧: 刀身だけ固定の光の向きと「空/地の2色」の擬似環境を持っていた(シーンの太陽・炉と無関係)→ 2026-10-15 統一で削除
	//--- 熱い鋼の見え方(発光していても形が読める様に。forge_tuning.txt の hotsteel2)
	bool  m_wpShowReflect = true;				// 診断: 刀身の反射(太陽・炉・部屋)を描くか(旧 F1 のチェック。今は常に ON)
	bool  m_wpShowGlow    = true;				// 診断: 刀身の熱の発光を描くか(旧 F1 のチェック。今は常に ON)
	float m_wpHotReflect = 1.0f;				// 熱い間も反射(太陽・炉・部屋)を残す割合。1=物理どおり(発光と反射は足し算)。2026-10-16 旧「反射を熱で消す」をやめた
	std::shared_ptr<Texture> m_wpNormalTex;	// 刀身の法線マップ(素材パックの Blade_Normal_OpenGL)。冷/熱どちらでも凹凸が読める
	void  LoadWeaponStages();					// Assets/Model/weapon/stage_*.fbx を読む
	DirectX::XMMATRIX WeaponWorld();			// 武器ローカル→ワールドのフィット変換(照準/描画で共用)
	DirectX::XMMATRIX WeaponSpin() const;		// 翻面回転(長軸まわりに m_flipAngle)。WeaponWorld と法線変換で共用
	DirectX::XMMATRIX WeaponRot() const;		// 刃の回転部分(翻面×向き付け×工位の揃え)。法線変換用
	DirectX::XMFLOAT3 WorkAnchor();				// 刃を置く点(工位の作業点 + 砥石の滑り/押し当て + 淬火の沈み)
	void  BuildWeaponMorph();					// m_forgeProgから補間頂点を作る
	void  DrawWeapon();							// 武器を描画(発光+簡易ライティング)
	//--- 目標ゴースト: stage_final の形を半透明で重ねて「完成形」を示す(KCD2には無い自作要素)。
	//    実体が到位した区域では実体とゴーストが重なり見えなくなる=進むほど自然に「埋まる」。
	std::vector<WpVtx>          m_ghostVtx;		// ゴースト頂点(stage_finalを変換して毎フレーム作る)
	std::shared_ptr<MeshBuffer> m_ghostMesh;
	bool  m_showGhost = false;					// 目標ゴースト表示(既定OFF。Gキーで切替。冗長なので任意)
	bool  m_hideCoalTest = false;				// 【診断】Kキーで炭床を隠す。炉のtexture跳動が炭のz-fighting由来か切り分ける用
	void  BuildGhostMesh();						// stage_final を WeaponWorld で変換してm_ghostVtxへ
	void  DrawGhostTarget();					// 半透明で完成形の輪郭を重ねる

	//--- 3D鉄条メッシュ
	std::vector<Vertex> m_barVtx;
	std::shared_ptr<MeshBuffer> m_barMesh;
	float m_barY     = 2.32f;	// 鉄条の中心の高さ(UpdateBarAnchorが金床の砧面から自動算出)
	float m_barLen   = 1.8f;	// 長さ
	float m_barThick = 0.18f;	// 初期の半分の厚み
	float m_barWidth = 0.22f;	// 鉄坯(進捗0)の一様な半幅。目標プロファイルより広く=削って武器へ
	float m_barLift  = 0.0f;	// 砧面からの微調整オフセット

	//--- シーン装飾のプロップ(炉/風箱/作業台/水桶/床)。配置は編集シーン → stage_layout.txt
	struct Prop
	{
		std::string       key;			// CreateObj/GetObj のキー
		std::string       label;		// 表示名
		float             scale = 0.02f;
		float             pos[3] = { 0,0,0 };
		float             yaw   = 0.0f;
		bool              groundSnap = true;	// AABB下面を床の高さに合わせる
		bool              hidden = false;		// 一時的に描かない(描画/互動/衝突から外す)
		DirectX::XMFLOAT3 aabbMin = { 0,0,0 };	// モデル空間AABB(Loadでキャッシュ)
		DirectX::XMFLOAT3 aabbMax = { 0,0,0 };
		std::vector<Collision2D::Hull> hullsLocal;	// 衝突用: モデル空間の頂点を床(XZ)へ投影した凸包(塊ごとなら複数)。空=ぶつからない
	};
	std::vector<Prop> m_props;
	void  PropSphere(const Prop& p, DirectX::FXMMATRIX world, DirectX::XMFLOAT3& center, float& radius) const;	// 境界球(ワールド)。カリング用(Scenery.cpp)
	float m_groundY = 0.0f;	// 床の高さ(金床のワールドAABB下面から算出)
	bool  m_showScenery = true;
	//--- 石墙(AI生成FBX)専用PBR: UVが壊れているため triplanar(Box投影)で Poly Haven の実PBR貼图を worldPos から投影する
	void  DrawWall(Model* m, const DirectX::XMMATRIX& world);	// 石墙専用描画(VS_Wall/PS_Wall)

	//--- 自作の光る炭ベッド(FBXに頼らず、狙った位置に確実に炭火を出す。明滅する)
	std::shared_ptr<MeshBuffer> m_coalBedMesh;	// 低ポリの炭塊群(CoalBedMesh::Create)。隙間だけ発光
	bool  m_coalOn     = true;
	float m_coalPos[3] = { 3.20f, 0.55f, 1.80f };	// 炉の火床の位置(stage_layout.txt で上書き)
	float m_coalYaw    = 0.0f;
	float m_coalSize[2]= { 0.55f, 0.75f };	// 板の半径(X,Z)
	float m_coalGlow   = 1.8f;				// 明るさ(Bloomで光る)
	void  DrawCoalBed();	// 光る炭ベッドを描画

	//--- 水槽の水面(真の屈折。背後のシーンをスナップショットして透ける)
	//    メッシュは ±1 の水平板(両面)。world で位置/大きさを与え、PS_Water で描く。
	std::shared_ptr<MeshBuffer> m_waterMesh;
	bool  m_waterOn     = true;
	float m_waterPos[3] = { -1.40f, 0.55f, 0.0f };	// 水槽の位置(stage_layout.txtで上書き)
	float m_waterYaw    = 0.0f;
	float m_waterSize[2]= { 0.45f, 0.55f };			// 板の半径(X,Z)
	float m_waterBump   = 1.0f;						// さざ波の強さ(屈折/法線)
	float m_waterFoam   = 0.06f;					// 岸の泡(容器壁との交差)の帯幅(視空間)
	float m_waterDepthFade = 0.35f;					// 水深で色が濃くなる距離(視空間)
	void  DrawWater();	// 水面を描画(屈折+深度)

	//--- 金床のモデル空間AABB(アンカー計算用。Initで一度求めてキャッシュ)
	DirectX::XMFLOAT3 m_anvilMin = { 0,0,0 };
	DirectX::XMFLOAT3 m_anvilMax = { 0,0,0 };
	//--- 砧面のアンカー(鉄条を乗せる点。UpdateBarAnchorが毎フレーム算出)
	DirectX::XMFLOAT3 m_barAnchor = { 0, 2.32f, 0 };

	//--- 3Dハンマー(向きは forge_tuning.txt。蓄力で上がり打撃で振り下ろす)
	float m_hammerScale  = 0.02f;
	float m_hammerRot[3] = { 3.14f, -0.20f, -1.58f };	// 向き(ラジアン)。調整済み既定
	// 鎚の縦運動(高さ/速度)と弾簧-阻尼の係数は Physics/HammerPhysics に切り出した。
	//   ForgeStep が Hold/Strike で駆動し、Update で静止高へ収束する。係数は F5 で調整・tuning に保存。
	HammerPhysics m_hammer;
	// 表示用の平滑化した横位置(XZ)。準心が格子単位で跳ぶのを Lerp::Damp で吸収する。
	// Draw はこれを読む。y は m_hammer.Lift() のアニメをそのまま使う。
	DirectX::XMFLOAT3 m_hammerPos = { 0, 0, 0 };
	bool m_hammerPosInit = false;					// 初回だけ瞬間セット(起動時に飛んでこない)
	float m_hammerFollow = 12.0f;	// 錘のXZ追従の速さ(小=遅れて重い, 大=機敏)。forge_tuning.txt の hfollow
	float m_aimSens      = 0.0020f;	// 照準感度(小=重い/慎重, 大=軽快)。F5「照準の感度」
	// 弾簧-阻尼の係数(restLift/chargeRaise/stiffness/damping/mass/impulse)は m_hammer が持つ。
	//   F5「ハンマー」と forge_tuning.txt は m_hammer.* を直接指す。
	// 反冲(後座)の見た目: 打撃の反作用で錘が「奥行き(手前へ後退)＋錘頭の上翻り」する。
	// 位相 rp は上記バネの縦速度から直接求める(接触直後=最大→上昇で減衰)=物理と一致。
	float HAMMER_RECOIL_BACK  = 0.60f;	// 手前(-Z)へ後退する量(world)
	float HAMMER_RECOIL_TILT  = 1.30f;	// 錘頭が上へ翻る回転(rad, ~75°)
	float CAM_SHAKE_AMP       = 0.055f;	// 打撃時のカメラ縦揺れ(反冲がプレイヤーに伝わる)
	// 冷打の「ジーン」(2026-12-08 ユーザー: 冷打も熱い打撃と同じ大きな縦揺れ = 冷たい鉄に当たった感じがしない)。
	//   冷えた鉄は硬く鎚を弾き返す = 体は沈まず、手が痺れる → 大きくゆっくりした揺れでなく、小さく速い震えがすぐ止む。F5 / coldbuzz
	float m_coldBuzzAmp  = 0.012f;	// 震えの振幅(m)。全力の打撃で。熱い打撃の縦揺れ(CAM_SHAKE_AMP)より小さく
	float m_coldBuzzHz   = 30.0f;	// 震えの速さ(回/秒)。縦揺れより細かい
	float m_coldBuzzTime = 0.18f;	// 震えが消えるまで(s)。短い = 一瞬の痺れ
	// 手持ち感(有機な運鏡): 正弦一本=工整に見えるので、無理数比の正弦を重ねた非周期ノイズで
	// 「呼吸(常駐の微漂移)」と「蓄力の微顫」をカメラに乗せる。振幅は極小=気付かないが手応えが出る。
	float m_camBreathAmp   = 0.018f;	// 呼吸の振幅(機位のゆっくりした漂移)
	float m_camBreathSpeed = 0.70f;	// 呼吸の速さ(低頻)
	float m_camTremorAmp   = 0.0f;		// 蓄力の微顫: 既定OFF(ユーザー判断で不要)。滑块で試せるが常用は0
	float m_camTremorSpeed = 22.0f;	// 微顫の速さ(高頻)
	float m_camTremorRamp  = 3.0f;		// 微顫の立ち上がり指数(charge^rate)。大=満蓄直前まで殆ど震えない
	float m_camLookNoise   = 0.45f;	// 注視点への伝達(機位より小さく揺れる=視線は概ね工件に残る)

	//--- 打撃(蓄力ハンマー)
	bool  m_charging  = false;		// 蓄力中か
	float m_charge    = 0.0f;		// 蓄力(0..1)
	float m_strikeCD  = 0.0f;		// 打撃後のクールダウン残り(連打防止)
	bool  m_canStrike = false;		// 開始直後の誤爆防止(SPACEを一度離すまで無効)
	bool  m_hammerAlt = false;		// 金床打撃音の交互再生(false→SE_ANVIL1, true→SE_ANVIL2)
	bool  m_heatSndOn = false;		// 加熱(R長押し)の持続音が鳴っているか(ループ開始/停止の管理用)
	float m_shake     = 0.0f;		// 打撃時の揺れ
	float m_coldBuzzAt    = -1000.0f;	// 最後に冷打した時刻(m_time)。冷打の震え(ShakeOffsetY)の起点。ResetRunState で戻す
	// 冷打の弾かれ(2026-12-16 ユーザー: モンハンの「弾かれ」を参考に、冷打の後しばらく何もできない = 誤りがはっきり分かる)。
	//   硬い鉄に鎚が弾き返され、腕ごと肩の方(上・手前)へ放り上げられる → ゆっくり下ろして構え直す。
	//   その間は打つ・裏返す・離れるが全部できない(inputOn)。旧版の細かい震え(13 Hz)は「痙攣」に見えたので廃止(2026-12-16 ユーザー)。
	float m_coldStunSec   = 2.0f;	// 動けない秒(F5)
	float m_coldStunKick  = 1.2f;	// 冷打の跳ね返り(restitutionColdHit)を何倍にするか(F5)
	float m_coldStunThrow = 0.9f;	// 錘頭が上・手前へ放り上げられる角度(rad, F5)
	float m_coldStunBack  = 0.12f;	// 鎚が手前(鉄匠側)へ引き戻される距離(m, F5)
	float m_coldStunRaise = 0.15f;	// 鎚が上へ持ち上がる高さ(m, F5)
	float m_coldStunSide  = 0.7f;	// 弾かれた瞬間の画面の横揺れ(m_shakeSide, F5)
	static constexpr float  COLD_STUN_IN_SEC = 0.12f;	// 放り上げられるまで(一瞬 = 弾かれた勢い)。残りの時間をかけてゆっくり下ろす
	static constexpr Rumble RUMBLE_COLD_NUMB = { 0.2f, 0.45f, 0.0f, 0.35f };	// 痺れ(ずっと。残りの割合を掛ける): 細かい錘 + 握っている指(RT)
	float m_coldStunAt = -1000.0f;	// 最後に弾かれた時刻(m_time)。ResetRunState で戻す
	bool  ColdStunned() const { return m_time - m_coldStunAt < m_coldStunSec; }
	float ColdStunWeight() const;	// 鎚が放り上げられている度合い 0..1(一瞬で 1 → ゆっくり 0)
	float ColdStunLeft() const { return ColdStunned() ? 1.0f - (m_time - m_coldStunAt) / m_coldStunSec : 0.0f; }	// 残りの割合 1 → 0
	float m_coldBuzzPower = 0.0f;		// その冷打の力(0..1)

	//--- 打撃フィードバック(ポップアップ文字)
	char         m_popupText[96] = "";	// 日本語(UTF-8)の主人公セリフも入るよう余裕を持たせる
	float        m_popupLife = 0.0f;
	unsigned int m_popupCol  = 0;
	bool         m_popupIsJudge = false;	// true = 打撃の判定(PERFECT 等)= 鎚の所に浮かぶ / false = 独白 = 下の列
	float        m_popupSince = 0.0f;		// 独白が出た時刻(文字送りの起点)
	//--- 文字送り(タイプライター演出, 2026-12-10): 独白と一言の目標を1文字ずつ出し、出る度に「ポッ」(話し音)。
	//    Draw が今出ている文字数を書き、Update がそれが増えた時に音を鳴らす(音は Update で鳴らす決まり)
	int          m_goalTypeShown = 0, m_goalTypeVoiced = 0;	// 一言の目標: 出ている文字数 / 音を鳴らし終えた文字数
	int          m_monoTypeShown = 0, m_monoTypeVoiced = 0;	// 独白: 同上
	void         UpdateTypewriterVoice();
	void         BeginMonologue();
	static constexpr float TYPE_CHARS_PER_SEC = 30.0f;	// 文字送りの速さ(文字/秒)
	static constexpr int   TYPE_VOICE_EVERY   = 2;		// 何文字ごとに話し音を鳴らすか(毎文字だと速すぎてうるさい)
	static constexpr float TYPE_VOICE_VOLUME  = 1.0f;	// 話し音の音量(2026-12-10 ユーザー: 0.35 では聞こえなかった)
	static constexpr float MONO_READ_HOLD     = 0.8f;	// 独白: 全部出てから淡出が始まるまでの読む時間(秒)

	//--- リズム(自分の打撃テンポ。速すぎ遅すぎない一定リズムで効率アップ)
	float m_sinceStrike  = 0.0f;	// 前回打撃からの経過時間
	int   m_rhythmStreak = 0;		// 良いテンポが続いている回数
	float m_sizzleTimer  = 0.0f;	// 過熱時のジュー音の再生間隔

	//--- 評価用の集計(段階5で使用)
	float m_qualitySum  = 0.0f;
	int   m_strikeCount = 0;

	static constexpr float TITLE_STRIKE_VOLUME = 0.6f;	// タイトルの自動打撃の金床音(ゲーム中の打撃より控えめ)

	//--- タイトル画面 = ゲーム世界そのもの(別の絵ではない)。固定の標題カメラから、金床で鎚が打ち続ける様子を映す。
	//    SPACE → ロゴが淡出しながら、カメラが標題の位置から金床の工位へゆっくり移る(導入運鏡)→ 鍛打から開始。
	float m_titleCamPos[3]  = { 0.2f, 1.9f, -4.8f };	// 標題カメラの位置(F4「今の視点をタイトルのカメラにする」で取景→forge_tuning.txt に保存)
	float m_titleCamLook[3] = { 0.2f, 1.1f,  0.3f };	// 標題カメラの注視点(矮人が読めない時だけ使う固定カメラ)
	//--- タイトルの鏡頭(2026-12-03 ユーザーの絵 + 合意)。3つを順に流し、各々の終わりの m_titleShotFade 秒で黒くなって次へ。
	//    鏡頭1 = 中景・横移動(トラック): 矮人を真横から撮り、矮人の向く方(金床の方 = 画面の左)へ平行に動く
	//    鏡頭2 = 特写・押し込み(ドリーイン): 金床の面の高さから、鎚の当たる点へゆっくり寄る(火花)
	//    鏡頭3 = 遠景・引き + 上昇(プルバック + クレーンアップ): 炉の炭の寄りから、後ろ・上へ退いて鍛冶場全体を見せる
	//    位置は全部「起点(anchor)」からの相対で、軸は3つとも同じ: 矮人の真横から見た画面の 右(x)・上(y)・手前(z)。
	//    右 = 矮人の向く方の逆(矮人は画面の左を向く)/ 手前 = 鏡頭1のカメラが居る側。金床・矮人・炉を動かしても構図は付いて来る。
	enum class ShotAnchor { DwarfFeet, Strike, Coal };	// 矮人の足元(床) / 鎚の当たる点(鉄の上)/ 炉の火床
	struct TitleShot
	{
		ShotAnchor anchor;
		float eye0[3], eye1[3];		// カメラ: 始め → 終わり(m。右・上・手前)
		float look0[3], look1[3];	// 注視点: 始め → 終わり
		float sec;					// 長さ(秒。明ける・暗くなる時間を含む)
	};
	static constexpr int TITLE_SHOTS = 3;
	TitleShot m_titleShots[TITLE_SHOTS] = {
		{ ShotAnchor::DwarfFeet, { -0.5f, 1.0f, 2.4f }, { -3.0f, 1.0f, 2.4f }, { -0.5f, 0.8f, 0.0f }, { -3.0f, 0.8f, 0.0f }, 9.0f },
		{ ShotAnchor::Strike,    { -0.25f, 0.06f, 1.2f }, { -0.1f, 0.04f, 0.55f }, { 0.0f, 0.05f, 0.0f }, { 0.0f, 0.03f, 0.0f }, 7.0f },
		{ ShotAnchor::Coal,      { 0.0f, 0.3f, 0.9f }, { -0.8f, 1.7f, 4.5f }, { 0.0f, 0.0f, 0.0f }, { -0.4f, 0.3f, 0.0f }, 10.0f },
	};
	int   m_titleShotIdx = 0;		// 今の鏡頭
	bool  m_titleShotHold = false;	// F5: 今の鏡頭だけを繰り返す(調整用。保存しない)
	int   m_titleShotEdit = 0;		// F5: 調整している鏡頭
	float TitleShotLen(int i) const;
	float m_titleShotFade = 1.2f;	// 鏡頭の終わりに黒くなる / 次の鏡頭の始めに明ける時間(秒)
	float m_titleShotTime = 0.0f;	// 今の鏡頭の経過(秒)
	float m_titleShotBlack = 0.0f;	// 今の黒さ(0..1)。SPACE の導入が始まったら 0 へ戻す
	void  UpdateTitleShot(float tick);
	bool  TitleShotFrame(DirectX::XMFLOAT3& eye, DirectX::XMFLOAT3& look);	// 今の鏡頭の位置と注視点。矮人が無ければ false
	float m_introFadeSec = 2.5f;	// 開始・終了の過場で画面が黒くなる / 明ける時間(各秒)。他の転場(1秒)とは別。BGM のクロスフェードは この2倍。F5 / introfade
	void  BeginIntro();		// 決定 → 画面が黒くなる裏でゲームを開始(Title.cpp)
	void  StartFromTitle();	// 真っ黒の瞬間: ゲームを開始し、工位の視点へ即座に入る
	void  QuitWithFade();	// 画面が黒くなり切ってからゲームを終了する
	float m_logoFadeTime    = 1.0f;					// 決定後、ロゴが線形に淡出する時間(秒)。黒幕と同時に進む
	//    導入の段階(2026-12-03 から画面が黒くなる過場):
	//      LogoFade   : 黒幕が下りる + ロゴとタイトル BGM が消える。まだタイトル(鎚は打ち続ける)。
	//      Arrive     : 真っ黒の瞬間にゲーム開始。工位へ入る過渡は黒の裏で即座に終わる。
	//      到着       : タイトル BGM を止め、ゲーム BGM を開始 → None(鍛打の操作開始)。
	//    起動時だけの段階(2026-12-18 ユーザー: 多くのゲームの様に、起動 → ロゴ → 開場 → タイトル):
	//      Splash     : 黒の上に、工房のロゴ → 注意(光の点滅・ヘッドホン)を順に淡入・淡出(Opening.cpp UpdateSplash)。
	//      Opening    : 鶏が鳴く夜明けの外 → 矮人が歩いて家へ入る → 暗転 → タイトル(None)。起動の1回だけ。
	enum class IntroPhase { None, LogoFade, Splash, Opening, Arrive };
	IntroPhase m_introPhase = IntroPhase::None;
	float m_introTimer = 0.0f;						// LogoFade の経過秒

	//--- 開場(Opening.cpp。2026-12-18 ユーザー案)。暗転 + 鶏の声 → 夜明けの家の外が明ける → 矮人が歩いて裏口から入る → 暗転 → 金床。
	//    位置は全部「裏口の扉」からの相対(DoorFrame)= 家や扉を動かしても構図が付いて来る。
	//    軸 = 横(外から扉を見て右)・上・外(扉から家の外へ)。原点 = 閉じた扉の中心の真下の地面。
	struct OpeningShot
	{
		float eye0[3], eye1[3];		// カメラ: 始め → 終わり(横・上・外 m)
		float look0[3], look1[3];	// 見る所: 始め → 終わり(lookDwarf の時は使わない)
		float sec;					// 長さ(秒)。最後の鏡頭は開場の終わりまで続く(sec はカメラが終わりに着く時間)
		bool  lookDwarf;			// true = 歩いている矮人の頭を見る(カメラが追う)
	};
	static constexpr int OPENING_SHOTS = 2;
	OpeningShot m_openShots[OPENING_SHOTS] = {
		{ { -4.0f, 3.0f, 11.0f }, { -3.0f, 2.4f, 9.0f }, { 0.0f, 1.6f, 0.0f }, { 0.0f, 1.4f, 0.0f }, 6.0f, false },	// 1: 遠景。夜明けの家と、歩いて来る矮人
		{ { -2.2f, 1.4f, 3.2f }, { -1.6f, 1.3f, 2.4f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, 8.0f, true },	// 2: 扉の横から、入って行く矮人を追う
	};
	bool  m_openingOn      = true;	// 起動時にロゴと開場を流す(F5 で切ると次の起動から直接タイトル。調整・試遊の時短用)
	float m_openStart[2]   = { 7.0f, 2.5f };	// 矮人が歩き出す点(扉から 外 m・横 m)
	float m_openDoorFront  = 1.0f;	// 扉の前の点(扉から外へ m)。ここで向きを変えて真っ直ぐ入る。板が掃く範囲より内なら範囲の外まで延ばす(OpeningDoorFront)
	float m_openInside     = 2.5f;	// 入ってから歩く先(扉から家の中へ m)
	float m_openBlackSec   = 2.0f;	// 最初の黒(鶏が鳴く)の長さ(秒)
	float m_openFadeInSec  = 2.5f;	// 黒から外の景色が明けるまで(秒)
	float m_openCrowAt     = 0.3f;	// 黒になってから鶏が鳴くまで(秒)
	float m_openSunTime    = 0.03f;	// 開場の太陽(SunCycle::time01。0 = 日の出)。終わったら設定の時刻へ戻す
	float m_openEndFadeSec = 1.2f;	// 終わりに黒くなる時間(秒)。矮人はその間も歩き続け、扉の奥へ消える
	float m_openSpeedScale = 1.0f;	// 歩く速さの倍率。1 = 歩く動作の歩幅から求めた速さ(足が地面の上を滑らない)
	int   m_openShotEdit   = 0;		// F5: 調整している鏡頭
	static constexpr float OPEN_ROOSTER_VOLUME = 0.8f;
	static constexpr float OPEN_TURN_RATE      = 5.0f;	// 曲がり角で体の向きが新しい道へ寄る速さ(1/s。指数で追う = フレームレート非依存)
	static constexpr float OPEN_DOOR_LEAD      = 1.3f;	// 扉の前に着く「扉の開く時間 × これ」秒前に扉を開け始める = 立ち止まらずに入れる(1 より大きい = 少し余裕を持って開き切る)
	static constexpr float OPEN_DOOR_SWING_CLEAR = 0.4f;	// 外へ開く板が掃く範囲(板の幅)から、さらに空ける距離(m)= 矮人の体の半分ほど
	static constexpr float OPEN_SKIP_HINT_ALPHA = 0.55f;	// 「スキップ」の案内の濃さ(映像の邪魔をしない)
	// 開場の状態(BeginOpening で毎回作り直す)
	float m_openTime    = 0.0f;		// 開場の経過(秒。最初の黒を含む)
	float m_openWalked  = 0.0f;		// 道に沿って歩いた距離(m)
	float m_openClip    = 0.0f;		// 歩く動作の時刻(秒)
	float m_openYaw     = 0.0f;		// 矮人の体の向き(rad。atan2(x, z) の規約)
	bool  m_openEnding  = false;	// 終わりの暗転を始めた
	bool  m_openCrowed  = false;	// 鶏が鳴いた
	bool  m_openStepAlt = false;	// 足音の 1 / 2 を交互に
	// 歩く動作から測る値(LoadDwarf → MeasureWalkClip。モデル空間の単位)
	float m_walkClipSpeed = 0.0f;	// 歩く速さ(モデル空間の単位/秒)。0 = 測れなかった → OPEN_FALLBACK_SPEED
	float m_walkPlant[2]  = { -1.0f, -1.0f };	// 左右の足が地面に着く動作の時刻(秒)= 足音を鳴らす瞬間
	static constexpr float OPEN_FALLBACK_SPEED = 1.0f;	// 動作が無い / 測れない時の歩く速さ(m/s)
	bool  OpeningActive() const { return m_state == GAME_TITLE && m_introPhase == IntroPhase::Opening; }
	void  BeginOpening();		// 真っ黒の瞬間: 開場を始める(夜明けへ、扉を閉じ、矮人を道の始めへ)
	void  UpdateOpening(float tick);
	void  EndOpening();			// 暗転してタイトルへ(自然に終わった / スキップ)
	//--- 起動の札(Splash): 黒の上に1枚ずつ 淡入 → 止まる → 淡出 → 少し黒 → 次の札。決定/戻るでその札を淡出へ飛ばす
	enum class SplashCard { Studio, Notice, Count };	// 工房のロゴ(倉鼠) / 注意(光の点滅・ヘッドホン)
	static constexpr const char* SPLASH_LOGO_IMAGE = "Assets/Ui/Logo/studio_hamster.png";	// ChatGPT で作った倉鼠(CREDITS.txt)
	static constexpr float SPLASH_FADE_SEC        = 0.7f;	// 札が淡入 / 淡出する時間(秒)
	static constexpr float SPLASH_LOGO_HOLD_SEC   = 2.6f;	// ロゴが止まって見えている時間(秒)。途中で名前が「カン」と出る
	// ロゴの札の名前(2026-12-18 ユーザー): 倉鼠が先に出て、一拍おいて名前が金床の音と一緒に出る
	static constexpr const char* SPLASH_CREDIT_TEXT = "A  GAME  BY    SOU  SYUUHOU";
	static constexpr float SPLASH_NAME_DELAY_SEC  = 0.5f;	// ロゴが出切ってから名前が出るまで(秒)
	static constexpr float SPLASH_NAME_FADE_SEC   = 0.12f;	// 名前が出る速さ(秒)。音と同時に「パッ」と見える短さ
	static constexpr float SPLASH_NAME_SE_VOLUME  = 0.8f;	// 名前と一緒に鳴る金床の音(SE_ANVIL1 = 実録音)
	static constexpr float SPLASH_LOGO_CENTER_Y   = 0.45f;	// ロゴの中心(画面の高さの割合)。名前の分だけ上へ
	static constexpr float SPLASH_NAME_Y          = 0.76f;	// 名前の中心(画面の高さの割合)
	static constexpr float SPLASH_NAME_HEIGHT     = 0.034f;	// 名前の文字の高さ(画面の高さの割合)
	bool  m_splashNameShown = false;	// 今の札で名前を出した(音を1回だけ鳴らす)
	static constexpr float SPLASH_NOTICE_HOLD_SEC = 3.5f;	// 注意が止まって見えている時間(秒)= 3 行を読み切れる長さ
	static constexpr float SPLASH_GAP_SEC         = 0.4f;	// 札と札の間の真っ黒(秒)
	static constexpr float SPLASH_LOGO_HEIGHT     = 0.42f;	// ロゴの高さ(画面の高さに対する割合)
	int   m_splashCard = 0;		// 今の札(SplashCard)
	float m_splashTime = 0.0f;	// 今の札の経過(秒)
	void  BeginSplash();		// 起動: 黒にして最初の札から(Init)
	void  UpdateSplash(float tick);
	float SplashHoldSec(int card) const;
	float SplashAlpha() const;	// 今の札の濃さ(0..1)
	float SplashNameAt() const;		// ロゴの札で名前が出る時刻(秒)
	float SplashNameAlpha() const;	// 名前の濃さ(0..1)
	void  DrawSplash();			// 今の札を描く(HUD.cpp)
	void  StartPlayBgmCrossfade();	// ゲーム BGM を 0 から鳴らし、UpdateIntro のクロスフェードを始める
	bool  DoorFrame(DirectX::XMVECTOR& center, DirectX::XMVECTOR& out);	// 閉じた扉の中心と、外への水平の向き
	float DoorWidth();			// 扉の板の幅(m)= 外へ開く板が地面を掃く半径
	float OpeningDoorFront();	// 扉の前の曲がり角(扉から外へ m)。板の範囲の外
	bool  OpeningFrame(DirectX::XMVECTOR& origin, DirectX::XMVECTOR& side, DirectX::XMVECTOR& out);	// 開場の座標の原点と軸
	int   OpeningPath(DirectX::XMVECTOR pts[3]);	// 矮人の道(歩き出す点 → 扉の前 → 家の中)。作れなければ 0
	float OpeningWalkSpeed() const;	// 世界の歩く速さ(m/s)
	DirectX::XMMATRIX OpeningDwarfWorld();
	void  OpeningCamera(DirectX::XMFLOAT3& eye, DirectX::XMFLOAT3& look);
	void  MeasureWalkClip();	// 歩く動作の歩幅 → 速さ、足が着く時刻を測る(一度だけ)
	void  DrawOpeningHint();	// 「スキップ」の小さな案内
	static constexpr float TITLE_BGM_VOLUME     = 0.40f;	// タイトル BGM の音量(淡出はここから 0 へ)
	static constexpr float PLAY_BGM_VOLUME      = 0.45f;	// ゲーム中 BGM の音量
	int   m_playBgm     = -1;	// 今鳴らしているゲーム中BGM(Audio::SoundId, -1 = まだ無し = Stop は何もしない)。BeginIntro が決め、止める所はこれを止める
	float m_bgmCrossTime = -1.0f;	// タイトル→ゲームの BGM クロスフェードの経過(秒)。-1 = していない(Title.cpp UpdateIntro)
	static constexpr float TITLE_FADE_SE_VOLUME = 1.0f;		// ロゴ淡出の効果音の音量
	// メニューの音量(2026-11-02)
	static constexpr float UI_MOVE_VOLUME    = 0.5f;
	static constexpr float UI_CONFIRM_VOLUME = 0.7f;
	static constexpr float UI_BACK_VOLUME    = 0.6f;
	static constexpr float UI_SLIDER_VOLUME  = 0.5f;
	static constexpr float UI_PAUSE_VOLUME   = 0.6f;
	const int* m_menuSoundOf  = nullptr;	// 今開いているメニューの選択の変数(UpdateMenuSounds)
	int        m_menuSoundSel = 0;			// その前のフレームの値
	void  UpdateMenuSounds();				// 選ぶ項目が変わったら鳴らす(キーでもマウスでも、ここ1か所で検出)
	void  UpdateIntro(float tick);					// 導入の段階を進める(黒幕が下りる間にタイトル BGM を消す)
	void  FinishIntro();							// 金床に着いた: BGM を切り替えて導入を終える
	void  ApplyTitleCamera();						// 標題カメラを適用
	void  ResetTitleStage();						// タイトルの舞台: 金床の上に新しい熱い鉄(起動時/結果→タイトル)
	static constexpr float DWARF_CLIP_FPS = 30.0f;
	static constexpr float TITLE_CONTACT_TIME = 32.0f / DWARF_CLIP_FPS; // Authored contact frame, zero-based.
	void  UpdateTitleHammer(float tick);			// タイトル: 鎚が一定間隔で振りかぶって打つ(火花+金床音)
	// --- 矮人の主人公(Dwarf.cpp)。今はタイトルで金床の工位に立ち、鎚で打つ。2026-12-02
	void  LoadDwarf();
	void  UpdateDwarf(float tick);
	void  DrawDwarf();
	DirectX::XMMATRIX DwarfWorld();			// 今の場面の立ち位置(タイトル = 金床の工位 / 結算 = DwarfResultWorld)
	DirectX::XMMATRIX DwarfResultWorld();	// 結算: 剣の展示の横(鏡頭の引きの構図で金床の向こう)
	float m_dwarfResultScreen[2] = { 0.30f, 0.50f };	// 結算: 足元を置く画面の位置(左上 0,0 … 右下 1,1。最後の引きの鏡頭で。F5)
	void  DwarfLookAtCamera(DirectX::FXMVECTOR eyeWorld);	// 胸・首・頭を少しずつ回してカメラを見上げる
	static constexpr float DWARF_LOOK_MAX = 1.0f;	// 見上げる角の上限(rad)
	bool DwarfFirstPerson() const;
	bool DwarfToolWorld(DirectX::XMMATRIX& world);
	// 金床の一人称の腕: 2026-12-03 ユーザー判断で保留(F5 で見えず、今は難しい)。他が全部できてから再開する。
	// コードは残すが、F5 の切替と forge_tuning.txt の dwarfViewArms は外した = 常に OFF
	bool m_dwarfFpOn = false;
	float m_dwarfHammerRoll = DirectX::XM_PI;	// タイトルの鎚を柄の軸の周りに回す角(rad)。2026-12-03 F5: 逆さに握っていた = 半回転。F5 / dwarfTools
	float m_dwarfTongsOff[3] = { 0.20f, 0.05f, 0.0f };	// タイトルの火钳を下げる左腿の点(m): 外へ・上へ・前へ(左股関節の骨から)。F5 / dwarfTools
	float m_dwarfTitleYaw = -0.6f;	// タイトル: 鎚の当たる点を中心に矮人を回す角(rad)。0 = 鉄の長さの向きに立つ = 鉄が腹を貫く(2026-12-03 F5)。− = 鉄が矮人の左(火钳の側)を通る。F5 / dwarfTools
	// タイトルの正しい握り(2026-12-05 朝向き IK)。目標の手の向きを鎚から決める: 人差し指の付け根 − 小指の付け根 = 柄の頭の方、
	//   手首 → 中指の付け根 = 打つ面の向き。肘の向き(ポール)は「手首の曲げ・ねじれが一番小さい所」を探す。F5 / dwarfGripIK
	float m_dwarfGripBlend = 1.0f;			// 正しい握りへ寄せる割合。0 = 動画のまま(反手), 1 = 正手
	float m_dwarfGripTwistShare = 0.5f;		// 残ったねじれ(前腕の軸の周り)のうち前腕の骨が受け持つ割合(残りは手首)
	float m_dwarfGripPoleWeight = 0.3f;		// 肘を動画の位置から回す事の重さ(rad あたり)。大きい = 肘は動画のまま、手首で合わせる
	DirectX::XMFLOAT4X4 m_titleGripSocket = {};	// 握り直す前の插座(モデル空間)= 動画の鎚の位置と向き。鎚はこれで描く
	bool  m_titleGripValid = false;			// 今のフレームで m_titleGripSocket を作れたか
	DirectX::XMFLOAT3 m_hammerFaceLocal = { 0, 0, 0 };	// 鎚の打つ面の向き(鎚のメッシュ空間)。当たる瞬間に下を向く頭の軸の向き
	bool  m_hammerFaceReady = false;
	bool  m_showGripDebug = false;			// F4「矮人の握り」: 柄・打つ面・拳の向きの矢印(透視)
	float m_gripDbgPole = 0.0f, m_gripDbgTwist = 0.0f, m_gripDbgBend = 0.0f;
	float m_dwarfGripElbowDown = 1.0f;		// 肘を下へ寄せる強さ(肘が一番上と一番下の差 = この 2 倍の rad 分の重さ)。F5 / dwarfGripIK
	float m_gripDbgReach = 0.0f;			// F4 表示: 肩 → 手首の行き先 ÷ 腕の長さ(1 以上 = 届かない)
	bool  m_gripHavePrev = false;			// 前のフレームの肘・ねじれを覚えているか(連続性。ResetRunState で消す)
	float m_gripPrevPole = 0.0f, m_gripPrevTwist = 0.0f, m_gripPrevTime = 0.0f;	// 前のフレームの肘の角・前腕のねじれ(rad)・動画の時間(s)	// F4 表示用(rad): 選んだ肘の角・前腕のねじれ・手首の残り
	void FindTitleHammerFace();
	void DrawGripDebug();
	float DwarfScale() const;
	void FitTitleHammer();
	void ReachRightWrist(DirectX::FXMVECTOR target);	// 右の二骨 IK: 手首を target(モデル空間 cm)へ。手の向きは残す
	void TurnTitleGrip();							// タイトル: 鎚から決めた正しい手の向きへ、肘を選んで腕を解き直す(鎚は動画のまま)
	float m_fpReach = 0.0f; // Blend camera-relative placement toward the physical contact.
	float m_fpArmSize = 0.80f; // Viewmodel proportion, independent of target depth.
	float m_titleTempo = 1.0f; // Playback and contact marker share this rate.
	float m_titleFitWindow = 0.24f; // Seconds around contact influenced by arm IK.
	Model* m_fpArms = nullptr;
	float m_fpReleaseCharge = 0.0f;
	float m_fpRecoilTime = -1.0f; // Negative while outside the recoil clip.
	Model* m_dwarf = nullptr;
	float m_dwarfTime = 0.0f;				// 動作の時刻(秒。ループ)
	static constexpr const char* DWARF_WALK_CLIP = "Walk";	// 開場の歩く動作(Mixamo "Walking", anim_walk.fbx)
	float m_dwarfModelHeight = 0.0f;		// モデル空間の背丈(頭の先〜つま先の骨。LoadDwarf で測る)
	float m_dwarfToeY = 0.0f;				// モデル空間のつま先の高さ(足を床に付ける)
	float m_dwarfYaw = DirectX::XM_PI;		// モデルの正面のずれ(rad。F5 / forge_tuning.txt の dwarf)。この FBX は -Z が正面 = 半回転(2026-12-02 F5: 背中を向けていた)
	static constexpr float DWARF_TOP_ABOVE_EYE = 0.12f;	// 目から頭の先までの高さ(m)= 背丈 = m_walkEyeH + これ
	void  UpdateHammerFollow(float tick);			// 鎚の横位置(XZ)を照準点へ平滑追従(タイトル/鍛造で共用)
	void  DrawTitleLogo(float alpha);				// ロゴ「FORGE」(左上。alpha で淡出)

	//--- 指引 UI(宏観チュートリアル, HUD.cpp)。「今どの工程か / 次にどこへ行くか」だけを示す。
	//    「どこを叩け」等の微観の指示は出さない(KCD式: 誤りだけ主人公の独白で知らせる)。
	//    文言・工程名は配方(WeaponRecipe)が持つ=換武器で自動的に変わる。
	float m_stepChangedAt = -1000.0f;				// 工程が変わった時刻(m_time)。工程リストの強調に使う
	//    案内文は「工程」だけでなく「今の状況」で変わる(コンテキストヒント): 鍛造中に鉄が冷めた→炉へ、
	//    片面が仕上がった→裏返せ、炉で熱くなった→金床へ…。工程(配方)より細かい「今やること」を示す。
	const char* m_guideText = "";					// 今の案内文(UpdateGuide が決める)
	Station     m_guideGoal = Station::Anvil;		// 今向かうべき工位(目印の行き先)
	float       m_guideChangedAt = -1000.0f;		// 案内文が変わった時刻(m_time)。淡入に使う
	void  UpdateGuide();							// 状況から m_guideText / m_guideGoal を決める(毎フレーム, Update)
	const char* GuideFor(Station& goal) const;		// その判定本体: 工程の文(GuideForStep) + 見習いは「どう動くか」(MoveHint)
	const char* GuideForStep(Station& goal) const;	// 工程と状況から「今何をするか」と行き先(優先度の高い状況から順に見る)
	const char* MoveHint(Station goal) const;		// 行き先の工位にいない時の「ボタン + 行き先」(見習いだけ。無ければ nullptr)
	void  DrawStepTracker();						// 画面左: 工程リスト(済=●/今=強調/未=○)。クエストトラッカー
	//    工程リストの各行の「済」状態。済は一度きりではなく「今も成り立っているか」で毎フレーム判定する
	//    (例: 鍛造中に鉄が冷めた → 「加熱」の行は済でなくなる)。
	//    前フレームと比べて切り替わった瞬間(エッジ検出)の時刻を覚え、取り消し線を引く/消すアニメに使う。
	struct TrackerRow
	{
		bool  completed = false;		// 今この行は済か
		float changedAt = -1000.0f;		// completed が切り替わった時刻(m_time)。アニメの起点
	};
	std::vector<TrackerRow> m_trackerRows;			// 配方の工程と同じ数(UpdateTracker が合わせる)
	void  UpdateTracker();							// 各行の completed を判定し、切り替わりを検出(毎フレーム)
	bool  PlayHudVisible() const { return m_introPhase != IntroPhase::Arrive && m_shotMode == ShotMode::Normal; }	// 遊び中の HUD が画面に出ているか(DrawUI と UpdateTracker が同じ判定を使う)
	//--- 撮影モード(2026-10-23 宣伝映像の撮影用。H で順に切替): 操作の UI を隠し、ゲームの効果(火花・蒸気・剣閃・揺れ)だけを残す。
	//    UI の効果音(工程リストの鉛筆/消しゴム・工程の札)も PlayHudVisible に従って鳴らない。BGM は M(SceneRoot)で別に消す。
	enum class ShotMode { Normal, Clean, CleanNoBanner, Count };	// 普通 / UI なし(「一刀両断」は出す) / UI なし+「一刀両断」も無し
	ShotMode m_shotMode = ShotMode::Normal;		// 遊び1回ごとには戻さない(撮影中に何度も遊ぶ)
	bool  RowCompleted(int i, bool wasCompleted) const;	// i 行目は今「済」か(加熱の行は温度で生きている)
	float ReadyTemp(StepName next) const;			// その工程を始めるのに十分な温度(加熱の行が「済」になる)
	float MinWorkTemp(StepName next) const;		// その工程ができる最低温度(下回ると加熱の行が「済」でなくなる)
	//    操作説明=キーアイコン(Kenney Input Prompts, CC0)+一言。表には「動作」を書き、絵は今の機器に合わせて InputPrompts が選ぶ。
	struct KeyHint
	{
		static const int MAX_ICONS = 4;			// 1つの説明に並べるアイコンの最大数(WASD=4)
		InputGlyph  glyph;						// どの操作か(Action::Use / AxisPrompt::Move 等)
		const char* label;						// 何が起きるか(UTF-8)
	};
	void  DrawKeyHints(const KeyHint* hints, int count, float yRatio, float alpha = 1.0f, bool alignRight = false);	// 1行に並べる(既定 = 中央揃え / alignRight = 右下のボタンガイド用)
	void  DrawMenuButtonGuide();	// メニューの右下: [決定] [戻る] のボタンガイド(今の機器の絵)

	//====================================================================
	//  操作の案内(チュートリアル / 救急)。データ駆動 = 下の LESSONS 表(Tutorial.cpp)。2026-10-12 阶段 C
	//    1つの「課(Lesson)」= 動く絵(何をするか) + 一言 + 「できた」の量 + 救急の条件。
	//    表の順番 = 優先順位。今の状況で要る課(LessonActive)のうち、表で一番上の物を1つだけ出す。
	//    ・チュートリアル: まだ覚えていない課を順に教える(できるまで出し続ける。他の操作は止めない=軟性)。
	//                      長く進まなければ絵が脈打って注意を引く(アイドルヒント)。
	//    ・救急(両モード): 覚えた後 / 通常モードでも、同じ誤りを繰り返す・長く進まない時だけ出す。正しくできたら消える。
	//    「できた」は課ごとの単調に増える量(LessonMetric: 有効打の数 / ふいごを踏んだ秒 / 裏返した回数 …)で測る。
	//    新しい工程(焼き戻し・試し斬り等)の課 = 表に行を足し、LessonActive/LessonMetric に case を足すだけ。
	//====================================================================
	enum class LessonId
	{
		Flip, LeaveCold, Aim, Strike, ReadGauge, HitScale,		// 金床
		TakeOut, Bellows, WaitHot,								// 炉
		GripIron, PutDown, WalkTo,								// 走動・搬運
		GrindFlip, GrindRun, GrindSlide,						// 砥石(GrindRun = 左の長押しと右の連打を同時に)
		Temper, TemperBellows,													// 炉の上で焼き戻し(2026-10-27: ガイド付きで一通り遊ぶ為に追加)
		Plunge, Stir,											// 水槽
		Slash,												// 試し切り
		Count
	};
	enum class LessonAnim		// 課の動く絵の種類(同じ操作は同じ絵)
	{
		MouseVertical,			// マウスを上下に動かす
		HandHorizontal,			// 手を左右に動かす(焼き戻しで刃を炭の上で滑らせる)
		StrikeHold,				// 左ボタンを押し続けて溜める → 離す
		FlipHold,				// 裏返し: F を押し続ける(押している間は実際の進み)
		PressKey,				// キーを1回押す(押下を繰り返す)。キーは LessonDef::key
		PointGauge,				// 温度ゲージの目指す範囲を囲み、上から矢印で指す(範囲は LessonGaugeRange)
		Walk,					// WASD で歩く
		GrindFlipHold,			// 砥石の裏返し: F を押し続ける(押している間は実際の進み)
		GrindRun,				// 砥石: 左の長押し + 右の連打 を並べ、今できている方を薄くする(できていない方が目立つ)
		GrindSlide,				// 砥石: 長押し + 連打 を続けたまま 左右に滑らせる(3つを並べる=「左右だけ」と誤解させない)
	};
	struct LessonDef
	{
		LessonId    id;
		LessonAnim  anim;
		Action      key;			// HoldKey / PressKey で見せる動作(絵は今の機器に合わせる)。不要なら Action::Count
		const char* text;			// 絵の下の一言(日本語)。キー名は {Interact} 等の印で書く(InputPrompts::Pieces がボタンの絵にする)
		float       need;			// 「できた」とみなす LessonMetric の増え量
		float       rescueIdle;		// 救急: この秒数、状況が続いて進まなければ出す(0 = 使わない)
		int         rescueMistakes;	// 救急: この回数、誤りを重ねたら出す(0 = 使わない)
		bool        remind = false;	// 「思い出させる」課: 覚えた後(と通常モード)は、場面の中で LessonMetric が止まった時だけ出し、
		                           	//   進めば黙って消える(弾ける演出・確認音・救急の待ち時間なし)。砥石の基本操作の様に、止めると困る操作用
	};
	static const LessonDef LESSONS[];	// 表(Tutorial.cpp)。順番 = LessonId の順 = 優先順位
	struct LessonState
	{
		bool  learned   = false;		// チュートリアルで覚えたか(この回)
		bool  based     = false;		// 教え始めの量を取ったか
		float base      = 0.0f;			// 教え始め / 救急を出した時の LessonMetric(ここからの増えで「できた」を測る)
		float lastMetric= 0.0f;			// 前フレームの LessonMetric(増えた=進んだ → idle を 0 に)
		float idle      = 0.0f;			// 状況が続いているのに進んでいない秒
		int   mistakes  = 0;			// 救急の為に数える誤りの回数
		float lastMistakeAt = -1000.0f;	// 最後に誤った時刻(LESSON_MISTAKE_FORGET_SEC 誤らなければ回数を 0 に戻す)
		bool  rescue    = false;		// 救急を出している
		float alpha     = 0.0f;			// 表示の濃さ(淡入/淡出)
		float popAt     = -1000.0f;		// 「できた」の弾ける演出と確認音の時刻(m_time)= できた瞬間 + LESSON_POP_DELAY
		bool  popVisible= false;		// できた瞬間に見えていた=弾ける演出と確認音を出す(見えていない課は黙って済ます)
		bool  soundDone = true;			// 確認音を鳴らし終えたか(popAt に1回だけ)
		float lastActiveAt = -1000.0f;	// 最後に場面が合っていた時刻(m_time)。出している課を少しの間残す為
		float rescueClearedAt = -1000.0f;	// 最後に救急が消えた時刻。直後に同じ救急を出さない(弾ける+確認音の繰り返しを防ぐ)
	};
	LessonState m_lessons[(int)LessonId::Count];
	int   m_lessonShown = -1;			// 今出している課(-1 = 無し)。UpdateLessons が決め、DrawLessonPrompts が描く
	bool  m_lessonShownRescue = false;	// それは救急か(false = チュートリアルの教え)
	float m_lessonLearnedAt = -1000.0f;	// チュートリアルで最後に課を覚えた時刻(m_time)。LESSON_NEXT_DELAY_SEC の間は次の課を出さない
	bool  LessonActive(LessonId id) const;		// 今の状況でその課が意味を持つか(工位・温度・面…)
	float LessonMetric(LessonId id) const;		// その課の「正しくできた」量(単調に増える)
	void  NoteLessonMistake(LessonId id);		// 遊びのコードが誤りを報告する(空振り / 完成済みの所を叩く …)
	void  UpdateLessons(float dt);				// 毎フレーム(Update): 進み/放置/救急/覚えた/確認音 と、出す課を決める
	void  PopLesson(LessonState& l);			// 「できた」: 弾ける演出と確認音を予約
	//--- 初めての一拍(2026-12-13 審査会 12-12「案内を読み飛ばす」→ ユーザー決定: 見習いだけ、工程ごとに初めての時だけ強制の一拍)。
	//    画面を暗くし、見る物(鉄・刃・水槽・藁人形)だけ普段の明るさで残す(スポットライト)+ 主人公の独白で「何を見るか」を一言。
	//    「どこを叩け」は言わない(見方だけ)。その工程の動作を1回すると解ける。ボタンで飛ばせない。2回目以降は出さない(思い出させない)。
	//    いつ出すか / 何で解けるかは課(LessonActive / LessonMetric)を使い回す = 規則は1か所。表 FIRST_BEATS(Tutorial.cpp)= データ。
	enum class FirstBeat { Heat, Forge, Grind, Quench, Temper, Cut, Count };
	struct FirstBeatDef
	{
		FirstBeat   id;
		LessonId    when;		// この課が意味を持つ状況になったら出す(LessonActive)
		const char* line;		// 主人公の独白(UTF-8)= 何を見るか
	};
	static const FirstBeatDef FIRST_BEATS[(int)FirstBeat::Count];	// 表(Tutorial.cpp)。順番 = FirstBeat の順(行が多すぎればコンパイルエラー。足りないと空行になるので Count と揃える)
	bool  m_beatSeen[(int)FirstBeat::Count] = {};	// その一拍をもう済ませたか(この回の中。ResetRunState で戻す)
	int   m_beatActive = -1;					// 今出している一拍(-1 = 無し)
	float m_beatBase   = 0.0f;					// 出した時の「できた」量(BeatMetric)。ここから増えたら解ける
	float m_beatDim    = 0.0f;					// 暗さの濃さ 0..1(出る/消える時に滑らかに)
	int   m_beatSpot   = -1;					// 暗幕が照らしている一拍(解けた後も淡出の間は同じ物を照らす)
	bool  FirstBeatsOn() const;					// 一拍を出す回か(見習いの通常の一通りだけ。課程のチュートリアル・職人・マイスターは出さない)
	float BeatMetric(FirstBeat b) const;		// 解ける量(単調に増える)。多くは課の量、研ぎ = 研ぎ上がったセルの数、焼き戻し = 刃先の色の進み
	bool  BeatSpotShape(FirstBeat b, DirectX::XMFLOAT3& a, DirectX::XMFLOAT3& e, float& radius);	// 照らす形 = ワールドの線分 a-e + 半径(m)。画面ではカプセルの穴
	void  UpdateFirstBeats(float dt);			// 毎フレーム(Update): 出す / 解く / 暗さ
	void  DrawFirstBeatDim();					// 暗幕(穴あき)。HUD の一番下に描く=文字や案内は暗くならない
	static constexpr float BEAT_DIM_ALPHA     = 0.68f;	// 暗幕の濃さ(0..1。示意図と同じ)
	static constexpr float BEAT_FADE_SEC      = 0.35f;	// 暗くなる / 明るく戻るのにかかる秒
	static constexpr float BEAT_IRON_RADIUS   = 0.08f;	// 鉄(刃)を照らす太さ(半径 m)= 刃の幅の半分 + 余裕
	static constexpr float BEAT_SPOT_MAX_RATIO = 0.30f;	// 穴の太さ(半径)の最大(画面高さ比)= 手前に伸びる鉄でも画面が全部明るくならない
	static constexpr float BEAT_NEAR_Z        = 0.05f;	// これよりカメラに近い所は切り落とす(m。カメラの後ろへ回った端が画面の反対側へ飛ばない様に)
	static constexpr float BEAT_SPOT_MIN_RATIO = 0.08f;	// 楕円の半径の最小(画面高さ比)= 小さく映る物でも見える
	static constexpr float BEAT_SPOT_FEATHER  = 0.35f;	// 楕円の縁のぼかしの幅(半径比)
	static constexpr int   BEAT_SPOT_SEGMENTS = 64;		// 楕円の分割数
	static constexpr float BEAT_TEMPER_DONE   = 0.05f;	// 焼き戻しの一拍: 刃先の色の位置(0 = 銀)がここまで進んだら「色が変わり始めた」
	static constexpr float BEAT_DUMMY_HEIGHT  = 1.7f;	// 藁人形を照らす時の高さ(m。柱の根元から)
	static constexpr float BEAT_DUMMY_RADIUS  = 0.35f;	// 〃 胴の太さの半分(m)
	void  DrawLessonPrompts();					// 出している課の絵と一言(弾ける演出を含む)
	void  DrawLessonAnim(const LessonDef& d, float alpha, float scale, unsigned int tint);	// 課の絵を種類で描き分け
	//--- 画面下の中央の1列(2026-11 審査会: UI が4か所に散っていた → 1か所へ)。下から: 操作ガイド / 温度ゲージ / 一言の目標 / 独白。
	//    課(チュートリアル・救急)はこの列の上(Tutorial.cpp の LESSON_CENTER_Y)。値はすべて画面高さ比(縦位置の中心 or 上端)。
	static constexpr float HUD_HINTS_Y_RATIO     = 0.955f;	// 操作ガイドの縦位置
	static constexpr float HUD_GOAL_Y_RATIO      = 0.805f;	// 一言の目標(今何をするか)の縦位置(中心)
	static constexpr float HUD_MONOLOGUE_Y_RATIO = 0.750f;	// 独白・翻面の字幕・過熱の警告の縦位置(中心)。同じ欄を優先順で使う
	//--- 温度ゲージの位置(DrawHeatGauge と課の「ゲージを指す」で共有=指す所とゲージが必ず一致)
	static constexpr float HEAT_TRACK_W_RATIO = 0.40f;	// 槽の幅(画面幅比)。画面中央に置く。槽の左端=温度0 / 右端=温度1
	static constexpr float HEAT_TRACK_H_RATIO = 0.026f;	// 槽の高さ(画面高さ比)
	static constexpr float HEAT_TRACK_Y_RATIO = 0.865f;	// 槽の上端(画面高さ比)= 操作ガイドのすぐ上
	static constexpr float GAUGE_IDLE_ALPHA   = 0.20f;	// 温度を使わない所(歩いている等)のゲージの濃さ。消すと「鉄が冷めていく」が見えなくなるので薄く残す
	static constexpr float GAUGE_FADE_OUT_LAMBDA = 1.5f;	// 薄くなる速さ(Damp率, 1/秒)。ゆっくり(約2秒)=目を引かない
	static constexpr float GAUGE_FADE_IN_LAMBDA  = 6.0f;	// 濃くなる速さ。使う所に着いたらすぐ読める様に速く(課の出る速さと同じ)
	// できてから「弾ける+確認音」までの間。叩いた瞬間にできる(金床の音と重なる)ので、少し遅らせて「カン！…チーン」と聞かせる。
	static constexpr float LESSON_POP_DELAY   = 0.2f;
	static constexpr float LESSON_NUDGE_SEC   = 8.0f;	// チュートリアル: この秒数進まなければ絵を脈打たせる(アイドルヒント)
	// チュートリアル: 課を覚えてから次の課を出すまでの秒(2026-10-29 プレイテスト: 次の課がすぐ出て、同じ動きで一瞬で終わり気付かれなかった)。
	//   この間の進みは次の課に数えない(教え始めの量は「出した時」に取る)。
	static constexpr float LESSON_NEXT_DELAY_SEC = 1.0f;
	// 出している課は、場面が合わなくなってもこの秒数は残す(2026-10-12 不具合: 砥石の回転が閾値の前後を行き来し、
	//   ペダル ↔ 刃を当てる の案内が踏む度に入れ替わって、弾ける演出と確認音が何度も出た)。
	static constexpr float LESSON_HOLD_SEC    = 1.5f;
	static constexpr float LESSON_RESCUE_COOLDOWN = 8.0f;	// 救急が消えてから、同じ救急をまた出せるまでの秒
	// 誤りの回数を忘れるまでの秒: この間に次の誤りが無ければ 0 から数え直す=「続けて間違えている」時だけ救急を出す
	//   (2026-10-12: 回数が減らず、ずっと前の誤りと足されて、探っている途中に研ぎの案内が出ていた)
	static constexpr float LESSON_MISTAKE_FORGET_SEC = 5.0f;
	bool  LessonGaugeRange(LessonId id, float& lo, float& hi) const;	// PointGauge で囲む温度の範囲(無ければ false)
	bool  FocusOnGuideTarget() const;			// 走動中、行き先(鉄 or 工位)を見ていて E が効くか
	int   m_leaveCount  = 0;					// 工位を離れた回数(LessonMetric: LeaveCold / TakeOut)
	int   m_gripCount   = 0;					// 鉄を掴んだ回数(GripIron)
	int   m_putCount    = 0;					// 鉄を工位に置いた回数(PutDown)
	int   m_reachCount  = 0;					// 歩いて行き先に着いた(E が効く様になった)回数(WalkTo)
	int   m_heatReadyCount = 0;				// 炉の中で目指す温度に達した回数(WaitHot)
	bool  m_prevFocusGoal = false;				// 前フレーム行き先を見ていたか(着いた瞬間を数える)
	bool  m_prevHeatReady = false;				// 前フレーム炉の中で目指す温度に達していたか(達した瞬間を数える)
	float m_aimTravel = 0.0f;					// 狙いを動かした量の累計(LessonMetric: Aim)
	float m_lastAimRail = -1.0f;				// 前フレームの狙い(累計を出す為)
	int   m_validStrikes = 0;					// 有効打の数(LessonMetric: Strike)
	float m_bellowsHeldSec = 0.0f;				// ふいごを押していた秒の累計(LessonMetric: Bellows)
	int   m_flipCount    = 0;					// 金床で裏返した回数(LessonMetric: Flip)
	float m_grindRunTime   = 0.0f;				// 左の長押し + 研げる速さで回っている砥石 で研いでいた秒(GrindRun)
	bool  GrindRunning() const;					// 今、研げている(左を押していて、砥石が研げる速さで回っている)
	void  DrawGrindRunLesson(float alpha, float scale, unsigned int tint, float xShift = 0.0f);	// 左の長押し + 右の連打(できている方を薄く)。xShift = 案内の中心から横へずらす(px)
	float m_grindSlideTravel = 0.0f;			// 当てたまま刃を滑らせた量(GrindSlide)
	int   m_grindFlipCount = 0;					// 砥石で裏返した回数(GrindFlip)
	int   m_plungeCount    = 0;					// 刃を水に入れた回数(Plunge)
	float m_temperSlideTravel = 0.0f;			// 焼き戻しで刃を炭の上で滑らせた量(m_temperU の変化の合計。Temper)
	float m_stirTravel     = 0.0f;				// 水の中で揺すった量(m。Stir)
	//--- 走動の行き先の目印を点滅させる(2026-10-12 ユーザー決定): 同じ行き先へ歩き出してから WALK_BLINK_AFTER 秒着かなければ ▼と名前が点滅。
	float m_walkGoalTime = 0.0f;				// 今の行き先へ向かっている秒(行き先が変わる/工位に入ると 0)
	const char* m_walkGoalLabel = nullptr;		// 前フレームの行き先の名前(変わったら計り直し)
	static constexpr float WALK_BLINK_AFTER = 5.0f;
	static constexpr float WALK_BLINK_HZ    = 2.0f;	// 点滅の速さ(回/秒)
	float HearthTargetTemp() const;				// 炉で目指す温度(焼入れ前なら火花の温度、鍛造中なら作業できる温度)
	void  DrawHoldKeyLesson(Action key, float alpha, float scale, unsigned int tint);	// キーを押し続ける(押下→溜まる輪)
	void  DrawStrikeHoldLesson(float alpha, float scale, unsigned int tint);	// 左ボタンを押し続けて溜める → 離す
	void  DrawTapKeyLesson(Action key, float alpha, float scale, unsigned int tint);	// キーを押す(押下→離すを繰り返す)
	void  DrawGaugePointLesson(float lo, float hi, float alpha, float scale);	// 温度ゲージの範囲を囲んで指す
	void  DrawWalkLesson(float alpha, float scale, unsigned int tint);		// WASD
	DirectX::XMFLOAT2 LessonCenter(LessonAnim anim) const;	// 課の絵の中心(画面上 px)。WASD だけ左下、他は中央の刃の下
	bool  DrawLessonPicture(LessonId id, float centerX, float centerY, float alpha, float scale, unsigned int tint);	// 指示図(何をするか)。表に無い課は false
	//--- 指示図の表(データ。Tutorial.cpp)。1コマ = 台(base)+ 姿勢(pose)の2層。コマを跳ばして止める(リミテッドアニメ)。
	//    コマごとに台も姿勢も替えられる(例: 氧化皮を叩くと台が「斑が1つ減った絵」に替わる)。
	//    姿勢の層は少しずらす/傾けることもできる(瞄準: 同じ手の絵を刃に沿って跳ばす)。
	//    形式は ChatGPT の書き出し(Assets/UI/Lessons/v2/ANIMATION_FORMAT.md と各 *_animation.json)と同じ。
	struct LessonPictFrame
	{
		const char* base;	// 台の画像(LESSON_PICT_DIR からのファイル名)。動かさない
		const char* pose;	// 姿勢の画像(手と道具)
		float hold;			// このコマで止まる秒(補間しない)
		float dx, dy;		// 姿勢の層のずれ(図の原寸 = 512px の座標で)
		float tilt;			// 姿勢の層の傾き(rad。正 = 時計回り。支点 pivot のまわり)
		float pivotX, pivotY;	// 傾きの支点(原寸の座標)。道具の当たる所(鎚頭など)にすると、傾けても狙いが外れない
	};
	struct LessonPicture
	{
		static const int MAX_FRAMES = 6;
		LessonId        id;
		float           halo;			// 姿勢の層の周りの暗い縁(原寸 px。0 = 無し)。道具と刃の線がくっつく図だけ使う
		int             frameCount;
		LessonPictFrame frames[MAX_FRAMES];
	};
	static const LessonPicture LESSON_PICTURES[];
	void  DrawAxisLesson(AxisPrompt axis, int towards, float alpha, float scale, unsigned int tint, float xShift = 0.0f, const char* label = nullptr);	// マウス/スティックを上下・左右に(towards: 0 往復 / −1 上・左 / +1 下・右)。xShift = 横へずらす(px) / label = 絵の上の一言
	void  DrawFlipHoldPrompt(float alpha, float scale, unsigned int tint, const char* label);	// 裏返し: F + 押した長さの輪(離すと減る)
	void  DrawHoldProgressPrompt(Action key, float fill01, bool pressed, const char* label, float alpha, float scale, unsigned int tint);	// 長押しの進み(共通の見た目)。label=nullptr で一言なし
	bool  LessonDrawsFlip() const { return m_lessonShown == (int)LessonId::Flip; }	// 裏返しの輪を課が描いている(DrawPlayUI が重ねない)
	bool  LessonDrawsGrindFlip() const { return m_lessonShown == (int)LessonId::GrindFlip; }	// 砥石の裏返しも同じ
	bool  GuideTarget(DirectX::XMFLOAT3& pos, const char*& label);	// 走動中に次に向かう点(鉄 or 工位)。無ければ false
	void  DrawObjectiveMarker();					// 向かう点の上に目印。画面外なら画面端に矢印(オフスクリーンインジケーター)
	static const char* StationName(Station s);		// 工位の呼び名(目印・工程の札で共通)
	const char* StationPropKey(Station s) const;	// 工位を表す道具のキー(互動の表 INTERACTABLES から引く=表が正)

	//--- 次の行き先を気付かせる(2026-10-15 試遊: 目印の▼に気付かなかった → 2026-10-17 ユーザー決定「両方やる」)
	//  ① 工程の札: 工程が進んだ瞬間、画面中央に「〜 完了 → 次：〜(工位へ)」を出し、工程リストへ縮みながら飛ばす(=目を工程リストへ連れて行く)
	//  ② 工位の光: 次に向かう工位を、縁の光(PS_StageProp)+輪郭線(OutlineRender, 背面法)でゆっくり明滅させる。近づくと消える
	void  ShowStepBanner(int prevIdx);				// AdvanceStep から: 札の文を作り、時刻を記録し、合図の音を鳴らす
	void  DrawStepBanner();							// 札の描画(出る → 留まる → 工程リストへ飛ぶ)
	void  UpdateStationHighlight(float dt);			// 光らせる工位と濃さ(淡入/淡出)を決める
	float StationHighlight(const std::string& propKey) const;	// その道具の今の光の強さ(明滅込み 0..1)。描画が読む
	std::string m_bannerText;						// 札の文(工程が進んだ時に作る)
	float m_bannerAt = -1000.0f;					// 札を出した時刻(m_time)
	DirectX::XMFLOAT2 m_trackerNowPos = { 0.0f, 0.0f };	// 工程リストの「今」の行の位置(画面 px)。札の飛び先(DrawStepTracker が毎フレーム書く)
	//--- 工程リストは普段は隠す。工程が変わった時に少しの間 / Tab(手柄: ビュー)を押している間だけ左から滑り出る(LoL の得点表の様に)
	float m_trackerSlide    = 0.0f;		// 今どれだけ出ているか(0 = 画面の左の外 / 1 = 出ている)
	float m_trackerPopUntil = -1000.0f;	// この時刻(m_time)までは出しておく(工程が変わった時。札が飛び込んだ後 TRACKER_POP_SEC)
	int   m_trackerDoneFaces = -1;		// 前のフレームの「仕上がった面(表/裏)」の数。増えた瞬間に出す(-1 = まだ数えていない)
	static constexpr float TRACKER_POP_SEC      = 2.0f;	// 札が飛び込んでから / 面が仕上がってから 引っ込むまでの秒
	static constexpr float TRACKER_PEEK_EDGE    = 0.12f;	// 引っ込んでいる時に画面に残す端の幅(パネルの幅に対する比)
	static constexpr float TRACKER_SLIDE_LAMBDA = 10.0f;	// 滑る速さ(Damp率, 1/秒)
	Station m_hiStation = Station::Anvil;			// 光らせている工位
	float m_hiAlpha = 0.0f;							// その光の濃さ(淡入/淡出)
	static constexpr float BANNER_IN_SEC     = 0.30f;	// 札が出るまで(淡入+少し大きくなる)
	static constexpr float BANNER_HOLD_SEC   = 1.60f;	// 中央に留まる秒(文を読む時間)
	static constexpr float BANNER_FLY_SEC    = 0.70f;	// 工程リストへ飛ぶ秒
	static constexpr float BANNER_Y_RATIO    = 0.30f;	// 中央に出る縦位置(画面高さ比)。上の案内の紙片と金床の間
	static constexpr float BANNER_TEXT_SCALE = 1.15f;	// 文字の大きさ(游明朝の焼き寸に対する倍率)
	static constexpr float BANNER_IN_SCALE   = 0.9f;	// 出始めの大きさ(→1へ)
	static constexpr float BANNER_END_SCALE  = 0.25f;	// 工程リストに着いた時の大きさ
	static constexpr float BANNER_SE_VOLUME  = 0.9f;	// 合図の音の大きさ
	static constexpr float STATION_HI_NEAR    = 2.2f;	// 工位の中心からこれより近いと光を消す(m)=着いたら邪魔しない
	static constexpr float STATION_HI_IN      = 2.0f;	// 光が付く速さ(Damp率, 1/秒)
	static constexpr float STATION_HI_OUT     = 4.0f;	// 光が消える速さ(同)
	static constexpr float STATION_HI_PULSE_HZ = 0.6f;	// 明滅の速さ(回/秒)=呼吸の様にゆっくり
	static constexpr float STATION_HI_PULSE_MIN = 0.45f;	// 明滅の一番暗い時(最大に対する比)
	static constexpr float STATION_HI_GLOW    = 0.12f;	// 縁の光の最大の強さ(PS_StageProp の maps.w)。HDR に足すので自動露出で何倍にもなる(0.6 で金床が真っ白に飛んだ 2026-10-19)
	static constexpr float STATION_OUTLINE_M  = 0.012f;	// 輪郭線の太さ(m)=押し出す距離
	static constexpr float STATION_OUTLINE_ALPHA = 0.85f;	// 輪郭線の最大の濃さ
	static constexpr float STATION_OUTLINE_BRIGHT = 0.35f;	// 輪郭線の明るさ(HDR。暗い部屋では自動露出で持ち上がるので 1 未満)

	//====================================================================
	//  震動(手柄)の手応え表。2026-10-13 阶段 D-2 = 試作の値(ユーザーが手で確かめて調整する)
	//    Rumble = { low(左の重い錘=重さ・柔らかさ), high(右の軽い錘=硬さ・細かさ), 左扳机, 右扳机 }(各 0..1)
	//    物理の状態から強さを決める: 打撃=溜めた力 × 鉄の温度(熱い=柔らかい=低く重い / 冷たい=硬い=高く鋭い)、
	//    研ぎ=研ぎ音と同じ量(m_grindVol)、焼入れ=沸き立ち(m_boil。膜沸騰は静か / 核沸騰は激しい)。
	//====================================================================
	// 鎚は3段階(2026-10-14 ユーザーと合意): ① 溜め ② 当たる ③ 跳ね返り
	// ① 溜め(押している間ずっと): 叩く指(RT)に張り詰める感じ。量 = 溜めた力 m_charge(弓を引き絞る様に強くなる)
	// 2026-11 審査会: 溜めの間は弱く(0.45 → 0.15)、当たる瞬間を一番強く = 対比で打撃が重く感じる
	// 2026-12-02 ユーザー(F5): 溜めがまだ強い・当たった後が弱い → 溜めを約 4 割へ、当たる/跳ね返りを強く・長く
	static constexpr Rumble RUMBLE_CHARGE            = { 0.03f, 0.0f, 0.0f, 0.06f };
	// ② 当たる。強さ amp = BASE + GAIN × 溜めた力(試遊 2026-10-14: 弱すぎた → 底上げ。溜めきれば重い錘が 1.0)
	static constexpr float  RUMBLE_STRIKE_BASE       = 0.8f;	// 一番弱く叩いた時(旧 0.5)
	static constexpr float  RUMBLE_STRIKE_GAIN       = 0.2f;	// 溜めきった時に足される分(BASE + GAIN = 1)
	//   ②-a 衝撃の頭(トランジェント): ごく短く鋭い「カッ」= 鉄と鉄がぶつかった瞬間
	static constexpr Rumble RUMBLE_STRIKE_TRANSIENT  = { 0.0f, 1.0f, 0.0f, 1.0f };
	static constexpr float  RUMBLE_STRIKE_TRANSIENT_SEC = 0.035f;
	//   ②-b 本体: 少し長い「ドン」。low/high の配分は鉄の柔らかさ(熱いほど low = 重く柔らかい)
	static constexpr float  RUMBLE_STRIKE_LOW_SOFT   = 1.0f;	// 熱い鉄: 重い錘の割合(ドスッ)
	static constexpr float  RUMBLE_STRIKE_LOW_HARD   = 0.6f;	// 緑帯の下端の鉄: 重い錘の割合
	static constexpr float  RUMBLE_STRIKE_HIGH_SOFT  = 0.3f;	// 熱い鉄: 軽い錘の割合
	static constexpr float  RUMBLE_STRIKE_HIGH_HARD  = 0.9f;	// 緑帯の下端の鉄: 軽い錘の割合(カンッ)
	static constexpr float  RUMBLE_STRIKE_SEC        = 0.20f;	// 手に残る長さ(後の跳ね返りと分ける。旧 0.12 は短くて弱く感じた)
	static constexpr float  RUMBLE_STRIKE_TRIGGER    = 1.0f;	// 叩く指(RT)への「コツン」の強さ(× amp)
	static constexpr float  RUMBLE_STRIKE_TRIGGER_SEC = 0.12f;	// 旧 0.08
	// ③ 跳ね返り(2026-10-14 2回目の試遊で作り直し): 画面の鎚が跳ねている間ずっと、その揺れの大きさで震わせる。
	//    揺れの大きさ(振幅)A = √(静止位置からのずれ² + (速さ/ω)²)。ばねの「位置と速さ」を合わせた量なので、
	//    上の端でも下の端でも 0 にならず、阻尼で滑らかに小さくなる = 画面の鎚の揺れの大きさと同じ時間で消える。
	//    強さ = A ÷ 打った瞬間の A(1 → 0)× 鉄の硬さ。重い錘だけは速さで脈打たせて「ブルン、ブルン」の手触りを付ける。
	//    当たる震動(②)が終わってから始まる(2026-11 審査会: 同時だと打撃の芯がぼけた)。跳ね返りは軽い錘・扳机が主
	static constexpr Rumble RUMBLE_REBOUND           = { 1.0f, 1.0f, 0.0f, 1.0f };	// 旧 { 0.6, 1.0, 0, 0.7 }
	static constexpr float  REBOUND_END              = 0.08f;	// 揺れが最初のこの割合まで小さくなったら終わり(止まった)
	static constexpr float  REBOUND_HARDNESS_HARD    = 1.0f;	// 冷打・金床だけを打った(空振り): 硬い物はよく跳ね返す
	static constexpr float  REBOUND_HARDNESS_SOFT    = 0.8f;	// 緑帯の上端の熱い鉄: 鎚を受け止める(死に打ち)。0.35 / 0.5 も弱く感じた(ほとんどの打撃は熱い鉄 = これが普段の強さ)
	float m_reboundHardness = REBOUND_HARDNESS_HARD;	// 直前の一打が何を打ったか(跳ね返りの震動の量に掛ける)
	float m_reboundRef      = 0.0f;		// 打った瞬間の揺れの大きさ(振幅)。以後の強さの基準
	bool  m_reboundActive   = false;	// 打った後、跳ね返りを震わせているか
	float HammerSwingAmplitude() const;	// 鎚の今の揺れの大きさ(ばねの振幅)
	void  StartReboundHaptics(float delaySec);	// 打った瞬間(m_hammer.Rebound の直後)に呼ぶ。delaySec 後から震わせる(当たる震動の長さ)
	float m_reboundStartAt  = 0.0f;		// 跳ね返りの震動を始める時刻(m_time)
	void  UpdateReboundHaptics();		// ③ 跳ね返りの震動(毎フレーム)
	float IronSoftness(float heat) const;			// 緑帯の中の位置 0(下端=硬い)..1(上端=柔らかい)

	//--- 炉の火(部屋を照らす光源)。ゲームの状態で変わる = 状態駆動(炭の光・音・震動と同じ考え方)
	//    火の光らしさ = ① 明るさが速く不規則に揺れる ② 光る所(火の位置)も揺れる = 物の明暗とハイライトが動く
	//      どちらも周波数の違う正弦波の重ね合わせ(倍音が整数倍でない = 繰り返しが目立たない)。一様乱数だとガクガク跳ねる
	//    ふいご: 踏むと炭が燃え上がる → 部屋も明るくなる(離すとゆっくり戻る)
	//    2026-10-16 F5: 旧(±12%・ゆっくり・位置固定)は「ただの点光源」にしか見えなかった → 速く・深く・位置も揺らす。値はここの既定
	static constexpr float FIRE_FLICKER_HZ[3]     = { 1.3f, 3.7f, 8.9f };	// 重ねる波の速さ(回/秒)。基音 + 非整数倍の倍音(炎のちらつきは数 Hz)
	static constexpr float FIRE_FLICKER_WEIGHT[3] = { 0.5f, 0.3f, 0.2f };	// 各波の重み(合計 1)
	static constexpr float FIRE_FLICKER_PHASE[3]  = { 0.0f, 1.3f, 2.9f };	// 各波の位相(同時に山が来ない様にずらす)
	static constexpr float FIRE_JITTER_HZ[3]      = { 0.9f, 1.7f, 2.3f };	// 火の位置の揺れの速さ(回/秒)。x / y / z で別の速さ = 同じ所を往復しない
	static constexpr float FIRE_BOOST_RISE        = 4.0f;	// 踏んだ時に明るくなる速さ(Damp率, 1/秒)= 送った風ですぐ燃え上がる
	static constexpr float FIRE_BOOST_FALL        = 0.8f;	// 離した時に戻る速さ(Damp率, 1/秒)= 炭はゆっくり落ち着く
	float m_fireFlickerAmount = 0.30f;				// 揺らぎの深さ(明るさの ±割合)
	float m_fireFlickerSpeed  = 1.0f;				// 揺らぎの速さの倍率
	float m_fireJitter        = 0.06f;				// 火の位置の揺れの幅(m)
	float m_fireBellowsBoost  = 1.6f;				// ふいごを踏んでいる間の明るさの倍率
	float m_fireBoost = 1.0f;						// ふいごによる今の明るさの倍率(UpdateHeat が動かす)
	float FireLightScale() const;					// 揺らぎ × ふいご
	void  FireLightPos(float out[3]) const;			// 揺れた火の位置(炉床 m_coalPos + 揺れ)。光の計算だけに使う(火花・炭の位置は動かさない)
	// 冷打: 硬い鉄を叩いた「ガツン」。手応えが悪い=衝撃だけ大きく、軽い錘(鋭い)が主
	static constexpr Rumble RUMBLE_COLD_HIT          = { 0.6f, 1.0f, 0.0f, 1.0f };
	static constexpr float  RUMBLE_COLD_HIT_SEC      = 0.20f;
	// ふいご(踏んでいる間ずっと): 風の低いうなり + 踏んでいる左扳机(LT)に軽く
	static constexpr Rumble RUMBLE_BELLOWS           = { 0.15f, 0.0f, 0.2f, 0.0f };
	// 研ぎ(当てている間ずっと): 量は研ぎ音(m_grindVol 0..1)に掛ける。細かいザラザラ=軽い錘が主 + 刃を当てている左扳机(LT)
	static constexpr Rumble RUMBLE_GRIND             = { 0.08f, 0.35f, 0.3f, 0.0f };
	// ペダルを1回踏んだ(踏んでいる右扳机 RT に)
	static constexpr Rumble RUMBLE_PEDAL             = { 0.0f, 0.0f, 0.0f, 0.4f };
	static constexpr float  RUMBLE_PEDAL_SEC         = 0.05f;
	// 焼入れ: 入水の瞬間の爆発
	static constexpr Rumble RUMBLE_QUENCH_CONTACT    = { 1.0f, 0.7f, 0.0f, 0.0f };
	static constexpr float  RUMBLE_QUENCH_CONTACT_SEC = 0.5f;
	// 焼入れ: 沸き立ち(m_boil 0..1)に掛ける持続の震え
	static constexpr Rumble RUMBLE_BOIL              = { 0.3f, 0.2f, 0.0f, 0.0f };
	// 焼入れ: 揺すって蒸気の膜を破った瞬間(「破れた」と手で分かる)
	static constexpr Rumble RUMBLE_FILM_BREAK        = { 0.6f, 0.4f, 0.0f, 0.0f };
	static constexpr float  RUMBLE_FILM_BREAK_SEC    = 0.25f;
	// 裏返し(金床/砥石)が終わって刃が置かれた「コトン」
	static constexpr Rumble RUMBLE_FLIP              = { 0.4f, 0.15f, 0.0f, 0.0f };
	static constexpr float  RUMBLE_FLIP_SEC          = 0.10f;
	struct StrikeFeel;	// 打撃の手応えの3段(下で定義)
	void  PulseStrike(float power, float heat, const StrikeFeel* feel = nullptr);	// 打撃の震動(溜めた力 × 温度で強さと音色を決める。feel = 成形できた打撃の3段の強さ)

	//--- 温度パラメータ(加熱速度は上の COAL_HEAT_RATE / BELLOWS_HEAT_RATE)
	// 打撃CDは調整しやすいようメンバー変数(m_strikeCDMax)。自然冷却速度は m_forging.coolRate
	// 緑帯に「実際に居られる時間」を2倍に(2026-10-12 試遊: 皆が短すぎると感じた。ユーザー決定=帯の幅と冷え方を半々で):
	//   時間 ∝ 帯の幅 / 冷える速さ。帯を 1.5 倍(0.30 → 0.45, 下へ広げる)× 冷え方を 0.75 倍(coolRate / STRIKE_COOL)= 1.5 / 0.75 = 2 倍。
	//   上へは広げられない(すぐ上が過熱 OVERHEAT。START_HEAT=IDEAL_MAX は FORGE_FULL_TEMP 以上の制約もある)ので下限を下げる。
	//   下限は冷打の線(COLD_LIMIT)より上に保つ=「緑の外の冷たい鉄」はまだ残る。
	static constexpr float IDEAL_MIN = 0.40f;	// 最適温度帯(下限)。旧 0.55
	static constexpr float IDEAL_MAX = 0.85f;	// 最適温度帯(上限)
	static constexpr float OVERHEAT  = ForgingSim::BURN_TEMP;	// これ以上は過熱(鋼を痛める)= 鋼が燃えて火花を噴く温度(唯一の定義は ForgingSim)
	static constexpr float FORGE_READY_MARGIN = 0.05f;	// 加熱の行が「済」になるのは緑帯の下端よりこれだけ上(済/未済のチラつき防止)
	// 炉で「十分に熱い」= 金床へ戻ってよい温度(2026-10-12 ユーザーが温度ゲージに印を付けて決定: 緑帯の上の方〜過熱の手前)。
	//   緑帯に入った所(ReadyTemp)でも叩けるが、すぐ冷めて叩ける回数が少ない → ここまで待つ様に案内する。
	//   案内の段階: 〜ReadyTemp「赤くなるまで熱する」/ 〜FORGE_FULL_TEMP「叩けるがもう少し待つ」/ それ以上「十分。金床へ」
	static constexpr float FORGE_FULL_TEMP = 0.80f;
	static_assert(FORGE_FULL_TEMP > IDEAL_MIN + FORGE_READY_MARGIN && FORGE_FULL_TEMP < OVERHEAT,
	              "FORGE_FULL_TEMP must be above the 'can strike' line and below overheating");
	// 淬火できる温度の上限。過熱した鋼を急冷すると結晶が粗く脆くなり、淬割れ(焼き割れ)する。
	//   → 淬火は「QUENCH_MIN_TEMP 以上、QUENCH_MAX_TEMP 以下」の窓の中だけ(ユーザー同意 2026-10-02)。
	static constexpr float QUENCH_MAX_TEMP = OVERHEAT;
	// 開局の鉄の温度 = 適温帯の上限(ユーザー決定)。タイトルで打ち続けていた「熱い鉄」をそのまま受け継ぐ。
	//   FORGE_FULL_TEMP 以上なので配方の最初の「加熱」工程は即完了=鍛打から始まる(配方は変えない)。
	static constexpr float START_HEAT = IDEAL_MAX;
	// 炭火だけの温度は過熱より上でなければならない(=炉に置いたままなら上がり続けて過熱する。炉が勝手に温度を保たない)。
	// 調整で崩したらコンパイルエラーで気付ける様にする。
	static_assert(COAL_FIRE_TEMP > OVERHEAT && COAL_FIRE_TEMP <= BELLOWS_FIRE_TEMP,
	              "COAL_FIRE_TEMP must be above OVERHEAT (iron left in the fire keeps heating) and not above the bellows fire");
	// 開局の温度が「十分に熱い」線を下回ると、最初の「加熱」工程が即完了せず「鍛打から開始」が崩れる。
	static_assert(START_HEAT >= FORGE_FULL_TEMP && START_HEAT < OVERHEAT,
	              "START_HEAT must be hot enough to work (skips the first Heat step) but not overheated");

	//--- 打撃パラメータ
	static constexpr float CHARGE_RATE = 1.6f;	// 蓄力速度(/秒, 満蓄力まで約0.6秒)
	static constexpr float STRIKE_COOL = 0.015f;	// 1打ごとに下がる温度。旧 0.02 × 0.75(緑帯に居られる時間を延ばす。上の IDEAL_MIN の説明)
	static constexpr float COLD_LIMIT  = 0.35f;	// これ未満は冷たすぎ(ほぼ変形せず割れる)
	static_assert(IDEAL_MIN > COLD_LIMIT, "the forging band must start above the cold-strike line");	// 緑帯を下へ広げても冷打の線は越えない
	static constexpr float CADENCE_MIN = 0.45f;	// 良い打撃間隔の下限(これより速いと駄目)
	static constexpr float CADENCE_MAX = 1.00f;	// 良い打撃間隔の上限(これより遅いと駄目)
	static constexpr int   GROOVE_HITS = 2;		// この回数だけ良いテンポが続くと効率アップ
	static constexpr float BURN_RATE   = 0.18f;	// 過熱で放置したとき鋼が焼ける速度(/秒)

	//--- 打撃品質・評価・フィードバックの調整値(旧: DoStrike にベタ書きだった係数群)
	static constexpr float HEAT_EFF_COLD = 0.10f;	// 冷たい鋼での変形効率(ほぼ効かない)
	static constexpr float HEAT_EFF_OVER = 0.70f;	// 過熱鋼での変形効率(効くが品質悪)
	static constexpr float GROOVE_MULT   = 1.30f;	// リズムが乗ったときの変形効率倍率
	static constexpr float POWER_PERFECT = 0.85f;	// この蓄力以上でPERFECT判定
	static constexpr float POWER_GOOD    = 0.50f;	// この蓄力以上でGOOD判定
	static constexpr float QUALITY_PERFECT = 1.0f;	// PERFECT打の品質
	static constexpr float QUALITY_GOOD    = 0.7f;	// GOOD打の品質
	static constexpr float QUALITY_WEAK    = 0.4f;	// WEAK打の品質
	static constexpr float QUALITY_COLD_HIT = -0.5f;	// 冷打の品質(職人/マイスター)。負 = 平均を下げる罰(2026-11 審査会: 上手い人と差を付ける)。試遊で調整
	static constexpr float GROOVE_QUALITY_BONUS = 0.20f;	// リズム時の品質ボーナス
	static constexpr int   SCORE_PER_QUALITY = 100;	// 品質1.0あたりの得点
	static constexpr float POPUP_LIFE = 0.8f;		// 打撃フィードバック文字の表示時間(秒)
	//--- 打撃の手応えの3段(2026-12-16 ユーザー: WEAK / GOOD / PERFECT の差をはっきり。旧は溜めの量で連続的に少し変わるだけ=文字以外ほぼ同じ)。
	//    鉄を成形できた打撃(Shaped)だけに使う。冷打・熱すぎ・完成済みは今まで通り。F5「打撃の手応え」、forge_tuning.txt "strikefeel"
	enum StrikeTier { TIER_WEAK, TIER_GOOD, TIER_PERFECT, TIER_COUNT };
	struct StrikeFeel
	{
		float shake;	// 画面の縦揺れ(m_shake。1 = 一番大きい)
		float rumble;	// 手柄の震動の強さ(倍。1 = 満)
		float sparks;	// 火花の量と勢い(倍)
		float volume;	// 金床音の大きさ
	};
	StrikeFeel m_strikeFeel[TIER_COUNT] = {
		{ 0.25f, 0.35f, 0.45f, 0.55f },	// WEAK: 打ち込めていない = 小さく軽い
		{ 0.65f, 0.75f, 1.00f, 0.85f },	// GOOD: 今までの手応えに近い
		{ 1.00f, 1.00f, 1.80f, 1.00f },	// PERFECT: 一番大きい + ヒットストップ + 雷 + 澄んだ余韻
	};
	float m_perfectHitstop = 0.06f;	// PERFECT の瞬間、鎚が鉄に食い込んだまま止まる秒(ヒットストップ)
	float m_forgeHitstop   = 0.0f;	// 残りのヒットストップ秒(この回の状態。ResetRunState で戻す)
	StrikeTier TierOf(float power) const { return power > POWER_PERFECT ? TIER_PERFECT : (power > POWER_GOOD ? TIER_GOOD : TIER_WEAK); }
	// 溜めが PERFECT に届いた合図(2026-12-16 ユーザー: どうすれば PERFECT か自分でも分からない)。
	//   放せば PERFECT になる溜めに達した瞬間、鎚の頭がキラッと光り「キン」。判定は打撃と同じ式(TierOf(ImpactPower(ImpactSpeedFor)))= ずれない
	bool  m_chargeReady = false;	// 今の溜めで合図を出したか(溜め直す毎に戻す)
	static constexpr float CHARGE_READY_GLINT_SEC   = 0.35f;	// 鎚の頭の光芒が出ている秒
	static constexpr float CHARGE_READY_GLINT_SCALE = 0.8f;		// 光芒の大きさ(研ぎの仕上がり = 1)
	static constexpr float CHARGE_READY_VOLUME      = 0.8f;		// 「キン」の大きさ
	bool  ChargeIsPerfect() const;	// 今放せば PERFECT か

	//--- PERFECT の雷(2026-12-16 ユーザー: 鎚から刃へ雷が流れる = 気持ちいい + PERFECT を狙わせる。参考 God of War の雷の鎚)。
	//    プロシージャルな稲妻(中点変位法 midpoint displacement)を、カメラを向く光の帯(加算)で描く。貼图なし。StrikeLightning.cpp
	//    鎚の頭 → 打った所へ数本 + 打った所から刃の両端へ這う 2 本(這う長さは時間で伸びる)。形は BOLT_FLICKER_SEC ごとに作り直す(ちらつき)。
	struct LightningBolt
	{
		std::vector<DirectX::XMFLOAT3> pts;	// 折れ線(ワールド)
		float width;						// 帯の太さ(m)
		float bright;						// 明るさ(倍)
	};
	std::vector<LightningBolt> m_bolts;		// 今の形
	float m_boltAt = -1000.0f;				// 雷が出た時刻(m_time)。負 = 出ていない
	float m_boltShapedAt = -1000.0f;		// 最後に形を作り直した時刻
	DirectX::XMFLOAT3 m_boltStrike = { 0,0,0 };				// 打った所(鉄の上面)
	DirectX::XMFLOAT3 m_boltAxis = { 0,0,1 };				// 刃の長手の向き(ワールド, 長さ1)
	float m_boltReach[2] = {};								// 打った所から刃の両端までの距離(m)
	std::shared_ptr<MeshBuffer> m_boltMesh;					// 光の帯(毎フレーム頂点を書き換える)
	std::vector<Vertex> m_boltVtx;
	float m_boltLife      = 0.40f;	// 雷が見えている秒(F5)
	float m_boltCrawlSec  = 0.18f;	// 刃の端まで這い切る秒(F5)
	float m_boltWidth     = 0.010f;	// 主の稲妻の帯の太さ(m, F5)
	float m_boltIntensity = 4.0f;	// 明るさ(倍。>1 = ブルームで光る, F5)
	float m_boltVolume = 0.8f;	// 雷の音(SE_BOLT)の大きさ(F5)
	static constexpr float BOLT_FLICKER_SEC   = 0.035f;	// 形を作り直す間隔(秒)= ちらつきの速さ
	static constexpr int   BOLT_HAMMER_COUNT  = 3;		// 鎚の頭 → 打った所の稲妻の本数
	static constexpr float BOLT_HAMMER_SPREAD = 0.035f;	// 鎚の側の始点の散らばり(m。頭のあちこちから出る)
	static constexpr int   BOLT_DEPTH         = 5;		// 中点変位の段数(2^段 の折れ)
	static constexpr float BOLT_JAGGED        = 0.18f;	// 最初の段のずれ(線の長さ比)。段ごとに半分
	static constexpr float BOLT_ALONG_LIFT    = 0.004f;	// 刃の上を這う稲妻を鉄の上面からこれだけ浮かす(m。面に埋もれない)
	static constexpr float BOLT_BRANCH_CHANCE = 0.5f;	// 主の稲妻1本に枝が付く確率
	static constexpr float BOLT_BRANCH_LEN    = 0.35f;	// 枝の長さ(主の長さ比)
	static constexpr float BOLT_BRANCH_WIDTH  = 0.55f;	// 枝の太さ(主の比)
	static constexpr int   BOLT_MAX_SEGMENTS  = 512;	// 1フレームの帯の折れの数の上限(頂点バッファの大きさ)
	static const DirectX::XMFLOAT3 BOLT_COLOR;			// 青白(StrikeLightning.cpp)
	DirectX::XMFLOAT3 HammerHeadWorld();				// ハンマーの頭の中心(ワールド。描画と同じ反冲込みの姿勢)
	void  SpawnStrikeLightning();					// PERFECT の瞬間(DoStrike)
	void  UpdateStrikeLightning();					// 毎フレーム: 形の作り直し・寿命
	void  DrawStrikeLightning();					// 加算の光の帯

	//--- 結果評価(S/A/B/C): 完成度・打撃品質を1本の「出来栄え」0..1へ合成し、閾値で等級化。
	//    「注定成形」ゲームなので形は必ず完成に近づく→評価は「どれだけ綺麗に打てたか」を主にする。
	float GradeScore() const;		// 出来栄え 0..1(=形の一致・打撃品質の合成)
	char  GradeLetter() const;		// GradeScore を S/A/B/C に量子化
	char  LetterOf(float score) const;	// 0..1 の出来を S/A/B/C に(GradeLetter と同じ閾値。結算の工程ごとの評価にも使う)
	float ForgeScore() const;		// 鍛造の工程だけの出来 0..1(形の一致 + 打撃品質。GradeScore と同じ重みの比)
	static constexpr float GRADE_W_MATCH   = 0.35f;	// 出来栄えに占める「形の一致度」の重み
	static constexpr float GRADE_W_QUALITY = 0.45f;	// 同「打撃品質の平均」の重み(綺麗な打鉄を主に評価)
	static constexpr float GRADE_W_QUENCH  = 0.10f;	// 同「淬火の出来」の重み(小さく。ユーザー決定 2026-10-07)
	static constexpr float GRADE_W_TEMPER  = 0.10f;	// 同「焼き戻しの色」の重み(2026-10-19 追加: 形と打撃から 0.05 ずつ移した。4つの和 = 1)
	static constexpr float GRADE_S = 0.90f;	// この出来栄え以上で S
	static constexpr float GRADE_A = 0.75f;	// 〃 A
	static constexpr float GRADE_B = 0.55f;	// 〃 B (未満は C)

	//==================== 試し切り(TestCut.cpp)。2026-10-20 段階1 → 10-21 工程化 → 10-22 構えと集中の一太刀 ====================
	//   焼き戻しを終えると(工程が試し切りに進んだ瞬間)、暗転の間に柄が付き、以後は剣を手で持って歩く(火ばさみは要らない)。
	//   藁人形の前で E → 立つ位置へ。脚は固定・マウスで見回す。
	//   左を長押し = 構え(Vom Tag: 剣を右肩の上に立てる)+ 集中: 照準が呼吸で揺れ、息を吐き切った瞬間が一番静か。
	//   離す = 斬撃(Zornhau: 右上から左下へ斜めに斬り下ろす)一太刀だけ。連撃は無い(一刀両断の主題に合わせた, ユーザー決定 10-22)。
	//   規則(2026-11-01 ユーザー): 需要 = 等級の太刀数(S1 A2 B3 C4)。胴の真ん中を斬る度に 累積 += 力(放す時機で決まる)。累積 >= 需要 で両断。
	//   胴を両断したら工程の完了(TestCutStep)。
	//   「どう斬るか」(入力・振り・力)はここ、「何がどう切れるか」(形・胴の真ん中・切断・物理)は CutTarget に分けた
	//   =後で別の武器の動作(例: 日本刀の居合)へ替えても CutTarget はそのまま使える(デカップリング)。
	//   2026-11 審査会: 藁人形は一列に3体(達成感 = 何体斬れたか。2026-11-30 ユーザー: 4体は不具合が出やすいので3体へ)。手前の1体目が m_cutPosXZ、残りはその後ろへ並ぶ。
	static constexpr int   CUT_DUMMY_COUNT = 3;		// 一列の藁人形の数
	static constexpr float CUT_ROW_SPACING = 1.0f;	// 前後の藁人形の間(m)。斬られた上半分が落ちる場所を空ける
	static constexpr float CUT_ROW_JOG     = 0.10f;	// 1体ごとに同じ向きへ横へずらす量(m)= 列は斜めの一直線(2026-12-16 ユーザー: 互い違いは不揃いに見えた)。
	                                                	//   後ろの頭が見える幅(頭の半幅 0.13)と、縦斬りでも3体目まで届く幅(胴の半幅 0.23 > 2 × 0.10)の間
	static constexpr int   CUT_ARMORED_DUMMY = CUT_DUMMY_COUNT - 1;	// 鋼の鎧を着せる藁人形(列の一番奥 = 最後の関門)
	CutTarget::PartDef BreastplateDef() const;		// 鎧の模型が届くまでの代わり: 胴の前の薄い鋼の箱
	CutTarget m_cutTargets[CUT_DUMMY_COUNT];		// この列の藁人形
	CutTarget::Tuning m_cutParams;					// 列の全員で共有する手応えの調整値(落ちる物理・柱の揺れ・傷の開き)。毎フレーム各体へ渡す
	DirectX::XMFLOAT3 CutDummyFoot(int i);			// i 体目の柱の根元(ワールド)
	int   CutSeveredCount() const;					// 両断された藁人形の数(結算の「両断 N/4」)
	bool  CutRowBox(DirectX::XMFLOAT3& mn, DirectX::XMFLOAT3& mx) const;	// 立っている藁人形全体の箱(互動の範囲)
	int   CutRowRayHit(const DirectX::XMFLOAT3& origin, const DirectX::XMFLOAT3& dir, float& t) const;	// 射線に一番近く当たる藁人形の番号(-1 = 無し)
	static const CutTarget::PartDef CUT_PARTS[];	// 藁人形の部品の表(データ。TestCut.cpp)
	static const int NUM_CUT_PARTS;
	float m_cutPosXZ[2] = { 0.0f, -8.0f };	// 藁人形の柱の根元(ワールド XZ。高さは歩く床)。F4「わら人形を目の前に置く」で決め forge_tuning.txt へ
	float m_cutYaw      = 0.0f;				// 藁人形の向き(rad)
	float m_cutReach    = 2.4f;				// この距離(m)より遠い所には刃が届かない(空振り)
	float CutRowReach() const { return m_cutReach + CUT_ROW_SPACING * (CUT_DUMMY_COUNT - 1); }	// 列の一番奥の藁人形まで届く距離(2026-11-22: 1体用の m_cutReach のままだと奥の2体に届かなかった)
	float m_cutSlashTilt = 0.95f;			// 斬撃の斜めの傾き(rad。0 = 水平に薙ぐ / π/2 = 真上から)。Zornhau = 急な斜め
	float m_cutStandDist = 1.5f;			// 構える位置: 藁人形の柱から何 m 手前に立つか(近すぎると構えた剣が藁人形に入る。2026-10-21 F5)
	float m_cutHitstopCut   = 0.18f;		// 当たった瞬間に試し切りの全てが止まる秒(ヒットストップ): 斬り抜けた時(F5)。0.12 では感じ取れなかった(2026-11-10)
	//--- 試し切りの手応えの差(2026-12-16 ユーザー: 良く斬れる剣ほど利落に)。剣の等級ごとの倍率を、斬った瞬間の震動・画面の揺れ・
	//    視点の振れ・視界の詰まり(FOV)に掛ける。S が一番強い(今までの満の手応え)= 下の等級ほど鈍く軽い。F5「試し切り」、forge_tuning "cutfeel"
	float m_cutFeel[4] = { 1.0f, 0.8f, 0.6f, 0.5f };	// S / A / B / C
	float CutFeelScale() const;	// 今の剣の倍率(チュートリアルの練習 = S)
	float m_cutHitstopStuck = 0.28f;		// 〃 刃が止まった時(長く止める=藁に止められた重さ)(F5)
	float m_swordRecoil    = 0.0f;			// 当たった反動で手が押し戻された量(m)。ばね-ダンパで戻る(鎚・藁人形と同じ)
	float m_swordRecoilVel = 0.0f;			// その速さ(m/s)
	DirectX::XMFLOAT3 m_recoilDir{ 0, 0, 0 };	// 押し戻される向き(ワールド。振りの逆)
	float m_cutStuckSec = 0.6f;				// 斬り切れなかった刃が傷の中で止まっている秒(F5)
	float m_cutPullSec  = 0.6f;				// その刃を引き抜く秒(F5)
	// ---- 剣の姿勢(F6「剣の姿勢」で調整・forge_tuning の swordhold / swordwind に保存) ----
	// 既定値は名前付き(F6 の「既定値に戻す」がここへ戻す。保存済みの値は起動時に上書きされる)
	// 剣の構え(歩く時・振っていない時)。目からの距離(m): 前 / 右 / 上。2026-10-29 ユーザー: FPS の参考(Chivalry 2 / Valorant)の様に、
	//   鍔を画面の右下の外に置き、刃を画面の中央寄りへ斜め上に立てる。
	static constexpr DirectX::XMFLOAT3 HOLD_HAND_DEFAULT = { 0.38f, 0.22f, -0.30f };
	static constexpr DirectX::XMFLOAT3 HOLD_DIR_DEFAULT  = { 0.60f, -0.10f, 1.00f };	// 鍔→切っ先の向きの重み(前 / 右 / 上)。右を負にすると刃が画面の中央へ傾く
	static constexpr float HOLD_ROLL_DEFAULT = 25.0f;	// 刃の平らな面をカメラから何度ねじるか(0 = 平らな面が真正面 = 一番幅広く見える)
	// 振りかぶり(長押しの溜め) = Zornhut(憤怒の構え): 鍔を右肩の前へ引き、柄頭は前(的)を向き、刃は肩越しに後ろへ倒す。
	//   2026-10-29 ユーザー: 刃を立てる Vom Tag は一人称では柄が画面を横切って不自然 → 「柄を前・刃を後ろ」= 体の発力に沿った溜め(God of War)。
	//   同日 F5: 刃を後ろへ倒し過ぎると溜めの間は剣が全く見えない → 手を右下の前へ、刃は斜め後ろ上(画面の右上へ抜ける)。
	static constexpr DirectX::XMFLOAT3 WIND_HAND_DEFAULT = { 0.35f, 0.18f, -0.20f };	// 溜めた時の鍔(手)の位置: 目から 前 / 右 / 上 (m)
	static constexpr float WIND_DEG_DEFAULT  = -110.0f;	// 溜めた時の刃の角度(振りの円弧の上。0 = 正面に当たる所、-90 = 真横に立つ、それより負 = 後ろへ倒れる)
	static constexpr float HILT_SEAT_DEFAULT = 0.0f;	// 柄を刃の根元から切っ先の方へ差し込む深さ(m)。負 = 根元から離す
	DirectX::XMFLOAT3 m_holdHand = HOLD_HAND_DEFAULT;
	DirectX::XMFLOAT3 m_holdDir  = HOLD_DIR_DEFAULT;
	float m_holdRollDeg = HOLD_ROLL_DEFAULT;
	float m_swordBobPerMeter = 0.5f;	// sways per metre walked with the sword. Walking is 4 m/s here: the iron's 1.6 would be 6 steps a second (2026-11-01: "like a speed hack"); 0.5 = 2 a second
	DirectX::XMFLOAT3 m_windHand = WIND_HAND_DEFAULT;
	float m_windDeg  = WIND_DEG_DEFAULT;
	float m_hiltSeat = HILT_SEAT_DEFAULT;
	bool  m_previewWind = false;	// F6: パネルを開いている間、剣を溜めの姿勢で止めて見せる(パネル中はゲーム入力が止まり、長押しできないため)
	bool  m_showCutDebug = false;			// F4: 断片が乗っている切り株の断面(橙の円)
	static constexpr float CUT_STEP_OVER = 0.15f;	// 落ちた断片の上端がこれ(m, 床から)より低ければ歩く時にぶつからない(跨いで通る)
	bool  m_cutNeedsBuild = true;			// 次の更新で藁人形を作り直す(ResetTestCut が立てる。GPU の作成は更新の中だけで行う)
	// 1回の試し切りの記録(ResetTestCut で戻す)
	bool  m_cutSevered   = false;			// 試し切りが終わった(一太刀で何かを斬った = 工程の完了)
	int   m_cutStrikes   = 0;				// 振った回数(操作の案内の「できた」量)
	// 視点(脚は固定、見回しだけ)
	float m_cutLookYaw = 0.0f, m_cutLookPitch = 0.0f;	// 藁人形の正面からのずれ(rad)
	static constexpr float CUT_LOOK_YAW_LIM   = 1.0f;	// 見回せる左右の幅(rad)
	static constexpr float CUT_LOOK_PITCH_LIM = 0.9f;	// 〃 上下
	// 剣の振り(手続き的なアニメーション: 姿勢 = 鍔の位置 + 刃の向き + 刃先の向き を時間で補間)
	struct SwordPose { DirectX::XMFLOAT3 guard, dir, edge; };	// 鍔(手)の位置 / 鍔→切っ先の向き / 刃先が向く向き
	// Stuck = 力が足りず刃が藁人形の中で止まった(2026-10-29) / PullOut = 刃を振りの道に沿って引き抜く(自動)
	// Focus = 使うを押している: ゆっくり振りかぶり、世界が遅くなり、狙いと刃の角度を決める(離すと一太刀)
	enum class SlashPhase { Idle, Focus, Swing, Stuck, PullOut, Recover };
	// 斬る計画: 離した瞬間に決める(準心の所・平面・強さ、それで斬れるか/どこで止まるか)。
	//   振りの円弧もこの瞬間の視線で描く = 刃は狙った所を通り、止まる所で正確に止まる(振りの間のカメラの傾きに引かれない)
	struct StrikePlan
	{
		bool  valid = false;				// 今の振りに計画があるか(Idle に戻ると消える)
		int   target = -1;					// 斬る藁人形(m_cutTargets の番号。-1 = 届かない)
		bool  cutSomething = false;			// この一太刀が何かを斬った(どれか1体でも)= 試し切りの終わり
		bool  willCut[CUT_DUMMY_COUNT] = {};	// 予算の内で斬り抜ける藁人形
		float cost[CUT_DUMMY_COUNT] = {};		// 藁人形ごとに要る断面積(m²。鋼を含む)
		int   stuck = -1;					// 予算が尽きて刃が止まる藁人形(-1 = どこでも止まらない)
		float left = 0.0f;					// その藁人形に入った時の残りの予算(m²)
		DirectX::XMFLOAT3 eye{ 0, 0, 0 }, fwd{ 0, 0, 1 };	// 離した瞬間の目と視線
		bool  reach = false;				// 藁人形が届く所にいた(false = 空振り)
		CutTarget::Aim aim{};
		float power = 0.0f;					// この太刀の力
		CutTarget::StrikeResult judged;		// 斬った時に何が起きるか(CutTarget::Judge)
		float thetaStop  = 0.0f;			// 止まる時: 刃が止まる振りの角度(rad)
	};
	StrikePlan m_plan;
	SwordPose m_stuckPose{};				// 止まった時の剣の姿勢(ワールド。ここで震える)
	float m_stuckTime = 0.0f;				// 止まってからの秒
	DirectX::XMFLOAT4X4 m_stuckDummyWorld{};	// 止まった瞬間の藁人形のワールド行列(FollowDummy の基準)
	SwordPose FollowDummy(const SwordPose& p, float weight);	// 止まってからの藁人形の揺れに、姿勢を付いて行かせる(刃は藁に挟まれている)
	SlashPhase m_slashPhase = SlashPhase::Idle;
	float m_slashT       = 0.0f;			// 今の段階の進み 0..1
	float m_slashHitstop = 0.0f;			// 当たった瞬間の止め(ヒットストップ)の残り秒
	bool  m_slashStruck  = false;			// 今の振りはもう当たり判定を済ませたか
	DirectX::XMFLOAT2 m_slashDir = { -1.0f, -1.0f };	// 振りの向き(画面の右 x / 上 y。長さ1)
	SwordPose m_swordPose{};				// 今の剣の姿勢(ワールド)
	SwordPose m_swordFrom{};				// 今の段階の始めの姿勢(そこから目標へ補間)
	SwordPose m_resultAnvilPose{};			// 結算: 金床の上の姿勢(展示へ浮かび始める所。StartResultStage で記録)
	int   m_swordTipSign = 0;				// 切っ先は刃のローカル長軸の +側(+1)か -側(-1)か。0 = まだ調べていない
	std::shared_ptr<MeshBuffer> m_hiltMetal, m_hiltGrip;	// 柄(鍔+柄頭 / 握り)。最初に描く時に作る
	// 一太刀の試し切り(2026-11-22 ユーザー決定: 集中 → 狙う → 一太刀)。使うを押している間 = 集中: ゆっくり振りかぶり、世界が遅くなる
	//   (刃とカメラは実時間 = 狙える)。その間に準心で狙い、刃の角度を回す(A/D・左スティック。MGR の斬鉄の様に角度は自由)。
	//   離した瞬間に一太刀。何かを斬ったらその一太刀で試し切りは終わり、結果は「両断 N/4」。空を斬った時はやり直せる。
	float m_focusTimeScale = 0.2f;			// 集中している間の世界の速さの倍率(F5)
	// 出来が「一太刀でどこまで斬れるか」を決める(6c): 一太刀の予算 = 藁人形何体分か。手前から順に使い、尽きた藁人形の中で刃が止まる。
	//   予算 = 等級ごとの「藁人形何体分」(CUT_BUDGETS, TestCut.cpp)。1体 = 1、鋼(鎧)を横切ると CUT_STEEL_COST 体分を余計に使う。チュートリアルは無制限。
	float m_lastCutCost = 0.0f, m_lastCutBudget = 0.0f;	// 前の一太刀が使った予算 / その予算(藁人形何体分。F5 で見て合わせる)
	bool  CutPractice() const { return m_tutorial && m_courseIdx >= 0; }	// チュートリアルの課程: 試し切りは練習 = 何度でも・必ず斬れる
	bool  CutRepeats() const { return CutPractice() || m_resultAtCut; }	// 一太刀ごとに藁人形を並べ直す(練習 / 結算の自由な試し切り)
	// F5: 前の一太刀が各藁人形に何をしたか(「4体斬れない」の原因を見る為。2026-11-25)
	enum class CutWhy { None, OutOfReach, Missed, Crossed, Severed, Chipped, Stuck, NotReached };	// Severed = 体の 1/5 以上を斬り落とした / Chipped = それ未満
	float  m_lastCutShare[CUT_DUMMY_COUNT] = {};	// その一太刀が斬り落とした体の割合(体積)
	CutWhy m_lastCutWhy[CUT_DUMMY_COUNT] = {};
	float m_cutPracticeResetAt = -1.0f;		// 練習: この時刻に(黒い幕の裏で)藁人形を並べ直す / 自由な試し切り: この時刻に生え戻りを始める(-1 = 予定なし)
	int   m_cutRecordSevered = 0;			// 記録: 本番の一太刀で両断した数(結算の「両断 N/4」。やり直しの試し切りでは変えない)
	// 結算は藁人形の前で(2026-11-25 ユーザー決定): 一太刀の後、記録を見ながら新しい藁人形を何度でも自由に斬れる(記録は変わらない)
	bool  m_resultAtCut = false;			// 自由な試し切り(室内の結算から使うキーで来る。評価も札も無し。2026-11-30)
	bool  m_cutRestoring = false;			// 自由な試し切り: 斬った藁人形が消えて生え戻っている最中(終わるまで構えられない)
	float m_cutStrawAcc = 0.0f;				// 〃 生え戻る前の端から稲わらを散らす間隔の計時(秒)
	bool  m_resultPending = false;			// 一太刀の札の後: 幕の裏で室内の結算へ入るのを待っている(他の暗転が終わったらすぐ。BeginCutResult)
	void  StartFreeCut();					// 室内の結算 → 藁人形の前で自由な試し切り(TestCut.cpp)
	char  m_bestGrade = 0;					// 最高記録: 一番良かった出来(S/A/B/C。0 = まだ一度も最後まで遊んでいない)。タイトルに出す
	int   m_bestSevered = 0;				// 最高記録: 一太刀で両断した一番多い数
	void  LoadBestRecord();					// Assets/best_record.txt から(起動時)
	void  UpdateBestRecord();				// 一太刀の後: 記録を超えていれば書き換えて保存
	void  ReturnToTitleFromResult();		// 結算から(決定で)タイトルへ
	float m_cutAngle       = 0.0f;			// 刃の振る向き(画面の角度 rad: 0 = 右へ、π/2 = 上へ)。集中の間に回す
	float m_cutSide        = 0.0f;			// 構えている間の体の左右の寄り(m、右が +)。Q/E・LB/RB の任意の操作。斬り終わると真ん中へ戻る
	float m_raiseTime      = 0.0f;			// 集中(振りかぶり)を始めてからの秒(実時間)
	bool  FocusSlowsWorld() const;			// 今、世界が遅くなっているか(集中 / 離して刃が届くまで)
	void  DrawCutLine();					// 集中している間: 準心を通る刃の線(角度の見本)。HUD
	void  FinishTestCut();					// 一太刀が何かを斬った: 試し切りの終わり(「両断 N/4」の札)
	void  AfterCut();						// 一太刀が終わった: 何かを斬っていれば終わり / 空なら剣を下ろしてやり直せる
	float CutGroundY();						// 藁人形が立つ地面の高さ(外の地面の上面。家の床 m_walkFloorY より低い)
	// 刀光(ウェポントレイル): 振りの円弧を式で持っているので、残像は「尾の角度〜頭の角度」の円弧をその場で作る(フレームレートに依らず滑らか)
	float m_trailHead = 0.0f, m_trailTail = 0.0f;	// 刀光の頭(=今の刃)と尾の角度(rad)
	float m_trailAlpha = 0.0f;				// 刀光の濃さ(振り終わると薄れて消える)
	DirectX::XMFLOAT2 m_trailDir = { 1.0f, 0.0f };	// 刀光を描く振りの向き
	std::shared_ptr<MeshBuffer> m_trailMesh;	// 刀光の帯(毎フレーム頂点を書き換える)
	std::vector<Vertex> m_trailVtx;
	DirectX::XMFLOAT2 m_cutKick = { 0.0f, 0.0f };	// 当たった瞬間のカメラの振れ(画面の右 x / 上 y, rad)。すぐ戻る
	float SwordLength();					// 鍔から切っ先までの長さ(m)
	void  AvoidDummy(SwordPose& p);			// 構え/戻りの間、刃が藁人形に入る時は起こして避ける(運搬の UpdateCarryAvoid と同じ考え)
	//    剣を持って歩く時の壁/道具のめり込み回避(2026-12-18 F5: 水槽に刃が刺さった)。運ぶ鉄と同じ 2D レイ(Collision2D)で
	//    先端が当たらない起こし具合(0 = 下段のまま … 1 = 真上)を二分探索し、Damp で追う(m_carryAvoidLambda / Margin を共用)
	float m_swordWallLift = 0.0f;
	void  AvoidWalls(SwordPose& p, float tick);
	void  DrawSwordTrail();					// 刀光(加算合成。不透明の後)+ 一番静かな瞬間の切っ先の光
	// 手応え(2026-10-21 ユーザー:「速い=爽快ではない」。重さ=溜めと振りの対比+当たった時の反応)
	float m_cutLean      = 0.0f;			// 体の入り: -1..1(構え=逆へ捻る / 振り=振りの方向へ乗る)。カメラが少し回り前へ出る
	float m_cutFovPunch  = 0.0f;			// 当たった瞬間に画角が狭まる量(割合)。すぐ戻る
	float m_cutSlowmo    = 0.0f;			// スローモーションの残り(実時間の秒)
	float m_cutSlowmoScale = 1.0f;			// その間の時間の倍率
	// 両断の札(1太刀 =「一刀両断」の筆文字 / それ以上 =「N太刀で両断」)
	float m_cutBannerAt  = -1.0f;			// 出た時刻(-1 = 無し)
	bool  m_cutBannerBrush = false;			// 筆文字の画像か(else 文字)
	float m_cutBannerSlam  = 1.0f;			// 叩き付ける前の大きさ(倍)
	float m_cutBannerShake = 0.0f;			// 着地した時の揺れ(0 = 叩き付けない)
	bool  m_cutBannerLanded = false;		// 着地の揺れ・音を出したか
	// モデル(ChatGPT 製 2026-10-21。無ければ箱)
	std::vector<MeshSlicer::Mesh> m_cutModelParts;	// CUT_PARTS と同じ順の網格(空 = 箱のまま)
	bool  m_cutModelsLoaded = false;
	int   m_cutModelFound   = 0;				// モデルから取れた部品の数
	std::string m_cutModelError, m_hiltModelError;	// 読めなかった理由(assimp のエラー。F1 に表示)
	MeshSlicer::Mesh m_cutArmorMesh;				// 鎧の藁人形の胸当て(藁人形に合わせて Blender で着せた模型。空 = 箱の代わり)
	std::string m_cutArmorError;					// 胸当てが読めなかった理由
	void  LoadCutModels();
	void  BuildHilt();
	float TestCutTimeScale() const;			// 試し切りの時間の倍率(スローモーション中 < 1)
	void  DrawSeverBanner();				// 両断の札(HUD の上。終幕の黒帯の間も)
	bool  SwordInHand() const;				// 柄を付けた剣を手に持っているか(歩いている時も工位でも)
	bool  SwordAtStation() const;			// 藁人形の前で構えられる状態か(工位に立っている)
	// 剣を持って歩いている = 運ぶ鉄と同じく「深度範囲を詰めて最後に描く」(DrawViewmodel)= 壁や道具にめり込んで見えない(2026-12-18 F5)。
	//   藁人形の前では普通に描く(刃が藁人形に入って斬れる所が見える様に)
	bool  SwordAsViewmodel() const { return SwordInHand() && !SwordAtStation() && !SequencePlaying(); }
	void  DrawSwordHilt();					// 剣の柄(刃の行列に合わせる。DrawTestCut / 歩く時は DrawViewmodel)
	DirectX::XMMATRIX SwordRotation() const;	// 手に持った剣の回転(WeaponRot が使う)
	DirectX::XMFLOAT3 SwordCenter();			// 手に持った剣の箱の中心(WorkAnchor が使う)
	int   SwordTipSign();					// 切っ先の側(m_swordTipSign を必要なら調べる)
	SwordPose LowGuardPose();				// 下段: 歩いている時/構えていない時(剣を低く前へ)
	SwordPose WindPose();					// 振りかぶり(Zornhut): 円弧の m_windDeg の向き + 手は右肩の前(m_windHand)
	SwordPose SwingPose(float theta, DirectX::XMFLOAT2 dir);	// 振りの円弧上の姿勢。theta = 刃の角度(rad): 負 = 振りかぶり(Zornhut) / 0 = 正面(当たる所) / 正 = 振り抜き
	static SwordPose LerpPose(const SwordPose& a, const SwordPose& b, float t);	// 2つの姿勢の間(位置は線形・向きは nlerp)
	void  BeginSlashPhase(SlashPhase p);	// 段階を切り替える(今の姿勢を始点として記録)
	void  PlanStrike();						// 離した瞬間: 準心の所を、振りの向きを含む平面で斬る計画を立てる(m_plan)
	void  ApplyStrike();					// 刃が届いた瞬間: 計画どおりに斬る(斬れる / 中で止まる)と手応え
	float ThetaAtOffset(float offset, float depth);	// 刃が視線から振りの向きへ offset(m)、目から depth(m)の所に来る振りの角度
	void ResetTestCut();					// 藁人形と試し切りの記録を最初へ(ResetRunState と F4 から)
	void ResetCutSwing();					// 振りと余韻だけを「構える前」へ(藁人形はそのまま。自由な試し切りの再生の後)
	void UpdateTestCut(float tick);			// 落ちる断片の物理(どの状態でも)
	void UpdateTestCutStation(float tick, bool inputOn);	// 剣の構え・集中・斬撃(入力・アニメ・当たり)。UpdatePlay と走動中から
	void UpdateTestCutLook();				// 工位での見回し(マウス/右スティック)
	void ApplyTestCutCamera();				// 工位のカメラ: 立つ位置から藁人形を見る + 見回し + 呼吸の揺れ + 衝撃
	void DrawTestCut();
	void PlaceCutTargetInFront();			// F4「目の前に置く」: 藁人形を玩家の正面へ移し、こちらを向かせる
};

#endif // __SCENE_FORGE_H__
