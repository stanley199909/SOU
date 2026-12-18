// Part of SceneForge, split out of the original single SceneForge.cpp.
// This file carries a UTF-8 BOM so the Japanese comments moved from the
// original source keep compiling correctly under MSVC (no C2601/C1075).
// All SceneForge members share the class declaration in SceneForge.h and the
// file-local helpers declared in SceneForge_Internal.h.
#include "CottageRender.h"
#include "LitRender.h"
#include "ReflectionProbe.h"
#include "VolumetricLight.h"
#include "AutoExposure.h"
#include "GpuProfiler.h"
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "DirectX.h"
#include "MeshBuffer.h"
#include "Shader.h"
#include "Texture.h"
#include "TextureCache.h"
#include "CameraBase.h"
#include "LightBase.h"
#include "Model.h"
#include "Geometory.h"
#include "Input.h"
#include "InputActions.h"	// 裏返しの「押している」表示(Action::Flip)
#include "InputPrompts.h"	// 今の機器(結算の剣を回す案内の文)
#include "DebugUI.h"
#include "Lerp.h"
#include "Defines.h"
#include "Audio.h"
#include "PostProcess.h"
#include "AimSystem.h"
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <climits>	// INT_MAX (文字送りの「全部」)
#include "assimp/Importer.hpp"
#include "assimp/scene.h"
#include "assimp/postprocess.h"

using namespace DirectX;

//====================================================================
//  UI (HUD)
//====================================================================

// ゲームの HUD を描く層 = ImGui の背景層(3D の上・全ての ImGui 窓と前景層の下)。
//   2026-10-29 プレイテスト: HUD を前景層に描いていたので、F4/F5 の窓(と F2/F3)が工程リストや温度ゲージの下に隠れた。
//   HUD を一段下げ、調試パネルが常に一番上に来る様にした。同じ層の中の重なりは呼ぶ順(下地を先に呼ぶ)。
ImDrawList* HudDrawList() { return ImGui::GetBackgroundDrawList(); }

// 画面中央にウィンドウ枠なしのメッセージを出す小道具。
//   font=nullptr なら既定フォント(メイリオ)。scale は各フォントの実寸への倍率。
//   読みやすさのため暗い影を1枚下に敷く(3D背景の上でも文字が沈まない)。
//   shadow=false: 紙の上にインクで書く文字用(黒い影は紙の上では文字を濁らせる)。
static void CenterText(const char* text, float yRatio, float scale = 1.0f,
                       ImU32 col = IM_COL32(255, 255, 255, 255), ImFont* font = nullptr, bool shadow = true)
{
	ImDrawList* dl = HudDrawList();
	ImVec2 disp = ImGui::GetIO().DisplaySize;	// 実際の画面サイズ(解像度非依存)
	ImFont* f = font ? font : ImGui::GetFont();
	float px = f->FontSize * scale;
	if (f == DebugUI::FontJP()) f = DebugUI::FontJPFor(px);	// 日本語は描く大きさに一番近い実寸で焼いた物へ(縮小ぼけ防止)
	ImVec2 sz = f->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
	float x = (disp.x - sz.x) * 0.5f;
	float y =  disp.y * yRatio - sz.y * 0.5f;
	ImU32 shadowCol = IM_COL32(0, 0, 0, (int)(((col >> IM_COL32_A_SHIFT) & 0xFF) * 0.6f));
	if (shadow) dl->AddText(f, px, ImVec2(x + 2.0f, y + 2.0f), shadowCol, text);	// 影
	dl->AddText(f, px, ImVec2(x, y), col, text);									// 本体
}

//--- 「PRESS [ボタンの絵] TO START」の様に、文の途中に今の機器のボタンの絵を挟んで中央に出す(CenterText と同じ見た目)。
//    絵は InputPrompts が選ぶ = キーボードなら Enter/Space、手柄なら A。文字だけの「SPACE」は手柄の人に嘘になる。
static void CenterTextWithIcons(const char* before, InputGlyph glyph, const char* after, float yRatio, float scale,
                                ImU32 col, ImFont* font)
{
	const float ICON_SCALE = 1.35f;		// 絵の大きさ(文字の高さに対する比)。ボタンの絵は余白があるので文字より少し大きく
	const float ICON_GAP   = 0.15f;		// 絵と絵の間(絵の大きさに対する比)
	const float SHADOW_PX  = 2.0f;
	const int   MAX_ICONS  = 4;		// 1つのボタンの絵の最大枚数(キーボードの決定 = Enter + Space の2枚)
	ImDrawList* dl = HudDrawList();
	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImFont* f = font ? font : ImGui::GetFont();
	const float px = f->FontSize * scale;
	const char* icons[MAX_ICONS] = {};
	const int   n = InputPrompts::Icons(glyph, icons, MAX_ICONS);
	const ImVec2 sb = f->CalcTextSizeA(px, FLT_MAX, 0.0f, before);
	const ImVec2 sa = f->CalcTextSizeA(px, FLT_MAX, 0.0f, after);
	const float icon = sb.y * ICON_SCALE, gap = icon * ICON_GAP;
	const float total = sb.x + n * icon + (n > 0 ? (n - 1) * gap : 0.0f) + sa.x;
	float x = (disp.x - total) * 0.5f;
	const float cy = disp.y * yRatio;
	const int   a  = (int)((col >> IM_COL32_A_SHIFT) & 0xFF);
	DrawSubtitleBox(dl, x, cy - icon * 0.5f, x + total, cy + icon * 0.5f, sb.y, a / 255.0f);	// 3D のタイトル画面の上でも読める様に
	const ImU32 shadowCol = IM_COL32(0, 0, 0, (int)(a * 0.6f));
	auto text = [&](const char* t, const ImVec2& sz)
	{
		const ImVec2 p(x, cy - sz.y * 0.5f);
		dl->AddText(f, px, ImVec2(p.x + SHADOW_PX, p.y + SHADOW_PX), shadowCol, t);
		dl->AddText(f, px, p, col, t);
		x += sz.x;
	};
	text(before, sb);
	for (int i = 0; i < n; ++i)
	{
		if (i > 0) x += gap;
		std::shared_ptr<Texture> tex = TextureCache::Get((std::string(icons[i]) + ".png").c_str());
		if (tex && tex->GetResource())
		{
			ImTextureID id = (ImTextureID)tex->GetResource();
			const ImVec2 p0(x, cy - icon * 0.5f), p1(x + icon, cy + icon * 0.5f);
			dl->AddImage(id, ImVec2(p0.x + SHADOW_PX, p0.y + SHADOW_PX), ImVec2(p1.x + SHADOW_PX, p1.y + SHADOW_PX), ImVec2(0, 0), ImVec2(1, 1), shadowCol);
			dl->AddImage(id, p0, p1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, a));
		}
		x += icon;
	}
	text(after, sa);
}

//--- このフレームにマウスが動いたか(メニューのホバーで選び直してよいか)。
static bool MouseMovedThisFrame()
{
	const ImVec2 d = ImGui::GetIO().MouseDelta;
	return d.x != 0.0f || d.y != 0.0f;
}

//--- 2色を t(0..1) で線形補間(ImU32 の RGBA 各成分ごと)。
static ImU32 LerpColor(ImU32 a, ImU32 b, float t)
{
	ImVec4 ca = ImGui::ColorConvertU32ToFloat4(a), cb = ImGui::ColorConvertU32ToFloat4(b);
	return ImGui::ColorConvertFloat4ToU32(ImVec4(Lerp::Linear(ca.x, cb.x, t), Lerp::Linear(ca.y, cb.y, t),
	                                             Lerp::Linear(ca.z, cb.z, t), Lerp::Linear(ca.w, cb.w, t)));
}

//--- ナインスライス(9-slice scaling)で画像を矩形に貼る。
//    画像を縦横3x3に切り、四隅は「同じ倍率」のまま、辺は片方向だけ、中央は両方向に伸ばす。
//    → 飾り枠の四隅の模様が、縦長/横長どちらのパネルでも歪まない(UI の定番手法)。
//    さらに上辺/下辺の真ん中に飾りがある画像向けに、辺の中央 srcCenter(px) だけは伸ばさず隅と同じ倍率で描き、
//    その左右の線だけを伸ばす(=上辺中央の飾りも潰れない。0 なら普通の9分割)。
//    srcBorder = 元画像で「隅」とみなす大きさ(px) / scale = 隅を画面に描く倍率。
static void DrawNineSlice(ImDrawList* dl, Texture* tex, ImVec2 a, ImVec2 b, float srcBorder, float scale,
                          ImU32 tint, float srcCenter = 0.0f)
{
	if (!tex || !tex->GetResource()) return;
	const float tw = (float)tex->GetWidth(), th = (float)tex->GetHeight();
	const float d  = srcBorder * scale;					// 画面上の隅の大きさ
	const float xs[4] = { a.x, a.x + d, b.x - d, b.x };	// 画面の切れ目
	const float ys[4] = { a.y, a.y + d, b.y - d, b.y };
	const float us[4] = { 0.0f, srcBorder / tw, 1.0f - srcBorder / tw, 1.0f };	// 画像(UV)の切れ目
	const float vs[4] = { 0.0f, srcBorder / th, 1.0f - srcBorder / th, 1.0f };
	ImTextureID id = (ImTextureID)tex->GetResource();
	for (int j = 0; j < 3; ++j)
		for (int i = 0; i < 3; ++i)
		{
			const bool edgeMid = (i == 1 && j != 1);	// 上辺/下辺の真ん中
			const float cw = srcCenter * scale;			// 画面上の「伸ばさない中央」の幅
			if (!edgeMid || srcCenter <= 0.0f || cw >= xs[2] - xs[1])
			{
				dl->AddImage(id, ImVec2(xs[i], ys[j]), ImVec2(xs[i + 1], ys[j + 1]),
				             ImVec2(us[i], vs[j]), ImVec2(us[i + 1], vs[j + 1]), tint);
				continue;
			}
			// 左の線(伸ばす) | 中央の飾り(そのままの倍率) | 右の線(伸ばす)
			const float mx = (xs[1] + xs[2]) * 0.5f, mu = 0.5f, cu = srcCenter / tw * 0.5f;
			const float px[4] = { xs[1], mx - cw * 0.5f, mx + cw * 0.5f, xs[2] };
			const float pu[4] = { us[1], mu - cu,        mu + cu,        us[2] };
			for (int k = 0; k < 3; ++k)
				dl->AddImage(id, ImVec2(px[k], ys[j]), ImVec2(px[k + 1], ys[j + 1]),
				             ImVec2(pu[k], vs[j]), ImVec2(pu[k + 1], vs[j + 1]), tint);
		}
}

//--- 羊皮紙のパネル(工程リストと一時停止メニューで共用)。parchment_frame.jpg(ChatGPT 生成版)の寸法は「画像に対する比」で持つ
//    =保存解像度が変わっても合う。cornerPx = 画面上の隅の大きさ(px)。
static const float PARCHMENT_CORNER_SRC_RATIO = 0.27f;	// 四隅の飾りが収まる大きさ(画像の高さ比)
static const float PARCHMENT_CENTER_SRC_RATIO = 0.17f;	// 上辺中央の飾りの幅(画像の幅比)。ここは伸ばさない
static const ImU32 PARCHMENT_TINT             = IM_COL32(255, 255, 255, 235);	// 背景がほんの少し透ける
static void DrawParchment(ImDrawList* dl, Texture* frame, ImVec2 a, ImVec2 b, float cornerPx)
{
	if (!frame) return;
	const float srcCorner = frame->GetHeight() * PARCHMENT_CORNER_SRC_RATIO;
	const float srcCenter = frame->GetWidth()  * PARCHMENT_CENTER_SRC_RATIO;
	DrawNineSlice(dl, frame, a, b, srcCorner, cornerPx / srcCorner, PARCHMENT_TINT, srcCenter);
}

//--- 横長の紙片を 3スライス(three-slice)で貼る: 左右の端(焦げた縁)は縦横比を保ったまま、真ん中だけを横に伸ばす。
//    = 文の長さが変わっても端の飾りが歪まない(温度ゲージの鋲と同じ手法)。端の幅は「画像の高さに対する比」で持つ。
static const float STRIP_END_SRC_RATIO = 0.6f;	// 端(伸ばさない部分)の幅 = 画像の高さ × これ
static void DrawPaperStrip(ImDrawList* dl, Texture* tex, ImVec2 a, ImVec2 b, int alpha)
{
	if (!tex || !tex->GetResource()) return;
	const float tw = (float)tex->GetWidth(), th = (float)tex->GetHeight();
	const float srcEnd = th * STRIP_END_SRC_RATIO;
	const float end    = fminf(srcEnd * (b.y - a.y) / th, (b.x - a.x) * 0.5f);	// 画面上の端の幅(縦の倍率と同じ倍率=歪まない)
	const float xs[4] = { a.x, a.x + end, b.x - end, b.x };
	const float us[4] = { 0.0f, srcEnd / tw, 1.0f - srcEnd / tw, 1.0f };
	ImTextureID id = (ImTextureID)tex->GetResource();
	for (int i = 0; i < 3; ++i)
		dl->AddImage(id, ImVec2(xs[i], a.y), ImVec2(xs[i + 1], b.y), ImVec2(us[i], 0.0f), ImVec2(us[i + 1], 1.0f), IM_COL32(255, 255, 255, alpha));
}

//--- 紙片の上に墨で1行書く(画面中央揃え)。紙の大きさは文の大きさから決める = 文が長くても短くても余白が同じ。
//    明るい炉の前でも、暗い紙の上の白い字でなく「明るい紙の上の濃い墨」で読ませる(工程リスト・一時停止メニューと同じ見た目)。
//    紙の画像が無ければ、前と同じ暗い帯 + 明るい字で代わりに描く(読めなくはならない)。
static const float STRIP_H_PER_TEXT = 2.1f;	// 紙の高さ = 文字の高さ × これ(破れた縁の分、上下に余裕が要る)
static const float STRIP_PAD_PER_H  = 0.85f;	// 文の左右の余白 = 紙の高さ × これ(端の焦げた縁に字が掛からない様に)
static const ImU32 STRIP_INK        = IM_COL32(60, 38, 22, 255);	// 墨(工程リストの見出しと同じ)
static float StripHeightPx(float textPx) { return textPx * STRIP_H_PER_TEXT; }
//--- 紙片の中心を画面の任意の点に置く版(工程の札が工程リストへ飛ぶ時にも使う)。下の DrawTextOnStrip はこれの「画面の横中央」版。
static void DrawTextOnStripAt(Texture* strip, const char* text, ImVec2 center, float textPx, ImFont* font, float alpha01)
{
	if (!text || !text[0]) return;
	ImDrawList* dl = HudDrawList();
	ImFont* f = (font == DebugUI::FontJP()) ? DebugUI::FontJPFor(textPx) : (font ? font : ImGui::GetFont());
	const ImVec2 ts = f->CalcTextSizeA(textPx, FLT_MAX, 0.0f, text);
	const float h = StripHeightPx(textPx), w = ts.x + h * STRIP_PAD_PER_H * 2.0f;
	const ImVec2 a(center.x - w * 0.5f, center.y - h * 0.5f), b(a.x + w, a.y + h);
	const int alpha = (int)(255 * alpha01);
	const ImVec2 tp(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f);
	if (strip && strip->GetResource())
	{
		DrawPaperStrip(dl, strip, a, b, alpha);
		dl->AddText(f, textPx, tp, (STRIP_INK & ~IM_COL32_A_MASK) | ((ImU32)alpha << IM_COL32_A_SHIFT), text);
	}
	else
	{
		const int BAND_ALPHA = 150;
		dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, (int)(BAND_ALPHA * alpha01)), h * 0.5f);
		dl->AddText(f, textPx, tp, IM_COL32(255, 236, 196, alpha), text);
	}
}

static void DrawTextOnStrip(Texture* strip, const char* text, float cyRatio, float textPx, ImFont* font, float alpha01)
{
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	DrawTextOnStripAt(strip, text, ImVec2(disp.x * 0.5f, disp.y * cyRatio), textPx, font, alpha01);
}

//--- 選択パネルの寸法(画面高さ比)。パネルの高さを外から計算できる様にファイルの先頭側で持つ(下に説明の紙片を置く時の配置)
static const float CHOICE_CORNER_RATIO = 0.085f;	// 隅の大きさ=工程リストと同じ
static const float CHOICE_ROW_RATIO    = 0.075f;	// 項目の間隔
static const float CHOICE_HEAD_GAP     = 1.3f;		// 見出しから1項目目まで(行単位)
static const float CHOICE_INSET_TOP    = 0.95f, CHOICE_INSET_BOTTOM = 0.75f;	// 枠の飾りの内側(隅の大きさ比)=工程リストと同じ
static float ChoicePanelHeightRatio(int n)
{
	return CHOICE_CORNER_RATIO * (CHOICE_INSET_TOP + CHOICE_INSET_BOTTOM) + CHOICE_ROW_RATIO * (CHOICE_HEAD_GAP + n);
}

//--- タイトルの選択パネル + その下の説明の紙片(2026-10-14: 説明が羊皮紙に隠れて読めなかった → 紙片に分けて、必ずパネルの下に置く)。
//    紙片の位置(DESC_Y)は固定し、パネルは「紙片の上に収まる」高さまで上げる(項目が多くても重ならない)。
static const float TITLE_DESC_Y       = 0.90f;	// 説明の紙片の中心(画面高さ比)
static const float TITLE_DESC_SCALE   = 0.8f;	// 説明の文字(游明朝の焼き寸に対する倍率)
static const float TITLE_DESC_GAP     = 0.015f;	// パネルと紙片の間(画面高さ比)
static float TitlePanelCenterY(int n, float preferredCenterY)
{
	const float dispH  = ImGui::GetIO().DisplaySize.y;
	const float descPx = DebugUI::FontJP()->FontSize * TITLE_DESC_SCALE;
	const float stripTop = TITLE_DESC_Y - StripHeightPx(descPx) * 0.5f / dispH;
	const float fitCenter = stripTop - TITLE_DESC_GAP - ChoicePanelHeightRatio(n) * 0.5f;
	return fminf(preferredCenterY, fitCenter);	// 元の位置で収まるなら動かさない
}

//--- 主人公の独白 = 字幕(サブタイトル)の見た目: 箱は描かず、文字の後ろに「縁の無い柔らかい暗がり」を敷く + 細い縁取り(アウトライン)の字。
//    紙片(DrawTextOnStrip)=「ゲームが今やる事を教える」/ 字幕 =「主人公が喋っている」。見た目を分けて、誰の言葉かを一目で分からせる。
//    暗がりの上なので、色分け(冷たい=青 / 熱すぎ=赤 / 済んだ所=黄)が炉や石壁の前でも沈まない(2026-10-14 試遊: 青い字が読めなかった)。
//    2026-12-09: 角丸の箱 → スクリム(scrim: 文字の読みやすさのために敷く、縁がぼけた暗い層。映画の字幕・RDR2 等と同じ考え)。
//      箱は縁があるので、2つ近づくと「箱が重なって」汚く見えた。縁の無い暗がりは重なっても溶け合うだけ。
static const float SUBTITLE_OUTLINE_PX     = 1.5f;		// 字の縁取りの太さ(px)
static const int   SUBTITLE_OUTLINE_ALPHA  = 200;		// 縁取りの濃さ
static const char* const SCRIM_IMAGE       = "Assets/UI/subtitle_scrim.png";	// 白 + アルファ: 左右の端 SCRIM_SRC_END と上下がなだらかに透明へ(Tools で生成)
static const float SCRIM_SRC_END           = 0.25f;	// 画像の左右それぞれ、この幅(画像幅比)が透明へ消えていく部分。真ん中は一様
static const float SCRIM_PAD_X_PER_TEXT    = 2.6f;	// 文字の左右に足す幅(= 消えていく部分の画面上の幅)= 文字の高さ × これ
static const float SCRIM_PAD_Y_PER_TEXT    = 0.9f;	// 文字の上下に足す高さ = 文字の高さ × これ
static const int   SCRIM_ALPHA             = 175;		// 一番濃い所(真ん中)の濃さ(0..255)
static const float FALLBACK_PAD_PER_TEXT   = 0.6f;	// 画像が無い時の代わり: 角丸の箱の余白
//--- 字幕の暗がり: 中身の矩形(x0,y0)-(x1,y1)の後ろに。左右は3スライス(端の消えていく部分は文の長さに関係なく同じ幅)
void DrawSubtitleBox(ImDrawList* dl, float x0, float y0, float x1, float y1, float textPx, float alpha01)
{
	const float px = textPx * SCRIM_PAD_X_PER_TEXT, py = textPx * SCRIM_PAD_Y_PER_TEXT;
	const ImU32 col = IM_COL32(0, 0, 0, (int)(SCRIM_ALPHA * alpha01));
	std::shared_ptr<Texture> tex = TextureCache::Get(SCRIM_IMAGE);
	if (!tex || !tex->GetResource())
	{
		const float p = textPx * FALLBACK_PAD_PER_TEXT;
		dl->AddRectFilled(ImVec2(x0 - p, y0 - p * 0.5f), ImVec2(x1 + p, y1 + p * 0.5f), col, p * 0.5f);
		return;
	}
	ImTextureID id = (ImTextureID)tex->GetResource();
	const float ya = y0 - py, yb = y1 + py;
	const float xs[4] = { x0 - px, x0, x1, x1 + px };
	const float us[4] = { 0.0f, SCRIM_SRC_END, 1.0f - SCRIM_SRC_END, 1.0f };
	for (int i = 0; i < 3; ++i)
		dl->AddImage(id, ImVec2(xs[i], ya), ImVec2(xs[i + 1], yb), ImVec2(us[i], 0.0f), ImVec2(us[i + 1], 1.0f), col);
}

//--- メニューの矢印(2026-12-10: 自前の三角 → Kenney「UI Pack」CC0 の arrow_decorative)。
//    画像は右向き・明るい灰色(縁は白)なので、色(tint)を掛けると文字と同じインクの色になる。左向きは u を 1→0 にして左右反転。
//    center = 矢印の中心 / halfSize = 矢印の半分の大きさ(画像は正方形)。画像が無ければ前と同じ三角を描く。
static const char* const MENU_ARROW_IMAGE = "Assets/UI/Kenney_UIPack/arrow_decorative_e.png";
static const char* const SPEECH_BOX_IMAGE = "Assets/UI/Kenney_UIPack/input_square.png";	// 主人公の独白の白い対話框(Kenney UI Pack, CC0)
static void DrawMenuArrow(ImDrawList* dl, ImVec2 center, float halfSize, bool pointRight, ImU32 tint)
{
	std::shared_ptr<Texture> tex = TextureCache::Get(MENU_ARROW_IMAGE);
	if (!tex || !tex->GetResource())
	{
		const float s = pointRight ? 1.0f : -1.0f;
		dl->AddTriangleFilled(ImVec2(center.x + halfSize * s, center.y), ImVec2(center.x - halfSize * s, center.y - halfSize),
		                      ImVec2(center.x - halfSize * s, center.y + halfSize), tint);
		return;
	}
	const ImVec2 p0(center.x - halfSize, center.y - halfSize), p1(center.x + halfSize, center.y + halfSize);
	dl->AddImage((ImTextureID)tex->GetResource(), p0, p1,
	             ImVec2(pointRight ? 0.0f : 1.0f, 0.0f), ImVec2(pointRight ? 1.0f : 0.0f, 1.0f), tint);
}
//--- 同じ矢印を任意の向きへ回して描く(目印の ▼ / 画面端の矢印)。dir = 先端の向き(長さ1、画面座標 = y が下)。
//    画像の右向き(+u)を dir に、下向き(+v)を dir の直交方向に合わせた四角形へ貼る。画像が無ければ三角。
static void DrawMenuArrowDir(ImDrawList* dl, ImVec2 center, float halfSize, ImVec2 dir, ImU32 tint)
{
	const ImVec2 n(-dir.y, dir.x);	// 画像の下向き(+v)
	std::shared_ptr<Texture> tex = TextureCache::Get(MENU_ARROW_IMAGE);
	if (!tex || !tex->GetResource())
	{
		dl->AddTriangleFilled(ImVec2(center.x + dir.x * halfSize, center.y + dir.y * halfSize),
		                      ImVec2(center.x - dir.x * halfSize + n.x * halfSize, center.y - dir.y * halfSize + n.y * halfSize),
		                      ImVec2(center.x - dir.x * halfSize - n.x * halfSize, center.y - dir.y * halfSize - n.y * halfSize), tint);
		return;
	}
	auto corner = [&](float su, float sv) { return ImVec2(center.x + (dir.x * su + n.x * sv) * halfSize, center.y + (dir.y * su + n.y * sv) * halfSize); };
	dl->AddImageQuad((ImTextureID)tex->GetResource(), corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, 1),
	                 ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), tint);
}

//--- 縁取りの字: 同じ字を暗い色で 8 方向に少しずらして下に敷き、その上に本体(シェーダ無しの安価な縁取り)。縁取りの濃さは字の淡出に合わせる
void DrawOutlinedText(ImDrawList* dl, ImFont* f, float textPx, float x, float y, unsigned int col, const char* text)
{
	const float a01 = ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
	const ImU32 outline = IM_COL32(0, 0, 0, (int)(SUBTITLE_OUTLINE_ALPHA * a01));
	const float o = SUBTITLE_OUTLINE_PX;
	static const float DIRS[8][2] = { {-1,-1}, {0,-1}, {1,-1}, {-1,0}, {1,0}, {-1,1}, {0,1}, {1,1} };
	for (const auto& d : DIRS) dl->AddText(f, textPx, ImVec2(x + d[0] * o, y + d[1] * o), outline, text);
	dl->AddText(f, textPx, ImVec2(x, y), col, text);
}

//--- 文の中のキー名を絵で出す1行(2026-11-30。検索: "inline button prompts")。
//    {Use} 等の印をその場でボタンの絵に置き換え、文字と絵を左から並べる。印の無い文は普通の縁取り文字と同じ。
//    絵は文字より少し大きく、文字の行の中心に合わせる(字の高さだと小さくて読めない)。
namespace
{
	const float PROMPT_ICON_SCALE = 1.25f;	// 絵の大きさ = 文字の高さ × これ
	const float PROMPT_ICON_PAD   = 0.08f;	// 絵の左右の余白 = 文字の高さ × これ
	const float PROMPT_SHADOW_PX  = 2.0f;	// 絵の影のずれ(px)。下の列の操作説明と同じ

	bool HasPromptTokens(const char* text) { return text && strchr(text, '{'); }	// 印の無い文(動的な文字列も含む)は切り分けない
}

ImVec2 MeasurePromptLine(ImFont* f, float px, const char* text)
{
	const float lineH = f->CalcTextSizeA(px, FLT_MAX, 0.0f, "A").y;
	if (!HasPromptTokens(text)) return f->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
	float w = 0.0f;
	for (const InputPrompts::Piece& p : InputPrompts::Pieces(text))
		w += p.nIcons > 0 ? (px * PROMPT_ICON_SCALE * p.nIcons + px * PROMPT_ICON_PAD * 2.0f)
		                  : f->CalcTextSizeA(px, FLT_MAX, 0.0f, p.text.c_str()).x;
	return ImVec2(w, lineH);
}

//--- UTF-8 の文字数(続きのバイト 10xxxxxx を数えない)/ 先頭から n 文字分のバイト数
static int Utf8Count(const char* s)
{
	int n = 0;
	for (; *s; ++s) if ((*s & 0xC0) != 0x80) ++n;
	return n;
}
static size_t Utf8PrefixBytes(const char* s, int n)
{
	size_t i = 0;
	for (; s[i]; ++i)
		if ((s[i] & 0xC0) != 0x80 && n-- <= 0) break;
	return i;
}

//--- 文字送り(タイプライター演出)用: 行の「文字数」= 文字1つ = 1、ボタンの絵のまとまり1つ = 1
int PromptLineChars(const char* text)
{
	if (!text) return 0;
	if (!HasPromptTokens(text)) return Utf8Count(text);
	int n = 0;
	for (const InputPrompts::Piece& p : InputPrompts::Pieces(text))
		n += (p.nIcons > 0) ? 1 : Utf8Count(p.text.c_str());
	return n;
}


//--- 縁取り付き(暗い画面の上) / 素の字(白い対話框の上 = 暗い縁は滲んで見える)
static void DrawPlainOrOutlined(ImDrawList* dl, ImFont* f, float px, float x, float y, unsigned int col, const char* text, bool outline)
{
	if (outline) DrawOutlinedText(dl, f, px, x, y, col, text);
	else         dl->AddText(f, px, ImVec2(x, y), col, text);
}
//--- maxChars >= 0 なら先頭から maxChars 文字だけ描く(文字送り)。位置は全文を描く時と同じ = 字が出ても行が動かない
void DrawPromptLine(ImDrawList* dl, ImFont* f, float px, float x, float y, unsigned int col, const char* text, int maxChars, bool outline)
{
	if (maxChars < 0) maxChars = INT_MAX;
	if (!HasPromptTokens(text))
	{
		const std::string part(text, Utf8PrefixBytes(text, maxChars));
		DrawPlainOrOutlined(dl, f, px, x, y, col, part.c_str(), outline);
		return;
	}
	const float lineH = f->CalcTextSizeA(px, FLT_MAX, 0.0f, "A").y;
	const float icon  = px * PROMPT_ICON_SCALE;
	const int   a     = (int)((col >> IM_COL32_A_SHIFT) & 0xFF);
	const float cy    = y + lineH * 0.5f;
	for (const InputPrompts::Piece& p : InputPrompts::Pieces(text))
	{
		if (maxChars <= 0) return;
		if (p.nIcons == 0)
		{
			const int n = Utf8Count(p.text.c_str());
			const std::string part(p.text.c_str(), Utf8PrefixBytes(p.text.c_str(), maxChars));
			DrawPlainOrOutlined(dl, f, px, x, y, col, part.c_str(), outline);
			x += f->CalcTextSizeA(px, FLT_MAX, 0.0f, p.text.c_str()).x;
			maxChars -= n;
			continue;
		}
		--maxChars;
		x += px * PROMPT_ICON_PAD;
		for (int k = 0; k < p.nIcons; ++k)
		{
			std::shared_ptr<Texture> tex = TextureCache::Get((std::string(p.icons[k]) + ".png").c_str());
			if (tex && tex->GetResource())
			{
				ImTextureID id = (ImTextureID)tex->GetResource();
				const ImVec2 p0(x, cy - icon * 0.5f), p1(x + icon, cy + icon * 0.5f);
				dl->AddImage(id, ImVec2(p0.x + PROMPT_SHADOW_PX, p0.y + PROMPT_SHADOW_PX), ImVec2(p1.x + PROMPT_SHADOW_PX, p1.y + PROMPT_SHADOW_PX),
				             ImVec2(0, 0), ImVec2(1, 1), IM_COL32(0, 0, 0, (int)(a * 0.7f)));	// 影(明るい背景でも沈まない)
				dl->AddImage(id, p0, p1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, a));
			}
			x += icon;
		}
		x += px * PROMPT_ICON_PAD;
	}
}

//--- 1行の字幕を画面中央に(主人公の独白・翻面の状況説明・過熱の警告・一言の目標)。{Use} 等の印はボタンの絵になる
static void DrawSubtitle(const char* text, float cyRatio, float textPx, ImFont* font, ImU32 col, int maxChars = -1)	// maxChars: 文字送り(暗がりは全文の大きさで先に出る)
{
	if (!text || !text[0]) return;
	ImDrawList* dl = HudDrawList();
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImFont* f = (font == DebugUI::FontJP()) ? DebugUI::FontJPFor(textPx) : (font ? font : ImGui::GetFont());
	const ImVec2 ts = MeasurePromptLine(f, textPx, text);
	const float a01 = ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;	// 字の淡出に箱も合わせる
	const ImVec2 tp((disp.x - ts.x) * 0.5f, disp.y * cyRatio - ts.y * 0.5f);
	DrawSubtitleBox(dl, tp.x, tp.y, tp.x + ts.x, tp.y + ts.y, textPx, a01);
	DrawPromptLine(dl, f, textPx, tp.x, tp.y, col, text, maxChars);
}

//--- 操作説明を1行に並べる: [アイコン…] 一言 　[アイコン…] 一言 …(画面中央揃え)。
//    アイコンは Kenney Input Prompts(CC0)の白い画像。TextureCache で一度だけ読み、以後は使い回す。
//    明るい炉の前でも沈まない様に、黒く染めた同じ画像を少しずらして下に敷く(影)。
void SceneForge::DrawKeyHints(const KeyHint* hints, int count, float yRatio, float alpha, bool alignRight)
{
	const float RIGHT_MARGIN_RATIO = 0.03f;	// 右揃えの時の画面右端からの余白(画面幅比)
	// 64px 版(Default)。画面上は約45px(1080p)=ほぼ等倍。128px 版だと約2.8倍の縮小になり、ミップマップの平均でぼやけた。
	// 絵は今の機器(キーボード・マウス / 手柄)に合わせて InputPrompts が選ぶ(パスも InputPrompts が持つ)。
	const float ICON_RATIO      = 0.032f;	// アイコンの大きさ(画面高さ比)。2026-11 審査会: いつも出すが小さく(モンハン式。旧 0.042)
	const float ICON_GAP_RATIO  = 0.002f;	// 1つの説明の中のアイコン同士の間
	const float LABEL_GAP_RATIO = 0.004f;	// アイコンと一言の間
	const float HINT_GAP_RATIO  = 0.024f;	// 説明と説明の間
	const float TEXT_RATIO      = 0.019f;	// 一言の文字の高さ(旧 0.024)
	const float SHADOW_PX       = 2.0f;		// 影のずれ(px)
	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = HudDrawList();
	const float icon = disp.y * ICON_RATIO, px = disp.y * TEXT_RATIO;
	ImFont* jp = DebugUI::FontJPFor(px);	// 描く大きさに一番近い実寸のフォント
	const int   a = (int)(255 * alpha);

	// 0) 各説明のアイコンを今の機器で引く(WASD=4枚 / 左スティック=1枚 の様に、機器で枚数が変わる)
	const int MAX_HINTS = 8;
	const char* icons[MAX_HINTS][KeyHint::MAX_ICONS] = {};
	int nIcons[MAX_HINTS] = {};
	if (count > MAX_HINTS) count = MAX_HINTS;
	// 説明が空の項目は、次の項目と一組で一つの説明を共有する(例: LB と RB で「左右に寄る」)。2026-11-30: 空のまま描くと LB だけ浮いて見えた
	auto JoinsNext = [&](int h) { return hints[h].label[0] == '\0' && h + 1 < count; };
	for (int h = 0; h < count; ++h)
		nIcons[h] = InputPrompts::Icons(hints[h].glyph, icons[h], KeyHint::MAX_ICONS);

	// 1) 全体の幅を測って中央揃えの開始位置を決める
	float total = 0.0f;
	for (int h = 0; h < count; ++h)
	{
		const int ni = nIcons[h];
		total += icon * ni + disp.y * ICON_GAP_RATIO * (ni - 1) + disp.y * LABEL_GAP_RATIO;
		if (JoinsNext(h)) { total += disp.y * ICON_GAP_RATIO - disp.y * LABEL_GAP_RATIO; continue; }	// 説明の無いアイコン = 次の説明と一組(LB/RB 左右に寄る)
		total += jp->CalcTextSizeA(px, FLT_MAX, 0.0f, hints[h].label).x;
		if (h + 1 < count) total += disp.y * HINT_GAP_RATIO;
	}
	float x = alignRight ? disp.x * (1.0f - RIGHT_MARGIN_RATIO) - total : (disp.x - total) * 0.5f;
	const float cy = disp.y * yRatio;
	DrawSubtitleBox(dl, x, cy - icon * 0.5f, x + total, cy + icon * 0.5f, px, alpha);	// 行全体の下に字幕の箱(3D の上でも読める)

	// 2) 描く
	for (int h = 0; h < count; ++h)
	{
		for (int k = 0; k < nIcons[h]; ++k)
		{
			if (k > 0) x += disp.y * ICON_GAP_RATIO;
			std::shared_ptr<Texture> tex = TextureCache::Get((std::string(icons[h][k]) + ".png").c_str());
			if (tex && tex->GetResource())
			{
				ImTextureID id = (ImTextureID)tex->GetResource();
				ImVec2 p0(x, cy - icon * 0.5f), p1(x + icon, cy + icon * 0.5f);
				dl->AddImage(id, ImVec2(p0.x + SHADOW_PX, p0.y + SHADOW_PX), ImVec2(p1.x + SHADOW_PX, p1.y + SHADOW_PX),
				             ImVec2(0, 0), ImVec2(1, 1), IM_COL32(0, 0, 0, (int)(a * 0.7f)));	// 影
				dl->AddImage(id, p0, p1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, a));
			}
			x += icon;
		}
		if (JoinsNext(h)) { x += disp.y * ICON_GAP_RATIO; continue; }	// 次のアイコンのすぐ横へ(説明は次の物が二つ分を言う)
		x += disp.y * LABEL_GAP_RATIO;
		ImVec2 ts = jp->CalcTextSizeA(px, FLT_MAX, 0.0f, hints[h].label);
		ImVec2 tp(x, cy - ts.y * 0.5f);
		dl->AddText(jp, px, ImVec2(tp.x + SHADOW_PX, tp.y + SHADOW_PX), IM_COL32(0, 0, 0, (int)(a * 0.7f)), hints[h].label);
		dl->AddText(jp, px, tp, IM_COL32(245, 235, 215, a), hints[h].label);
		x += ts.x + disp.y * HINT_GAP_RATIO;
	}
}

//--- 羊皮紙パネルを画面中央に敷く(結果/失敗画面の下地)。yCenter/height は画面比。
void SceneForge::DrawParchmentPanel(float yCenter, float heightRatio)
{
	if (!m_uiParchment || !m_uiParchment->GetResource()) return;
	ImDrawList* dl = HudDrawList();	// 文字より奥に敷く(同じ層なので、文字より先に呼ぶ)
	ImVec2 disp = ImGui::GetIO().DisplaySize;
	float aspect = (float)m_uiParchment->GetWidth() / (float)m_uiParchment->GetHeight();
	float h = disp.y * heightRatio;
	float w = h * aspect;
	if (w > disp.x * 0.92f) { w = disp.x * 0.92f; h = w / aspect; }	// 横がはみ出す時は幅で制限
	float cx = disp.x * 0.5f, cy = disp.y * yCenter;
	ImVec2 a(cx - w * 0.5f, cy - h * 0.5f), b(cx + w * 0.5f, cy + h * 0.5f);
	dl->AddImage((ImTextureID)m_uiParchment->GetResource(), a, b);
}

//--- 温度(0..1)を鋼の色に変換する(暗赤→赤→橙→黄→白熱)。
//    勾配表は HeatSampleRGB(SceneForge.cpp)と共有(HUDは金属下限を掛けず生の色を見せる)。
static ImU32 HeatColor(float h, float alpha = 1.0f)
{
	float r, g, b; HeatSampleRGB(h, r, g, b);
	return IM_COL32((int)(r * 255), (int)(g * 255), (int)(b * 255), (int)(alpha * 255));
}

//--- 温度ゲージ(HUD)。
//    見た目は画像(ChatGPT 製, Assets/UI/Heat_Gauge/): 金属の外框 / 指針 / 適温・過熱の紋理 / 火花の記号。
//    「どこからどこまでが適温か」は画像に描かず、温度の定数(IDEAL_MIN 等)から程序で決めて紋理をその範囲だけ貼る
//    (UV で切り出す)。=温度を調整しても絵が合わなくならない。画像が無ければ従来の矩形の描画に戻る。
//    画像はどれも周りに大きな透明の余白があるので、中身の位置(px)を測って定数にした(元画像の寸法に対する比で使う)。
//--- 温度ゲージが今「どの温度の幅」を見せるか。温度が意味を持つ工程の時だけ true。
//    加熱の工程は「次の工程のための加熱」なので、次の工程(鍛造/焼入れ)の幅を見せる。
//    研ぎは温度と関係ない → 緑の帯を出さず、ゲージは薄くする(2026-10-15 試遊: 研ぎ中に濃く出ていて「温度を管理する工程」と誤解された)。
bool SceneForge::HeatGaugeZone(float& lo, float& hi, StepName* forStep) const
{
	if (!m_recipe || m_stepIdx < 0 || m_stepIdx >= (int)m_recipe->steps.size()) return false;
	StepName t = m_recipe->steps[m_stepIdx].type;
	if (t == StepName::Heat && m_stepIdx + 1 < (int)m_recipe->steps.size()) t = m_recipe->steps[m_stepIdx + 1].type;
	if (forStep) *forStep = t;
	switch (t)
	{
	case StepName::Forge:  lo = IDEAL_MIN;       hi = IDEAL_MAX;       return true;	// 叩ける温度
	case StepName::Quench: lo = QUENCH_MIN_TEMP; hi = QUENCH_MAX_TEMP; return true;	// 焼きが入る温度
	default:               return false;
	}
}

//--- 今いる所で、玩家が温度を見て判断するか(=ゲージを濃く出す)。
//    炉 = いつ出すか / 金床(鍛造の工程)= 叩けるか / 水槽(焼入れの工程)= 入れてよいか。
//    歩いている・移動の演出中・その工程と関係ない工位では使わない → 薄くする(2026-10-17 試遊: 使わない時に出ていると誤解を招く)。
//    消さないのは、歩いている間に鉄が冷めていくのが見える様に(次に炉へ戻るかの判断材料)。
bool SceneForge::HeatGaugeInUse() const
{
	StepName step;
	float lo, hi;
	if (m_walkMode || Transitioning() || !HeatGaugeZone(lo, hi, &step)) return false;
	switch (m_station)
	{
	case Station::Hearth: return true;
	case Station::Anvil:  return step == StepName::Forge;
	case Station::Trough: return step == StepName::Quench;
	default:              return false;
	}
}

//--- 色見本(焼き戻しの色の並び)。温度ゲージと同じ位置・大きさの帯に、TEMPER_COLOR_TABLE(刃の shader と同じ表)の色を左→右へ。
//    良い範囲(麦わら〜茶)を枠で囲む。指針は出さない: 今の色は刃を見て、この見本と見比べて判断する(現実の鍛冶の色見本と同じ使い方)。
void SceneForge::DrawTemperChart()
{
	const bool inUse = !m_walkMode && !Transitioning() && m_station == Station::Hearth;	// 炉で焼き戻している時は濃く
	m_gaugeAlpha = Lerp::Damp(m_gaugeAlpha, inUse ? 1.0f : GAUGE_IDLE_ALPHA, inUse ? GAUGE_FADE_IN_LAMBDA : GAUGE_FADE_OUT_LAMBDA, ImGui::GetIO().DeltaTime);
	const int   ga   = (int)(255 * m_gaugeAlpha);
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = HudDrawList();
	const float tw = disp.x * HEAT_TRACK_W_RATIO, th = disp.y * HEAT_TRACK_H_RATIO;	// 温度ゲージの槽と同じ大きさ・位置
	const float x0 = (disp.x - tw) * 0.5f, y0 = disp.y * HEAT_TRACK_Y_RATIO, y1 = y0 + th;
	auto X = [&](float t) { return x0 + tw * t; };
	auto Col = [&](int k) {
		return IM_COL32((int)(255 * TEMPER_COLOR_TABLE[k][1]), (int)(255 * TEMPER_COLOR_TABLE[k][2]), (int)(255 * TEMPER_COLOR_TABLE[k][3]), ga);
	};
	// 色の帯: 隣り合う2色の間を横のグラデーションで
	for (int k = 0; k < TEMPER_KEYS - 1; ++k)
		dl->AddRectFilledMultiColor(ImVec2(X(TEMPER_COLOR_TABLE[k][0]), y0), ImVec2(X(TEMPER_COLOR_TABLE[k + 1][0]), y1), Col(k), Col(k + 1), Col(k + 1), Col(k));
	const ImU32 INK = IM_COL32(240, 225, 200, ga);
	const float LINE_W = 2.0f, FRAME_PAD_RATIO = 0.3f;	// 枠の太さ(px) / 良い範囲の枠を帯からはみ出させる量(帯の高さ比)
	dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + tw, y1), INK, 0.0f, 0, LINE_W);
	const float pad = th * FRAME_PAD_RATIO;
	dl->AddRect(ImVec2(X(TEMPER_IDEAL_MIN), y0 - pad), ImVec2(X(TEMPER_IDEAL_MAX), y1 + pad), IM_COL32(150, 235, 150, ga), 0.0f, 0, LINE_W * 1.5f);	// 良い範囲(温度ゲージの緑と同じ色)

	// 文字: 左に「刃先の色」、帯の下に色の名前、良い範囲の下に「ここで取り出す」
	const float LABEL_RATIO = 0.024f, NAME_RATIO = 0.018f, LABEL_GAP = 0.6f, NAME_GAP = 0.4f;	// 文字の高さ(画面高さ比) / 間隔(文字の高さ比)
	const float lpx = disp.y * LABEL_RATIO, npx = disp.y * NAME_RATIO;
	ImFont* lf = DebugUI::FontJPFor(lpx);
	ImFont* nf = DebugUI::FontJPFor(npx);
	const char* label = (const char*)u8"刃先の色";
	const ImVec2 ls = lf->CalcTextSizeA(lpx, FLT_MAX, 0.0f, label);
	DrawOutlinedText(dl, lf, lpx, x0 - lpx * LABEL_GAP - ls.x, (y0 + y1) * 0.5f - ls.y * 0.5f, INK, label);
	struct Name { float t; const char* text; };
	static const Name NAMES[] = {	// 色の名前を置く位置(表の位置と同じ。紫と青の間は少し詰まるので青は淡い青の位置)
		{ 0.00f, (const char*)u8"銀" }, { 0.275f, (const char*)u8"麦わら" }, { 0.45f, (const char*)u8"茶" },
		{ 0.60f, (const char*)u8"紫" }, { 0.82f, (const char*)u8"青" },
	};
	for (const Name& nm : NAMES)
	{
		const ImVec2 ns = nf->CalcTextSizeA(npx, FLT_MAX, 0.0f, nm.text);
		const float nx = fminf(fmaxf(X(nm.t) - ns.x * 0.5f, x0), x0 + tw - ns.x);	// 帯の端からはみ出さない
		DrawOutlinedText(dl, nf, npx, nx, y1 + pad + npx * NAME_GAP, INK, nm.text);
	}
}

void SceneForge::DrawHeatGauge()
{
	float zoneLo = 0.0f, zoneHi = 0.0f;
	const bool hasZone = HeatGaugeZone(zoneLo, zoneHi);	// 温度が関係ない工程(研ぎ)は緑の帯なし。ゲージは他の「使わない所」と同じく薄く出す(HeatGaugeInUse)
	const bool gaugeInUse = HeatGaugeInUse();
	m_gaugeAlpha = Lerp::Damp(m_gaugeAlpha, gaugeInUse ? 1.0f : GAUGE_IDLE_ALPHA, gaugeInUse ? GAUGE_FADE_IN_LAMBDA : GAUGE_FADE_OUT_LAMBDA, ImGui::GetIO().DeltaTime);
	const int ga = (int)(255 * m_gaugeAlpha);	// ゲージ全体(画像・文字)に掛ける不透明度
	ImDrawList* dl = HudDrawList();

	ImVec2 disp = ImGui::GetIO().DisplaySize;
	const float x0 = disp.x * 0.25f;
	const float x1 = disp.x * 0.75f;
	const float y  = disp.y * 0.80f;
	const float hgt = 20.0f;
	auto lerpX = [&](float t) { return x0 + (x1 - x0) * t; };

	Texture* frame   = m_gaugeFrame.get();
	Texture* overlay = m_gaugeOverlay.get();
	Texture* marker  = m_gaugeMarker.get();
	if (frame && frame->GetResource() && overlay && overlay->GetResource() && marker && marker->GetResource())
	{
		// 3枚を重ねて描く(レイヤー。下から):
		//   ① 外框(heat_gauge_frame.png)      … 槽の暗い地を含めた全体
		//   ② 適温/過熱の紋理                 … 槽の範囲に、温度の定数で決めた区間だけ
		//   ③ 槽をくり抜いた外框(…_overlay.png) … 金の縁が②の端を覆う=槽の丸い両端にもぴったり収まる
		//   ③ はツールで作った: 槽の中心から各行を左右へ走査し、金の縁で止めた範囲を透明にした(行ごとの外れ値は中央値で除去)。
		// --- 外框の寸法(1586x992 で測定。①③は同じ寸法・同じ位置) ---
		const float F_W = 1586.0f, F_H = 992.0f;			// 測った時の画像の寸法(実際の寸法との比で換算する)
		const float F_LEFT = 27.0f,  F_RIGHT = 1558.0f;	// 不透明な部分の左右端
		const float F_TOP  = 435.0f, F_BOTTOM = 559.0f;	// 不透明な部分の上下端
		const float T_LEFT = 125.0f, T_RIGHT = 1458.0f;	// くり抜いた槽の左右端(=温度 0 と 1 の位置)
		const float T_TOP  = 462.0f, T_BOTTOM = 532.0f;	// 同 上下端
		const float CAP_L  = 190.0f, CAP_R = 1395.0f;	// 端の飾り(鋲+槽の丸い端)の内側の境=ここから内は直線なので横に伸ばしてよい
		// --- 画面での大きさ(画面比) ---
		const float TRACK_W_RATIO = HEAT_TRACK_W_RATIO;		// 槽の幅(画面幅比)。課の「ゲージを指す」と共有
		const float TRACK_H_RATIO = HEAT_TRACK_H_RATIO;		// 槽の高さ(画面高さ比)。外框の倍率はこれで決まる(縦横同倍率=鋲が歪まない)
		const float TRACK_Y_RATIO = HEAT_TRACK_Y_RATIO;		// 槽の上端(画面高さ比)
		const float MARKER_H_RATIO = 0.040f;	// 指針の高さ(画面高さ比)。heat_gauge_marker_ui.png はこの2倍(1080p)で縮小済み
		const float MARKER_DIP     = 0.35f;		// 指針の先を槽へ食い込ませる量(槽の高さに対する比)
		const ImU32 TINT = IM_COL32(255, 255, 255, ga);

		const float kx = frame->GetWidth() / F_W, ky = frame->GetHeight() / F_H;	// 書き出し解像度が変わった時の換算
		const float tw = disp.x * TRACK_W_RATIO, th = disp.y * TRACK_H_RATIO;
		const float tx0 = (disp.x - tw) * 0.5f, tx1 = tx0 + tw, ty0 = disp.y * TRACK_Y_RATIO, ty1 = ty0 + th;
		const float s = th / ((T_BOTTOM - T_TOP) * ky);	// 画像1px → 画面px(縦で決め、端の飾りにも同じ倍率)
		auto U = [&](float px) { return px * kx / frame->GetWidth(); };
		auto V = [&](float py) { return py * ky / frame->GetHeight(); };
		const float fy0 = ty0 - (T_TOP - F_TOP) * ky * s, fy1 = ty1 + (F_BOTTOM - T_BOTTOM) * ky * s;
		// 横は3分割(左の飾り / 伸ばす中央 / 右の飾り)。飾りは同倍率、中央だけ槽の幅に合わせて伸ばす
		const float lx0 = tx0 - (T_LEFT - F_LEFT) * kx * s, lx1 = tx0 + (CAP_L - T_LEFT) * kx * s;
		const float rx0 = tx1 - (T_RIGHT - CAP_R) * kx * s, rx1 = tx1 + (F_RIGHT - T_RIGHT) * kx * s;
		auto DrawFrame = [&](Texture* t)	// ① と ③ は同じ切り方で描く
		{
			ImTextureID id = (ImTextureID)t->GetResource();
			dl->AddImage(id, ImVec2(lx0, fy0), ImVec2(lx1, fy1), ImVec2(U(F_LEFT), V(F_TOP)), ImVec2(U(CAP_L),   V(F_BOTTOM)), TINT);
			dl->AddImage(id, ImVec2(lx1, fy0), ImVec2(rx0, fy1), ImVec2(U(CAP_L),  V(F_TOP)), ImVec2(U(CAP_R),   V(F_BOTTOM)), TINT);
			dl->AddImage(id, ImVec2(rx0, fy0), ImVec2(rx1, fy1), ImVec2(U(CAP_R),  V(F_TOP)), ImVec2(U(F_RIGHT), V(F_BOTTOM)), TINT);
		};

		DrawFrame(frame);	// ①

		// ② 温度の範囲: 紋理の「その範囲に当たる部分」だけを槽に貼る(UV の u = 温度)
		//    紋理は上下に透明の余白がある → 不透明な帯(v の範囲)だけ使う(2172x724 で測定)
		auto heatX = [&](float t) { return tx0 + tw * t; };
		const float ZONE_SRC_H = 724.0f;	// 紋理を測った時の画像の高さ(下の帯の位置はこれに対する px)
		auto DrawZone = [&](Texture* z, float from, float to, float vTop, float vBottom)
		{
			if (!z || !z->GetResource() || to <= from) return;
			dl->AddImage((ImTextureID)z->GetResource(), ImVec2(heatX(from), ty0), ImVec2(heatX(to), ty1),
			             ImVec2(from, vTop / ZONE_SRC_H), ImVec2(to, vBottom / ZONE_SRC_H), TINT);
		};
		const float IDEAL_V_TOP = 243.0f, IDEAL_V_BOTTOM = 481.0f;	// heat_zone_ideal.png の不透明な帯
		const float OVER_V_TOP  = 265.0f, OVER_V_BOTTOM  = 462.0f;	// heat_zone_over.png の不透明な帯
		if (hasZone) DrawZone(m_gaugeIdeal.get(), zoneLo, zoneHi, IDEAL_V_TOP, IDEAL_V_BOTTOM);	// 今の工程に合う温度の幅(鍛造 / 焼入れ)
		DrawZone(m_gaugeOver.get(),  OVERHEAT,  1.0f,      OVER_V_TOP,  OVER_V_BOTTOM);

		DrawFrame(overlay);	// ③ 金の縁が②の端を覆う

		// 何のゲージか一目で分かる様に、左に「鉄の温度」(説明なしでは温度と分からなかった。2026-10-15 試遊)
		{
			const float LABEL_RATIO = 0.024f, LABEL_GAP = 0.6f;	// 文字の高さ(画面高さ比) / 外框の左端との間(文字の高さ比)
			const float lpx = disp.y * LABEL_RATIO;
			ImFont* f = DebugUI::FontJPFor(lpx);
			const char* label = (const char*)u8"鉄の温度";
			const ImVec2 sz = f->CalcTextSizeA(lpx, FLT_MAX, 0.0f, label);
			const float lyc = (ty0 + ty1) * 0.5f;
			DrawOutlinedText(dl, f, lpx, lx0 - lpx * LABEL_GAP - sz.x, lyc - sz.y * 0.5f, IM_COL32(240, 225, 200, ga), label);
		}

		// --- 指針: 先端(下の頂点)を今の温度の位置に。槽へ少し食い込ませる ---
		//   heat_gauge_marker_ui.png は中身だけを切り出し、画面での大きさの2倍へ高品質(Lanczos)で縮小済み
		//   (元の 1254px を実行時に約20分の1へ縮めると、ミップマップの平均でぼやけるため)。
		{
			const float mh = disp.y * MARKER_H_RATIO;
			const float mw = mh * marker->GetWidth() / (float)marker->GetHeight();
			const float mx = heatX(m_forging.Heat()), tipY = ty0 + th * MARKER_DIP;
			dl->AddImage((ImTextureID)marker->GetResource(), ImVec2(mx - mw * 0.5f, tipY - mh), ImVec2(mx + mw * 0.5f, tipY),
			             ImVec2(0, 0), ImVec2(1, 1), TINT);
		}
		// チュートリアル: 緑の帯の下に「ここで叩く」(この温度の時だけ有効な打撃)。上は指針が動くので下に置く
		if (TutorialAtAnvil())
		{
			const float LABEL_RATIO = 0.024f, GAP = 0.3f;	// 文字の高さ / 外框の下端から離す量(文字の高さ比)
			const float lpx = disp.y * LABEL_RATIO;
			ImFont* f = DebugUI::FontJPFor(lpx);
			const char* label = (const char*)u8"▲ ここで叩く";
			const ImVec2 sz = f->CalcTextSizeA(lpx, FLT_MAX, 0.0f, label);
			const float cxg = (heatX(IDEAL_MIN) + heatX(IDEAL_MAX)) * 0.5f;
			dl->AddText(f, lpx, ImVec2(cxg - sz.x * 0.5f, fy1 + lpx * GAP), IM_COL32(150, 235, 150, ga), label);
		}
		return;
	}

	// ---- 画像が無い時の従来の描画 ----

	// トラック
	dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + hgt), IM_COL32(30, 30, 34, 220), 4.0f);
	// 最適温度帯(緑の帯)
	dl->AddRectFilled(ImVec2(lerpX(IDEAL_MIN), y), ImVec2(lerpX(IDEAL_MAX), y + hgt),
		IM_COL32(60, 160, 70, 150));
	// 過熱帯(赤の帯)
	dl->AddRectFilled(ImVec2(lerpX(OVERHEAT), y), ImVec2(x1, y + hgt),
		IM_COL32(180, 40, 40, 160));
	// 現在温度の塗り
	dl->AddRectFilled(ImVec2(x0, y), ImVec2(lerpX(m_forging.Heat()), y + hgt), HeatColor(m_forging.Heat()), 4.0f);
	// マーカー
	dl->AddLine(ImVec2(lerpX(m_forging.Heat()), y - 5), ImVec2(lerpX(m_forging.Heat()), y + hgt + 5),
		IM_COL32(255, 255, 255, 255), 2.0f);
	// 枠
	dl->AddRect(ImVec2(x0, y), ImVec2(x1, y + hgt), IM_COL32(200, 200, 200, 120), 4.0f);

	// KCD式: 温度は緑帯(適温)/赤帯(過熱)の視覚だけで示す。「加熱しろ」等の指示テキストは出さない。
}

//--- ロゴ(ユーザーの絵コンテ通り左上)。alpha=1→0 で淡出(SPACE 後の導入運鏡の間)。
//    位置と大きさは画面比(解像度非依存)。フォントは従来のタイトル用(ユーザーが気に入っている)。
void SceneForge::DrawTitleLogo(float alpha)
{
	if (alpha <= 0.0f) return;
	const float LOGO_X_RATIO   = 0.06f;	// 左端からの位置(画面幅比)
	const float LOGO_Y_RATIO   = 0.08f;	// 上端からの位置(画面高さ比)
	const float LOGO_H_RATIO   = 0.13f;	// 「FORGE」の文字の高さ(画面高さ比)
	const float SUB_H_RATIO    = 0.030f;	// 副題の文字の高さ
	const float SUB_GAP_RATIO  = 0.01f;	// ロゴと副題の間
	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = HudDrawList();
	ImFont* title = DebugUI::FontTitle() ? DebugUI::FontTitle() : ImGui::GetFont();
	ImFont* body  = DebugUI::FontBody()  ? DebugUI::FontBody()  : ImGui::GetFont();
	const int a = (int)(255 * alpha);

	float x = disp.x * LOGO_X_RATIO, y = disp.y * LOGO_Y_RATIO;
	float logoPx = disp.y * LOGO_H_RATIO;
	dl->AddText(title, logoPx, ImVec2(x, y), IM_COL32(255, 196, 110, a), "FORGE");
	float subY = y + logoPx + disp.y * SUB_GAP_RATIO;
	dl->AddText(body, disp.y * SUB_H_RATIO, ImVec2(x, subY), IM_COL32(230, 215, 195, (int)(235 * alpha)),
	            "A  T I M I N G   B L A C K S M I T H");

	// 最高記録(2026-11 審査会: もう一度遊ぶ理由)。一度も最後まで遊んでいなければ出さない
	if (m_bestGrade != 0)
	{
		const float REC_H_RATIO   = 0.026f;	// 文字の高さ
		const float REC_GAP_RATIO = 0.03f;	// 副題との間
		const float px = disp.y * REC_H_RATIO;
		ImFont* jp = DebugUI::FontJPFor(px);
		char buf[96];
		sprintf_s(buf, sizeof(buf), (const char*)u8"最高記録　出来 %c ・ 両断 %d/%d", m_bestGrade, m_bestSevered, CUT_DUMMY_COUNT);
		DrawOutlinedText(dl, jp, px, x, subY + disp.y * (SUB_H_RATIO + REC_GAP_RATIO), IM_COL32(240, 225, 200, (int)(230 * alpha)), buf);
	}
}

void SceneForge::DrawTitleUI()
{
	ImFont* body = DebugUI::FontBody();
	// SPACE 後はロゴと開始プロンプトを m_logoFadeTime 秒で線形に消す(ユーザー指定: 1秒の lerp)
	float alpha = 1.0f;
	if (m_introPhase == IntroPhase::LogoFade && m_logoFadeTime > 0.0f)
		alpha = Lerp::Linear(1.0f, 0.0f, fminf(m_introTimer / m_logoFadeTime, 1.0f));
	DrawTitleLogo(alpha);
	// 手動リセット(Shift+Delete 長押し)の確認。メニューの開閉に関係なく少しだけ出す
	if (m_time - m_progressResetNoteAt < PROGRESS_RESET_NOTE_SEC)
	{
		const float NOTE_Y     = 0.95f;	// 画面の一番下(メニューや PRESS の文と重ならない)
		const float NOTE_SCALE = 0.7f;
		const float a01 = 1.0f - (m_time - m_progressResetNoteAt) / PROGRESS_RESET_NOTE_SEC;
		CenterText((const char*)u8"チュートリアルの記録をリセットしました", NOTE_Y, NOTE_SCALE,
		           IM_COL32(255, 255, 255, (int)(255 * a01)), DebugUI::FontJP());
	}
	// チュートリアルの課程の一覧(○ = まだ / ✓ = 済)。最後の行 = 戻る
	if (m_courseSelectOpen && m_recipe)
	{
		const float PANEL_CENTER_Y = 0.66f;
		const int nCourse = (int)m_recipe->courses.size();
		std::vector<const char*> labels;
		std::vector<int>         marks;
		for (int i = 0; i < nCourse; ++i)
		{
			labels.push_back(m_recipe->courses[i].label);
			marks.push_back((i < (int)m_courseDone.size() && m_courseDone[i]) ? 2 : 1);
		}
		labels.push_back((const char*)u8"戻る");
		marks.push_back(0);
		const int clicked = DrawChoicePanel((const char*)u8"チュートリアル", labels.data(), (int)labels.size(), m_courseSel,
		                                    TitlePanelCenterY((int)labels.size(), PANEL_CENTER_Y), false, marks.data());
		if (clicked >= 0) m_courseRequest = clicked;	// 実行は UpdateTitle
		const char* desc = (m_courseSel < nCourse) ? m_recipe->courses[m_courseSel].desc : (const char*)u8"モードの選択へ戻る";
		DrawTextOnStrip(m_uiStrip.get(), desc, TITLE_DESC_Y, DebugUI::FontJP()->FontSize * TITLE_DESC_SCALE, DebugUI::FontJP(), 1.0f);
		DrawMenuButtonGuide();
		return;
	}
	// 開始プロンプトは緩やかに明滅させて「操作可能」を伝える
	// 難しさの一覧(鍛冶の身分)。行 = Difficulty の並び + 戻る。
	//   左の絵 = 身分ごとの鎚の剪影(game-icons.net, CC BY 3.0)。小さな手鎚 → 角の鎚 → 大鎚 = 鎚の大きさが身分。
	//   色だけに頼らない(カラーユニバーサルデザイン): 形と大きさで違いが分かる。
	if (m_diffSelectOpen)
	{
		static const char* LABELS[DIFFICULTY_COUNT + 1] = { (const char*)u8"見習い", (const char*)u8"職人", (const char*)u8"マイスター", (const char*)u8"戻る" };
		static const char* DESCS[DIFFICULTY_COUNT + 1]  = { (const char*)u8"はじめての方へ。遊びながら操作を教わる。冷たい鉄を叩いても失敗にならない",
		                                                    (const char*)u8"案内は最小限。冷たい鉄を叩くと出来栄えが下がる",
		                                                    (const char*)u8"温度ゲージなし。鉄の色で温度を読む",
		                                                    (const char*)u8"モードの選択へ戻る" };
		static const char* ICONS[DIFFICULTY_COUNT + 1] = {
			"Assets/UI/Difficulty/gi_flat_hammer.png",	// 見習い = 細い手鎚(Lorc "Flat hammer")
			"Assets/UI/Difficulty/gi_3d_hammer.png",	// 職人   = 角の鎚(Delapouite "3D hammer")
			"Assets/UI/Difficulty/gi_thor_hammer.png",	// マイスター = 大鎚(Delapouite "Thor hammer")
			nullptr,									// 戻る = 絵なし
		};
		// 絵の大きさ = 身分(鎚が大きいほど上の身分)。剪影はどれも枠いっぱいに描かれているので、大きさの差は描く時に付ける
		static const float ICON_SCALES[DIFFICULTY_COUNT + 1] = { 0.70f, 0.85f, 1.0f, 1.0f };
		const float PANEL_CENTER_Y = 0.70f;
		const int clicked = DrawChoicePanel((const char*)u8"難しさを選ぶ", LABELS, DIFFICULTY_COUNT + 1, m_diffSel,
		                                    TitlePanelCenterY(DIFFICULTY_COUNT + 1, PANEL_CENTER_Y), false, nullptr, ICONS, ICON_SCALES);
		if (clicked >= 0) m_diffRequest = clicked;	// 実行は UpdateTitle
		DrawTextOnStrip(m_uiStrip.get(), DESCS[m_diffSel], TITLE_DESC_Y, DebugUI::FontJP()->FontSize * TITLE_DESC_SCALE, DebugUI::FontJP(), 1.0f);
		DrawMenuButtonGuide();
		return;
	}
	if (m_modeSelectOpen)
	{
		// 並びは ModeItem と同じ: ゲームを始める(→ 難しさの一覧)→ チュートリアル → 終了
		static const char* LABELS[(int)ModeItem::Count] = { (const char*)u8"ゲームを始める", (const char*)u8"チュートリアル", (const char*)u8"ゲームを終了する" };
		static const char* DESCS[(int)ModeItem::Count]  = { (const char*)u8"鍛冶の身分（難しさ）を選んで、最初から最後まで一本を鍛える",
		                                                    (const char*)u8"工程を一つずつ選んで、操作を順に覚える",
		                                                    (const char*)u8"ゲームを閉じます" };
		const float PANEL_CENTER_Y = 0.70f;
		const int clicked = DrawChoicePanel((const char*)u8"モードを選ぶ", LABELS, (int)ModeItem::Count, m_modeSel,
		                                    TitlePanelCenterY((int)ModeItem::Count, PANEL_CENTER_Y), false);
		if (clicked >= 0) m_modeRequest = clicked;	// 実行は UpdateTitle
		DrawTextOnStrip(m_uiStrip.get(), DESCS[m_modeSel], TITLE_DESC_Y, DebugUI::FontJP()->FontSize * TITLE_DESC_SCALE, DebugUI::FontJP(), 1.0f);
		DrawMenuButtonGuide();
		return;
	}
	float p = (0.6f + 0.4f * sinf(m_time * 3.0f)) * alpha;
	CenterTextWithIcons("PRESS  ", Action::Confirm, "  TO  START", 0.86f, 1.15f, IM_COL32(255, 255, 255, (int)(255 * p)), body);
	DrawTitleTimeOfDay(alpha);
}

//--- 起動の札(Opening.cpp UpdateSplash)。黒の上に、工房のロゴ(倉鼠の絵だけ。文字は付けない = ユーザー 2026-12-18)
//    または注意(光の点滅・体調・ヘッドホン)を、今の濃さ(SplashAlpha)で描く。
void SceneForge::DrawSplash()
{
	const float a = SplashAlpha();
	if (a <= 0.0f) return;
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	if (m_splashCard == (int)SplashCard::Studio)
	{
		std::shared_ptr<Texture> tex = TextureCache::Get(SPLASH_LOGO_IMAGE);
		if (tex && tex->GetResource())
		{
			const float h = disp.y * SPLASH_LOGO_HEIGHT;	// 正方形の絵 = 幅も同じ
			const ImVec2 p0((disp.x - h) * 0.5f, disp.y * SPLASH_LOGO_CENTER_Y - h * 0.5f);
			HudDrawList()->AddImage((ImTextureID)tex->GetResource(), p0, ImVec2(p0.x + h, p0.y + h),
			                        ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(255 * a)));
		}
		// 名前(倉鼠の下)。英文の本文フォント、タイトルの副題と同じ明るい羊皮紙の色
		const float na = SplashNameAlpha();
		if (na > 0.0f)
		{
			const int NAME_R = 230, NAME_G = 215, NAME_B = 195;	// タイトルの副題(DrawTitleUI)と同じ色
			ImFont* body = DebugUI::FontBody() ? DebugUI::FontBody() : ImGui::GetFont();
			CenterText(SPLASH_CREDIT_TEXT, SPLASH_NAME_Y, disp.y * SPLASH_NAME_HEIGHT / body->FontSize,
			           IM_COL32(NAME_R, NAME_G, NAME_B, (int)(255 * na)), body, false);
		}
		return;
	}
	// 注意: 見出し + 2 行 + 少し空けて ヘッドホン。文字は控えめな羊皮紙の色(真っ白だと黒の上で眩しい)
	const float TITLE_Y = 0.36f, LINE1_Y = 0.47f, LINE2_Y = 0.53f, PHONES_Y = 0.64f;	// 画面の高さの割合
	const float TITLE_SCALE = 1.15f, BODY_SCALE = 0.85f;								// FontJP の実寸に対する倍率
	const int   INK_R = 236, INK_G = 226, INK_B = 206;									// 羊皮紙の明るい色
	const ImU32 col = IM_COL32(INK_R, INK_G, INK_B, (int)(255 * a));
	ImFont* jp = DebugUI::FontJP();
	CenterText((const char*)u8"光の点滅について", TITLE_Y, TITLE_SCALE, col, jp, false);
	CenterText((const char*)u8"本作には、光の点滅や画面の揺れを含む演出があります。", LINE1_Y, BODY_SCALE, col, jp, false);
	CenterText((const char*)u8"気分が悪くなったときは、すぐにプレイを中止してください。", LINE2_Y, BODY_SCALE, col, jp, false);
	CenterText((const char*)u8"ヘッドホンでのプレイをおすすめします。", PHONES_Y, BODY_SCALE, col, jp, false);
}

//--- 開場の「[ボタンの絵] SKIP」(画面の下に小さく)。最初の黒幕が明け切ってから = 押して効く時だけ出す(Opening.cpp)
void SceneForge::DrawOpeningHint()
{
	if (m_fade.IsBusy() || m_openEnding) return;
	const float HINT_Y = 0.94f, HINT_SCALE = 0.75f;	// 画面の高さの割合 / 文字の大きさ(PRESS TO START より控えめ)
	CenterTextWithIcons("", Action::Confirm, "  SKIP", HINT_Y, HINT_SCALE,
	                    IM_COL32(255, 255, 255, (int)(255 * OPEN_SKIP_HINT_ALPHA)), DebugUI::FontBody());
}

const char* SceneForge::TimeOfDayName(int idx) const
{
	static const char* NAMES[TIME_OF_DAY_COUNT] = { (const char*)u8"時間が流れる", (const char*)u8"朝", (const char*)u8"昼", (const char*)u8"夕方", (const char*)u8"夜" };
	return NAMES[(idx >= 0 && idx < TIME_OF_DAY_COUNT) ? idx : TIME_OF_DAY_FLOW];
}

//--- タイトルの左下: 「時刻 ◀ 昼 ▶」。← → (十字キー) かクリックで変える(UpdateTitle が実行)。設定の「時刻」と同じ値
void SceneForge::DrawTitleTimeOfDay(float alpha)
{
	const float X = 0.035f, Y = 0.90f;		// 左上の位置(画面比)
	const float TEXT_H = 0.030f;			// 文字の高さ(画面高さ比)
	const float ARROW_K = 0.38f;			// ◀ ▶ の大きさ(文字の高さに対する比)
	const float GAP_K = 0.6f;				// 名前と ◀ / ◀ と値の間(文字の高さに対する比)
	const float VALUE_W_K = 6.5f;			// 値の欄の幅(文字の高さに対する比)=「時間が流れる」が入る
	const float CLICK_K = 2.0f;				// 矢印の当たり判定の広さ(矢印の大きさに対する比)
	const float SHADOW_PX = 2.0f;
	ImDrawList* dl = HudDrawList();
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	const float px = disp.y * TEXT_H, a = px * ARROW_K;
	ImFont* f = DebugUI::FontJPFor(px);
	const int ai = (int)(255 * alpha);
	const ImU32 ink = IM_COL32(245, 235, 215, ai), off = IM_COL32(245, 235, 215, ai / 3), shadow = IM_COL32(0, 0, 0, (int)(ai * 0.7f));
	float x = disp.x * X;
	const float y = disp.y * Y, my = y + px * 0.5f;
	const char* label = (const char*)u8"時刻";
	dl->AddText(f, px, ImVec2(x + SHADOW_PX, y + SHADOW_PX), shadow, label);
	dl->AddText(f, px, ImVec2(x, y), ink, label);
	x += f->CalcTextSizeA(px, FLT_MAX, 0.0f, label).x + px * GAP_K;
	const ImVec2 lc(x + a, my), rc(x + a * 2.0f + px * (GAP_K * 2.0f + VALUE_W_K), my);
	const bool canL = m_timeOfDayIdx > 0, canR = m_timeOfDayIdx < TIME_OF_DAY_COUNT - 1;
	DrawMenuArrow(dl, lc, a, false, canL ? ink : off);
	DrawMenuArrow(dl, rc, a, true,  canR ? ink : off);
	const char* value = TimeOfDayName(m_timeOfDayIdx);
	const float vw = f->CalcTextSizeA(px, FLT_MAX, 0.0f, value).x;
	const float vx = (lc.x + rc.x - vw) * 0.5f;
	dl->AddText(f, px, ImVec2(vx + SHADOW_PX, y + SHADOW_PX), shadow, value);
	dl->AddText(f, px, ImVec2(vx, y), ink, value);
	if (alpha < 1.0f || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;	// 導入で消えていく間は押せない
	const ImVec2 m = ImGui::GetIO().MousePos;
	const float r = a * CLICK_K;
	auto onArrow = [&](ImVec2 c) { return fabsf(m.x - c.x) <= r && fabsf(m.y - c.y) <= r; };
	if (onArrow(lc)) m_titleTimeStep = -1;
	if (onArrow(rc)) m_titleTimeStep = +1;
}

//--- 映画的な終幕の黒帯(上下)。淬火後に QuenchStep が m_letterbox を 0→1 へ進める。
void SceneForge::DrawLetterbox()
{
	if (m_letterbox <= 0.0f) return;
	ImDrawList* dl = HudDrawList();
	ImVec2 disp = ImGui::GetIO().DisplaySize;			// 解像度非依存(画面比)
	const float h = disp.y * LETTERBOX_RATIO * m_letterbox;
	dl->AddRectFilled(ImVec2(0, 0),            ImVec2(disp.x, h),      IM_COL32(0, 0, 0, 255));
	dl->AddRectFilled(ImVec2(0, disp.y - h),   ImVec2(disp.x, disp.y), IM_COL32(0, 0, 0, 255));
}

void SceneForge::DrawPlayUI()
{
	// 鉄条とハンマーは3Dで描画するので、2Dの鉄条(DrawBillet/DrawHammer)は使わない

	// 終幕: クリアが確定したら(揺すり始め。黒帯はその少し後から入る) HUD を全部消して、映像だけを見せる。
	//   黒帯の有無でなく「確定したか」で判断する=まだ続くのに UI が消える事は無い。
	if (m_clearDecided) { DrawLetterbox(); return; }

	ImFont* jp = DebugUI::FontJP();	// 指引 UI の日本語(游明朝)

	DrawFirstBeatDim();	// 見習いの初めての一拍: 見る物以外を暗く(HUD の一番下=文字は暗くならない。Tutorial.cpp)
	DrawCutLine();	// 試し切りで集中している間: 準心を通る刃の線(角度の見本。TestCut.cpp)
	// 自由な試し切り(室内の結算の後): 温度・工程・案内は出さない(工程は終わった。下の列の操作ガイドだけ)
	const bool resultHere = m_resultAtCut;
	if (resultHere) DrawResultUI();	// 室内の結算の札が同じ時間で続いている(試し切りへ来ても札は消えない)
	// 温度ゲージ
	if (!resultHere && ShowHeatGauge() && m_slashPhase != SlashPhase::Focus)	// マイスター: 出さない(温度は鉄の色で読む = KCD2 と同じ)/ 試し切りで集中している間も出さない
	{
		if (Tempering()) DrawTemperChart();	// 焼き戻し: 温度でなく色で判断する工程=温度ゲージの代わりに色見本
		else            DrawHeatGauge();
	}

	// 工程リスト(左)と、走動中に次に向かう点の目印(3D の上)
	if (!resultHere) DrawStepTracker();
	if (!resultHere) DrawObjectiveMarker();

	// 案内文(宏観チュートリアル=「今何をするか」)。工程と状況で変わる(UpdateGuide)。
	//   基本の文言は配方(GameData/WeaponRecipe)が持つ=換武器で自動的に差し替わる。
	//   文が変わった瞬間は淡入+少し下から浮かせる=「変わった」ことに気付かせる(読み落とし防止)。
	if (!resultHere && ShowGoalLine())	// マイスター: 出さない(工程リストの Tab と▼の目印だけ)
	{
		const char* text = (m_guideText && m_guideText[0]) ? m_guideText : CurrentStep().instruction;
		// {Flip} 等の印はそのまま渡す = DrawSubtitle が今の機器のボタンの絵にする(2026-11-30。旧: 呼び名の文字に置き換えていた)
		const float FADE_IN_SEC   = 0.6f;	// 淡入にかける秒
		const float RISE_RATIO    = 0.015f;	// 淡入中に浮き上がる量(画面高さ比)
		const float TEXT_SCALE    = 0.85f;	// 游明朝の焼き寸(30px)に対する倍率。下の列に収まる大きさ
		const ImU32 GOAL_COL      = IM_COL32(255, 244, 225, 255);	// 少し暖かい白
		float t = fminf((m_time - m_guideChangedAt) / FADE_IN_SEC, 1.0f);
		if (t < 0.0f) t = 0.0f;
		// 下の列の「一言の目標」の欄。見た目は字幕と同じ半透明の箱(DrawSubtitle)= 背景の絵を替える時はそこ1か所だけ直す。
		//   旧: 画面上の羊皮紙の紙片(2026-11 審査会: UI が4か所に散る → 下の1列へ)。箱ごと淡入して浮き上がる
		float y = HUD_GOAL_Y_RATIO + RISE_RATIO * (1.0f - t);
		// 文字送り: 文が変わった瞬間から1文字ずつ(UpdateTypewriterVoice が出た文字数で話し音を鳴らす)
		m_goalTypeShown = (int)fminf((float)PromptLineChars(text), fmaxf(0.0f, m_time - m_guideChangedAt) * TYPE_CHARS_PER_SEC);
		DrawSubtitle(text, y, jp->FontSize * TEXT_SCALE, jp, (GOAL_COL & ~IM_COL32_A_MASK) | ((ImU32)(255 * t) << IM_COL32_A_SHIFT), m_goalTypeShown);
	}
	DrawStepBanner();	// 工程が進んだ瞬間の札(工程リストへ飛んで行く)

	// 翻面: 押した長さの輪(F + 溜まる輪。離すと減る)。チュートリアルで未習得の間は案内(DrawLessonPrompts)が同じ物を描くので重ねない。
	if (m_flipPhase == FlipPhase::Holding && !LessonDrawsFlip())
		DrawFlipHoldPrompt(1.0f, 1.0f, IM_COL32(255, 255, 255, 255), (const char*)u8"長押しで裏返す");

	// ※KCD2式: 画面中心の準心は「置かない」。鎚が画面中心に固定 = 鎚そのものが照準(CameraAim.cpp)。

	// 打撃の判定(PERFECT / GOOD / WEAK): 下の列ではなく、鎚(= 画面中心の照準)の右上に浮かんで消える(2026-12-09)。
	//   判定は「今の一打」への返事 = 目を向けている所に出す(アクションゲームの判定文字と同じ)。箱は付けず縁取りの字だけ。
	//   下の列は主人公の独白と案内だけになり、案内の一言と重ならない。
	if (m_popupLife > 0.0f && m_popupIsJudge)
	{
		const float JUDGE_X     = 0.58f;	// 文字の中心の横位置(画面幅比)= 鎚の右
		const float JUDGE_Y     = 0.40f;	// 出た瞬間の縦位置(画面高さ比)= 鎚の上
		const float JUDGE_RISE  = 0.04f;	// 消えるまでに上へ動く量(画面高さ比)
		const float JUDGE_SCALE = 1.15f;	// 文字の大きさ(日本語フォントの基本の大きさに対する比)
		const float life = fminf(m_popupLife / POPUP_LIFE, 1.0f);	// 1 → 0
		const float px = jp->FontSize * JUDGE_SCALE;
		ImFont* jf = DebugUI::FontJPFor(px);
		const ImVec2 disp = ImGui::GetIO().DisplaySize;
		const ImVec2 sz = jf->CalcTextSizeA(px, FLT_MAX, 0.0f, m_popupText);
		const float y = disp.y * (JUDGE_Y - JUDGE_RISE * (1.0f - life));
		DrawOutlinedText(HudDrawList(), jf, px, disp.x * JUDGE_X - sz.x * 0.5f, y - sz.y * 0.5f,
		                 (m_popupCol & 0x00FFFFFF) | ((unsigned int)(life * 255) << 24), m_popupText);
	}

	// 下の列の「独白」の欄: 1つの欄を優先順で使う(重ねると読めない)。過熱の警告 > 主人公の独白 > 翻面の状況の字幕。
	{
		const ImU32 BEAT_COL       = IM_COL32(255, 230, 180, 220);	// 翻面の運鏡中の状況説明(少し淡く)
		const float BEAT_SCALE     = 0.8f;
		const float POPUP_SCALE    = 0.95f;
		const float OVERHEAT_SCALE = 1.1f;
		const float OVERHEAT_BLINK = 12.0f;		// 点滅の速さ(rad/秒)
		const char* line = nullptr; ImU32 col = 0; float scale = 1.0f; int monoChars = -1;
		if (m_forging.Heat() > OVERHEAT)
		{
			const float p = 0.5f + 0.5f * sinf(m_time * OVERHEAT_BLINK);
			line = (const char*)u8"！！　過熱　！！"; col = IM_COL32(255, 70, 50, (int)(150 + p * 105)); scale = OVERHEAT_SCALE;
		}
		else if (m_popupLife > 0.0f && !m_popupIsJudge)	// 誤打などの独白(KCD式の負向フィードバック)。時間で淡出
		{
			const float a = fminf(m_popupLife / POPUP_LIFE, 1.0f);
			line = m_popupText; col = (m_popupCol & 0x00FFFFFF) | ((unsigned int)(a * 255) << 24); scale = POPUP_SCALE;
			m_monoTypeShown = (int)fminf((float)PromptLineChars(m_popupText), fmaxf(0.0f, m_time - m_popupSince) * TYPE_CHARS_PER_SEC);
			monoChars = m_monoTypeShown;	// 独白だけ文字送り(過熱の警告・翻面の状況は一度に出す)
		}
		else if (m_flipPhase == FlipPhase::Holding && CurrentFlipBeat() == FlipBeat::Tongs) { line = (const char*)u8"火ばさみを手に取る…";   col = BEAT_COL; scale = BEAT_SCALE; }
		else if (m_flipPhase == FlipPhase::Holding && CurrentFlipBeat() == FlipBeat::Grip)  { line = (const char*)u8"刃を掴んでいる…";       col = BEAT_COL; scale = BEAT_SCALE; }
		else if (m_flipPhase == FlipPhase::PutBack)                                          { line = (const char*)u8"火ばさみを戻している…"; col = BEAT_COL; scale = BEAT_SCALE; }
		std::shared_ptr<Texture> speechBox = TextureCache::Get(SPEECH_BOX_IMAGE);
		if (line && monoChars >= 0 && speechBox && speechBox->GetResource())
		{
			// 主人公の独白 = 画面右の白い対話框に、文字送りで(2026-12-10 ユーザー: 下の列でなく右に白い対話框)。
			//   下の列(目標・操作)と場所を分ける = 「ゲームの案内」と「主人公の声」が混ざらない。
			//   框は Kenney「UI Pack」(CC0)の input_square = 白・細い灰の縁・角丸。9-slice で文の長さに合わせる。
			//   字の色は白の上で読める様に暗くする(色分けの色相は残す: 冷たい=青み / 熱すぎ=赤み)。
			const float SPEECH_CX       = 0.79f;	// 対話框の中心の横位置(画面幅比)= 金床の右の空いている壁
			const float SPEECH_CY       = 0.34f;	// 同 縦位置(画面高さ比)。2026-12-16: 0.47 は研ぎの課の一言(LESSON_CENTER_Y の上)と重なった → 課の上へ
			const float SPEECH_MARGIN   = 0.02f;	// 框が画面の端からはみ出さない様に空ける幅(画面幅比)。長い独白は框ごと左へ寄せる
			const float SPEECH_TEXT_K   = 0.85f;	// 字の大きさ(日本語フォントの基本の大きさに対する比)
			const float SPEECH_PAD_X_K  = 1.0f;		// 字の左右の余白(字の高さに対する比)
			const float SPEECH_PAD_Y_K  = 0.6f;		// 字の上下の余白(同)
			const float SPEECH_CORNER_K = 0.5f;		// 角丸の大きさ(字の高さに対する比)
			const float SPEECH_SRC_CORNER = 28.0f;	// 元画像(128px)で角丸が収まる大きさ(px)
			const float SPEECH_INK_K    = 0.45f;	// 字の色の暗さ(元の色 × これ)
			const float px = jp->FontSize * SPEECH_TEXT_K;
			ImFont* sf = DebugUI::FontJPFor(px);
			const ImVec2 disp = ImGui::GetIO().DisplaySize;
			const ImVec2 ts = MeasurePromptLine(sf, px, line);	// 全文の大きさ = 字が出ても框の大きさは変わらない
			const float a01 = ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
			const float halfW = ts.x * 0.5f + px * SPEECH_PAD_X_K;
			const float cx = fminf(disp.x * SPEECH_CX, disp.x * (1.0f - SPEECH_MARGIN) - halfW), cy = disp.y * SPEECH_CY;	// 右端が画面の外へ出ない(2026-12-16: 長い独白が切れていた)
			const ImVec2 pa(cx - ts.x * 0.5f - px * SPEECH_PAD_X_K, cy - ts.y * 0.5f - px * SPEECH_PAD_Y_K);
			const ImVec2 pb(cx + ts.x * 0.5f + px * SPEECH_PAD_X_K, cy + ts.y * 0.5f + px * SPEECH_PAD_Y_K);
			DrawNineSlice(HudDrawList(), speechBox.get(), pa, pb, SPEECH_SRC_CORNER, px * SPEECH_CORNER_K / SPEECH_SRC_CORNER,
			              IM_COL32(255, 255, 255, (int)(255 * a01)));
			const ImU32 ink = IM_COL32((int)((col & 0xFF) * SPEECH_INK_K), (int)(((col >> 8) & 0xFF) * SPEECH_INK_K),
			                           (int)(((col >> 16) & 0xFF) * SPEECH_INK_K), (int)(255 * a01));
			// 白い框の上なので縁取りは付けない(暗い縁は滲んで見える)= 素の字。{Pause} 等の印は今の機器のボタンの絵になる(2026-12-16: 「Escで終える」をパッドでも出していた)
			DrawPromptLine(HudDrawList(), sf, px, cx - ts.x * 0.5f, cy - ts.y * 0.5f, ink, line, monoChars, false);
		}
		else if (line) DrawSubtitle(line, HUD_MONOLOGUE_Y_RATIO, jp->FontSize * scale, jp, col, monoChars);
	}

	// KCD式: 「叩く場所」は指示しない。誤打時だけ主人公の独白(m_popupText)で知らせる。
	//   デバッグ時のみ Pキーで瞄準区域の可視化ON(状態表示)。
	if (m_showAimHi)
		CenterText("[DEBUG] aim highlight ON (P to toggle)", 0.10f, 0.9f, IM_COL32(120, 220, 160, 180));

	// 操作ガイド(宏観: 今いる場所で使えるキー)。「どこを叩け」等の微観の指示は出さない。
	//   キーはアイコン(Kenney Input Prompts)で見せる=文字の「左クリック」を読むより一目で分かる。
	//   場所ごとの表(データ)。表には「動作」を書く=キー割り当て(InputActions)を変えても、手柄に持ち替えても、ここは直さない。
	static const KeyHint WALK_HINTS[] = {
		{ AxisPrompt::Move,       (const char*)u8"移動" },
		{ AxisPrompt::Look,       (const char*)u8"見回す" },
		{ Action::Interact,       (const char*)u8"使う" },
		{ Action::Peek,           (const char*)u8"工程" },
	};
	static const KeyHint ANVIL_HINTS[] = {
		{ AxisPrompt::Aim,        (const char*)u8"狙う" },
		{ Action::Use,            (const char*)u8"長押し：ハンマー" },
		{ Action::Flip,           (const char*)u8"長押し：裏返す" },
		{ Action::Interact,       (const char*)u8"掴んで運ぶ" },	// 2026-11-27: E は鉄を火钳で掴んで持って出る(「掴む」キーは無くした)
		{ Action::Peek,           (const char*)u8"工程" },
	};
	static const KeyHint HEARTH_HINTS[] = {
		{ Action::Bellows,        (const char*)u8"長押し：ふいごで風を送る" },
		{ Action::Interact,       (const char*)u8"掴んで出す" },	// 2026-11-27: E は鉄を火钳で掴んで持って出る(「掴む」キーは無くした)
		{ Action::Peek,           (const char*)u8"工程" },
	};
	static const KeyHint TEMPER_HINTS[] = {	// 同じ炉の工位でも、焼き戻しの工程は刃を炭の上で動かす
		{ AxisPrompt::HandHorizontal, (const char*)u8"左右：炭の上で刃を動かす" },
		{ Action::Bellows,        (const char*)u8"長押し：ふいご(速く色が進む)" },
		{ Action::Interact,       (const char*)u8"掴んで出す" },	// 2026-11-27: E は鉄を火钳で掴んで持って出る(「掴む」キーは無くした)
		{ Action::Peek,           (const char*)u8"工程" },
	};
	static const KeyHint GRIND_HINTS[] = {
		{ Action::Pedal,          (const char*)u8"連打：ペダル" },
		{ Action::GrindPress,         (const char*)u8"長押し：刃を当てる" },
		{ AxisPrompt::HandHorizontal, (const char*)u8"左右：滑らせる" },
		{ Action::Flip,           (const char*)u8"長押し：裏返す" },
		{ Action::Interact,       (const char*)u8"掴んで運ぶ" },	// 2026-11-27: E は鉄を火钳で掴んで持って出る(「掴む」キーは無くした)
		{ Action::Peek,           (const char*)u8"工程" },
	};
	static const KeyHint TROUGH_HINTS[] = {
		{ Action::Use,            (const char*)u8"水に沈める" },
		{ Action::Interact,       (const char*)u8"掴んで運ぶ" },	// 2026-11-27: E は鉄を火钳で掴んで持って出る(「掴む」キーは無くした)
		{ Action::Peek,           (const char*)u8"工程" },
	};
	static const KeyHint TESTCUT_HINTS[] = {	// 試し切り: 脚は固定。使うを押している間 = 集中(振りかぶり・世界が遅くなる)
		{ AxisPrompt::Look,       (const char*)u8"狙う" },
		{ Action::Use,            (const char*)u8"長押し：構える" },
		{ Action::Interact,       (const char*)u8"離れる" },
		{ Action::Peek,           (const char*)u8"工程" },
	};
	static const KeyHint RESULT_CUT_HINTS[] = {	// 自由な試し切り(室内の結算の後。記録は変わらない)/ 決定でタイトルへ
		{ AxisPrompt::Look,       (const char*)u8"狙う" },
		{ Action::Use,            (const char*)u8"長押し：構える" },
		{ Action::Confirm,        (const char*)u8"タイトルへ" },
	};
	static const KeyHint RESULT_CUT_SKIP_HINTS[] = {	// 〃 記録の札がまだ書かれている間: 決定 = 札を最後まで飛ばす
		{ AxisPrompt::Look,       (const char*)u8"狙う" },
		{ Action::Use,            (const char*)u8"長押し：構える" },
		{ Action::Confirm,        (const char*)u8"スキップ" },
	};
	static const KeyHint FOCUS_HINTS[] = {	// 試し切りで集中している間(使うを押している): 狙い、刃の角度を回し、離して一太刀
		{ AxisPrompt::Look,       (const char*)u8"狙う" },
		{ AxisPrompt::CutAngle,   (const char*)u8"刃の角度" },
		{ Action::SideLeft,       (const char*)u8"" },	// 説明なし = 次の RB と一組
		{ Action::SideRight,      (const char*)u8"左右に寄る（任意）" },
		{ Action::Use,            (const char*)u8"離す：斬る" },
	};
	static const KeyHint QUENCH_STIR_HINTS[] = {
		{ AxisPrompt::HandVertical, (const char*)u8"上下：刃を揺する" },
	};
	const KeyHint* hints = WALK_HINTS; int nHints = _countof(WALK_HINTS);
	if (!m_walkMode && !Transitioning())
	{
		switch (m_station)
		{
		case Station::Anvil:      hints = ANVIL_HINTS;  nHints = _countof(ANVIL_HINTS);  break;
		case Station::Hearth:
			if (Tempering()) { hints = TEMPER_HINTS; nHints = _countof(TEMPER_HINTS); }
			else             { hints = HEARTH_HINTS; nHints = _countof(HEARTH_HINTS); }
			break;
		case Station::Grindstone: hints = GRIND_HINTS;  nHints = _countof(GRIND_HINTS);  break;
		case Station::Trough:     hints = TROUGH_HINTS; nHints = _countof(TROUGH_HINTS); break;
		case Station::TestCut:    {
			const bool focus = (m_slashPhase == SlashPhase::Focus);
			const bool cardWriting = resultHere && m_resultTime < ResultEnd();	// 札がまだ途中 = 決定は「スキップ」
			if (focus)            { hints = FOCUS_HINTS;           nHints = _countof(FOCUS_HINTS); }
			else if (cardWriting) { hints = RESULT_CUT_SKIP_HINTS; nHints = _countof(RESULT_CUT_SKIP_HINTS); }
			else if (resultHere)  { hints = RESULT_CUT_HINTS;      nHints = _countof(RESULT_CUT_HINTS); }
			else                  { hints = TESTCUT_HINTS;         nHints = _countof(TESTCUT_HINTS); }
		} break;
		}
		if (QuenchStirring()) { hints = QUENCH_STIR_HINTS; nHints = _countof(QUENCH_STIR_HINTS); }	// 淬火中: 離れられない=揺するだけ
	}
	const float GUIDE_Y = HUD_HINTS_Y_RATIO;	// 操作ガイドの縦位置 = 下の列の一番下
	// 今その操作ができない間は出さない(出すと「押せば効く」と誤解させる。ユーザー指摘 2026-10-07):
	//   翻面中(翻面の操作は上の専用の案内が出る) / 拍子表の再生中(掴む・置くの演出) / 走動⇔工位の移動中
	const bool inputLocked = (m_flipPhase != FlipPhase::None) || SequencePlaying() || Transitioning();
	if (!inputLocked) DrawKeyHints(hints, nHints, GUIDE_Y);
	DrawLessonPrompts();	// 操作の案内(チュートリアル=順に教える / 救急=迷った時だけ。全工程で同じ絵・同じ音)
	if (m_grindFlipping && AtStation(Station::Grindstone) && !LessonDrawsGrindFlip())	// 研ぎの裏返し: 金床と同じ「F + 押した長さの輪」(課が描いている時は重ねない)
		DrawHoldProgressPrompt(Action::Flip, m_grindFlipHold / GRIND_FLIP_SEC, InputActions::Held(Action::Flip),
		                       (const char*)u8"長押しで裏返す", 1.0f, 1.0f, IM_COL32(255, 255, 255, 255));

	// 互動提示(走動中、範囲内で物件を見ている時だけ「E」を物件の上に出す)
	DrawInteractPrompt();
}

//--- 工程リスト(クエストトラッカー)。画面左の羊皮紙に配方の工程を縦に並べ、済/今/未 を見分けさせる。
//    「全部で何工程・今どこか」が分かる=迷子にならない(UX)。工程名は配方の label(データ)。
//    見た目は KCD の「紙にインクで書いた」調: 飾り枠の羊皮紙(ナインスライス)+焦茶のインク、今の工程だけ朱。
//    済の工程は取り消し線(クエストログの定番の表し方)。
void SceneForge::DrawStepTracker()
{
	if (!m_recipe) return;
	ImVec2 disp = ImGui::GetIO().DisplaySize;		// 寸法はすべて画面比(解像度非依存)
	ImDrawList* dl = HudDrawList();
	auto JP = [](float px) { return DebugUI::FontJPFor(px); };	// 見出し/工程名/表裏で大きさが違う→それぞれ一番近い実寸

	// --- 羊皮紙パネル ---
	const float TRACKER_SCALE   = 0.8f;	// パネル全体の大きさ(1 = 初版)。視野を遮らない様に小さく(2026-10-09 ユーザー要望)
	const float PANEL_X_RATIO   = 0.015f;	// パネルの左端(画面幅比)
	const float PANEL_Y_RATIO   = 0.22f;	// パネルの上端(画面高さ比)
	const float PANEL_W_RATIO   = 0.22f * TRACKER_SCALE;	// パネルの幅(画面幅比)。狭すぎると上辺中央の飾りが横に潰れる
	const float FRAME_CORNER_RATIO = 0.085f * TRACKER_SCALE;	// 画面上の隅の大きさ(画面高さ比)
	const float INSET_TOP       = 0.95f;	// 中身の上端=上辺の飾りの下(隅の大きさに対する比)
	const float INSET_BOTTOM    = 0.75f;	// 中身の下端から下辺まで(同)
	const float INSET_SIDE      = 0.60f;	// 中身の左右の余白(同)。枠の二重線の内側

	// --- 行 ---
	const float ROW_RATIO     = 0.050f * TRACKER_SCALE;	// 行の間隔
	const float TEXT_RATIO    = 0.030f * TRACKER_SCALE;	// 工程名の文字の高さ
	const float HEAD_RATIO    = 0.026f * TRACKER_SCALE;	// 見出し「工程」の文字の高さ
	const float HEAD_GAP      = 1.1f;	// 見出しから1行目までの間隔(行単位)
	const float DOT_RATIO     = 0.0065f * TRACKER_SCALE;	// 丸印の半径
	const float TEXT_GAP_RATIO= 0.012f * TRACKER_SCALE;	// 丸と工程名の間(画面高さ比)
	const float NOW_DOT_SCALE = 1.3f;	// 「今」の丸は少し大きく
	const float LINE_W        = 1.5f;	// 輪・取り消し線の太さ(px)
	const float PULSE_SEC     = 1.2f;	// 工程が変わった直後、今の工程を明滅させる長さ
	const float PULSE_FREQ    = 10.0f;	// その明滅の速さ(rad/秒)
	const float PULSE_MIN     = 0.3f;	// 明滅の一番淡い時の濃さ(0..1)
	const ImU32 INK_HEAD    = IM_COL32( 60,  38,  22, 255);	// 見出し: 一番濃い焦茶
	const ImU32 INK_DONE    = IM_COL32(110,  88,  64, 170);	// 済: 薄れたインク+取り消し線
	const ImU32 INK_NOW     = IM_COL32(150,  32,  18, 255);	// 今: 朱(KCD の赤い印章の色)=一番目立つ
	const ImU32 INK_PENDING = IM_COL32( 60,  42,  28, 220);	// 未: 普通のインク

	// --- 今の工程の下の進捗バー(工程の中の進み具合=「止まって見えない」様に) ---
	//   鍛造=表/裏の2本(今上の面を濃く) / 研ぎ=刃の1本。どこを叩け等は出さない(面全体の割合だけ)。
	const float SUB_ROW_RATIO  = 0.030f * TRACKER_SCALE;	// 進捗バー1本分の行の高さ
	const float SUB_TEXT_RATIO = 0.022f * TRACKER_SCALE;	// 「表/裏/刃」の文字の高さ
	const float BAR_W_RATIO    = 0.085f * TRACKER_SCALE;	// バーの長さ(画面幅比)
	const float BAR_H_RATIO    = 0.010f * TRACKER_SCALE;	// バーの太さ(画面高さ比)。細すぎると紙の模様に紛れて見えなかった
	const float BAR_GAP_RATIO  = 0.012f * TRACKER_SCALE;	// 文字とバーの間(画面高さ比)
	const ImU32 BAR_BG_COL     = IM_COL32(60, 42, 28, 110);	// 紙に引いた溝(空でも「ここにバーがある」と分かる濃さ)
	const ImU32 BAR_EDGE_COL   = IM_COL32(60, 42, 28, 200);	// 溝の輪郭(インクの線)
	const ImU32 BAR_IDLE_COL   = INK_PENDING;					// 今は下を向いている面の進み(普通のインク。旧: 薄れたインクで見えにくかった)
	const float BAR_EDGE_W     = 1.0f;							// 輪郭の太さ(px)
	const ImU32 SEG_DONE_COL   = IM_COL32(52, 128, 52, 255);	// 済んだ区域の格子(緑のインク。今の面の朱/他の面の墨と見分けが付く)
	// 鍛造/研ぎ: 刃の区域(NSEG)ごとに1格子 = その区域の進み(0..満)。どこが足りないか一目で分かる(2026-10-26 ユーザー要望:
	//   旧は「全体の進み」を左から順に埋めていた=格子の位置と刃の場所が対応しなかった)。焼入れ: 1本の棒。
	//   格子の左右は画面上の刃の左右に合わせる(SegLowEndOnRight)。済んでいない区域は満タンに見せない(SEG_UNFINISHED_MAX)。
	struct SubBar { const char* name; float prog; bool active; bool segmented = false; float seg[ForgingSim::NSEG] = {}; };
	SubBar subs[ForgingSim::NSIDES];
	int nSub = 0;
	const StepName nowType = CurrentStep().type;
	const float SEG_UNFINISHED_MAX = 0.9f;	// 区域の平均が 99% でも済んでいなければ、格子は 9 割まで(満タン=済 を保証)
	auto segBar = [&](const char* name, bool active, int side, bool grind) {
		SubBar b{ name, 0.0f, active, true };
		for (int s = 0; s < ForgingSim::NSEG; ++s)
		{
			const bool  done = grind ? m_forging.SharpDoneOf(side, s)  : m_forging.SegDoneOf(side, s);
			const float prog = grind ? m_forging.SharpRatioOf(side, s) : m_forging.SegProgOf(side, s);
			b.seg[s] = done ? 1.0f : fminf(prog, SEG_UNFINISHED_MAX);
		}
		return b;
	};
	if (nowType == StepName::Forge)
	{
		subs[nSub++] = segBar((const char*)u8"表", m_forging.Side() == 0, 0, false);
		subs[nSub++] = segBar((const char*)u8"裏", m_forging.Side() == 1, 1, false);
	}
	else if (nowType == StepName::Grind)
	{
		// 両側の刃(Fキー長押しで裏返して研ぐ面を変える)。今研いでいる面を濃く
		subs[nSub++] = segBar((const char*)u8"表", GrindSide() == 0, 0, true);
		subs[nSub++] = segBar((const char*)u8"裏", GrindSide() == 1, 1, true);
	}
	else if (nowType == StepName::Quench)
		subs[nSub++] = { (const char*)u8"冷", QuenchProgress(), true };	// 冷え切った(焼きが入った)割合

	// 済んでいないバーは満タンに見せない: 進捗は区域の平均なので、1区域だけ少し足りなくても 99% = 見た目は満タンになり、
	// 「全部終わったのに進まない(99% で止まる)」と見えた(2026-10-08)。全区域が済んだ時だけ 1、それ以外は UNFINISHED_MAX まで。
	// 鍛造/研ぎは対象外: 残り作業量の減算(WorkField)で、バーは「済んだ作業 / 全作業」そのもの=満タン=完成が保証される。
	// 焼入れも対象外: 進みは区域の平均でなく1つの連続量(冷えた割合)で、100% で必ず終わる。90% で止めると「8〜9割で終わった」と見えた(2026-10-14)
	const float UNFINISHED_MAX = 0.9f;
	if (nowType != StepName::Forge && nowType != StepName::Grind && nowType != StepName::Quench)
		for (int k = 0; k < nSub; ++k)
			if (subs[k].prog < 1.0f) subs[k].prog = fminf(subs[k].prog, UNFINISHED_MAX);

	// チュートリアルの課程では、その課程の工程だけを並べる(他の工程は関係無い)
	int lo = 0, hi = (int)m_recipe->steps.size();
	if (m_courseIdx >= 0 && m_courseIdx < (int)m_recipe->courses.size())
	{
		lo = m_recipe->courses[m_courseIdx].firstStep;
		hi = m_recipe->courses[m_courseIdx].lastStep + 1;
	}
	const int   n      = hi - lo;
	const float row    = disp.y * ROW_RATIO;
	const float subRow = disp.y * SUB_ROW_RATIO;
	const float r      = disp.y * DOT_RATIO;
	const float corner = disp.y * FRAME_CORNER_RATIO;

	// 普段は隠す: 工程が変わった直後(m_trackerPopUntil まで)と、Tab(手柄: ビュー)を押している間だけ左から滑り出る。
	//   2026-11 審査会: 4か所に散った UI の1つ。いつも出ていると視界を塞ぐ → 見たい時だけ見る(LoL の得点表の様に押している間)。
	// 面(表/裏)が仕上がった時(その面の格子が全部緑になった時)も少しの間出す(2026-11-21 ユーザー決定: 区域ごとだと多すぎる → 面ごと)。
	//   仕上がった面の数が増えた瞬間を見る(エッジ検出)。工程が変わって数が減った時は出さない(その時は札で出る)。
	{
		int doneFaces = 0;
		for (int k = 0; k < nSub; ++k)
		{
			if (!subs[k].segmented) continue;
			bool all = true;
			for (int s = 0; s < ForgingSim::NSEG; ++s) all = all && subs[k].seg[s] >= 1.0f;
			if (all) ++doneFaces;
		}
		if (m_trackerDoneFaces >= 0 && doneFaces > m_trackerDoneFaces)
			m_trackerPopUntil = fmaxf(m_trackerPopUntil, m_time + TRACKER_POP_SEC);
		m_trackerDoneFaces = doneFaces;
	}
	// 見習い = いつも出しておく(2026-12-12 審査会: Tab を押せば出ると気付かない。初心者は今の工程をいつでも見られる様に)
	const bool wantShown = TrackerAlwaysShown() || InputActions::Held(Action::Peek) || m_time < m_trackerPopUntil;
	m_trackerSlide = Lerp::Damp(m_trackerSlide, wantShown ? 1.0f : 0.0f, TRACKER_SLIDE_LAMBDA, ImGui::GetIO().DeltaTime);
	// 引っ込んだ位置 = パネルの右の端だけ(TRACKER_PEEK_EDGE)が画面の左に残る所。
	//   端が見えている = 「ここに何かある、押せば出る」と気付ける(2026-11-21 ユーザー要望。完全に隠すと存在に気付かない)
	const float panelW = disp.x * PANEL_W_RATIO;
	const float hiddenX = -disp.x * PANEL_X_RATIO - panelW * (1.0f - TRACKER_PEEK_EDGE);
	const float slideX  = hiddenX * (1.0f - m_trackerSlide);

	// パネルの大きさは中身から決める(工程数・進捗バーの本数が変わっても枠が合う)
	const float contentH = row * HEAD_GAP + row * n + subRow * nSub;
	ImVec2 pa(disp.x * PANEL_X_RATIO + slideX, disp.y * PANEL_Y_RATIO);
	ImVec2 pb(pa.x + panelW, pa.y + corner * INSET_TOP + contentH + corner * INSET_BOTTOM);
	DrawParchment(dl, m_uiFrame.get(), pa, pb, corner);

	// 引っ込んでいる間は、残った端の横に「開く」キーの絵(Tab / ビュー)。出るにつれて消える
	{
		const float ICON_RATIO = 0.032f;	// 操作ガイドのアイコンと同じ大きさ(画面高さ比)
		const float ICON_GAP   = 0.35f;		// 端からアイコンまでの隙間(アイコンの大きさに対する比)
		const float hide = 1.0f - m_trackerSlide;
		const char* icon = InputPrompts::Icon(Action::Peek);
		std::shared_ptr<Texture> tex = icon ? TextureCache::Get((std::string(icon) + ".png").c_str()) : nullptr;
		if (tex && tex->GetResource() && hide > 0.0f)
		{
			const float s = disp.y * ICON_RATIO;
			const ImVec2 c(pb.x + s * (0.5f + ICON_GAP), (pa.y + pb.y) * 0.5f);
			dl->AddImage((ImTextureID)tex->GetResource(), ImVec2(c.x - s * 0.5f, c.y - s * 0.5f), ImVec2(c.x + s * 0.5f, c.y + s * 0.5f),
			             ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(255 * hide)));
		}
	}

	const float x  = pa.x + corner * INSET_SIDE;
	float       cy = pa.y + corner * INSET_TOP;
	dl->AddText(JP(disp.y * HEAD_RATIO), disp.y * HEAD_RATIO, ImVec2(x, cy), INK_HEAD, (const char*)u8"工程");
	cy += row * HEAD_GAP;

	// 取り消し線のアニメ: 済になった瞬間から左→右へ引き、済でなくなった瞬間から右→左へ消す。
	const float STRIKE_ANIM_SEC = 0.80f;	// 線を引き切る/消し切るまでの秒(SE_PENCIL/SE_ERASER の長さと揃える)
	const float STRIKE_Y        = 0.55f;	// 線の高さ(文字の高さに対する比。中ほど)
	const float STRIKE_W        = 2.0f;		// 線の太さ(px)。ペンで引いた様に輪郭より少し太く
	const float sinceChange = m_time - m_stepChangedAt;
	for (int i = lo; i < hi; ++i, cy += row)
	{
		const bool now = i == m_stepIdx;
		const TrackerRow rowState = (i < (int)m_trackerRows.size()) ? m_trackerRows[i] : TrackerRow{};
		// 線の長さ 0..1: 切り替わってからの経過 p を ease-out(最初速く最後ゆっくり=ペンの勢い)で曲げる
		float p = fminf((m_time - rowState.changedAt) / STRIKE_ANIM_SEC, 1.0f);
		p = 1.0f - (1.0f - p) * (1.0f - p);
		const float strike = rowState.completed ? p : 1.0f - p;

		// 色も線の進み具合に合わせて「未」のインク→「済」の薄れたインクへ
		ImU32 col = now ? INK_NOW : LerpColor(INK_PENDING, INK_DONE, strike);
		const float px = disp.y * TEXT_RATIO;
		ImVec2 dot(x + r, cy + px * 0.5f);

		if (now)
		{
			float pulse = 1.0f;
			if (sinceChange < PULSE_SEC) pulse = Lerp::Linear(PULSE_MIN, 1.0f, 0.5f + 0.5f * cosf(sinceChange * PULSE_FREQ));	// 変わった直後だけ明滅
			col = (col & 0x00FFFFFF) | ((ImU32)(255 * pulse) << IM_COL32_A_SHIFT);
			dl->AddCircleFilled(dot, r * NOW_DOT_SCALE, col);
		}
		else if (strike > 0.5f) dl->AddCircleFilled(dot, r, col);			// 済=塗り
		else                    dl->AddCircle(dot, r, col, 0, LINE_W);		// 未=輪だけ

		const char* label = m_recipe->steps[i].label;
		ImVec2 tp(x + r * 2.0f * NOW_DOT_SCALE + disp.y * TEXT_GAP_RATIO, cy);
		dl->AddText(JP(px), px, tp, col, label);
		if (now)	// 工程の札の飛び先 = 今の工程名の中心
		{
			const ImVec2 ls = JP(px)->CalcTextSizeA(px, FLT_MAX, 0.0f, label);
			m_trackerNowPos = XMFLOAT2(tp.x + ls.x * 0.5f, tp.y + ls.y * 0.5f);
		}
		if (!now && strike > 0.0f)	// 取り消し線(左から strike の割合だけ)
		{
			ImVec2 ts = JP(px)->CalcTextSizeA(px, FLT_MAX, 0.0f, label);
			float ly = tp.y + ts.y * STRIKE_Y;
			dl->AddLine(ImVec2(tp.x, ly), ImVec2(tp.x + ts.x * strike, ly), INK_DONE, STRIKE_W);
		}

		if (!now) continue;
		// 今の工程の下に進捗バー(表/裏 or 刃)。後ろの工程はその分だけ下へずらす
		for (int k = 0; k < nSub; ++k)
		{
			cy += subRow;
			float spx = disp.y * SUB_TEXT_RATIO;
			ImVec2 sp(tp.x, cy + (row - subRow));
			ImU32  sc = subs[k].active ? INK_NOW : BAR_IDLE_COL;
			dl->AddText(JP(spx), spx, sp, sc, subs[k].name);
			// 今作業している面の左に ▶(2026-10-22 試遊「表と裏が分からない」)。裏返すと ▶ も次の行へ移る。
			//   工程の ●/○ と形を変える=「もう1つ工程がある」と読まれない。面が2つある工程(鍛造/研ぎ)だけ。
			//   左へ引いて元の位置へ戻る動きをずっと繰り返す=動く物に目が行く(ユーザー要望)。
			if (nSub >= ForgingSim::NSIDES && subs[k].active)
			{
				const float ARROW_X       = 0.85f;	// ▶ の左端(動いていない時): 文字の左へ文字の高さのこの割合
				const float ARROW_W       = 0.55f;	// ▶ の幅(文字の高さに対する比)
				const float ARROW_H       = 0.30f;	// ▶ の高さの半分(同)
				const float ARROW_BOB     = 0.45f;	// 左へ引く距離(文字の高さに対する比)
				const float ARROW_BOB_SEC = 0.9f;	// 左へ引いて戻るまでの1往復の秒
				const float phase = m_time * XM_2PI / ARROW_BOB_SEC;
				const float pull  = 0.5f - 0.5f * cosf(phase);	// 0(元の位置) → 1(一番左) → 0。両端で緩やかに折り返す
				const float x0 = sp.x - spx * (ARROW_X + ARROW_BOB * pull), cyA = sp.y + spx * 0.5f;
				dl->AddTriangleFilled(ImVec2(x0, cyA - spx * ARROW_H), ImVec2(x0 + spx * ARROW_W, cyA), ImVec2(x0, cyA + spx * ARROW_H), sc);
			}
			float bx0 = sp.x + spx + disp.y * BAR_GAP_RATIO, bx1 = bx0 + disp.x * BAR_W_RATIO;
			float bh  = disp.y * BAR_H_RATIO, by = sp.y + (spx - bh) * 0.5f;
			if (!subs[k].segmented)	// 1本の棒(焼入れ)
			{
				dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx1, by + bh), BAR_BG_COL);
				dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx0 + (bx1 - bx0) * subs[k].prog, by + bh), sc);
				dl->AddRect(ImVec2(bx0, by), ImVec2(bx1, by + bh), BAR_EDGE_COL, 0.0f, 0, BAR_EDGE_W);
				continue;
			}
			// 区域ごとの格子(鍛造/研ぎ): 格子 c = 画面で左から c 番目の区域。その区域の進みだけ埋まる。
			const int   NCELL = ForgingSim::NSEG;
			const float CELL_GAP_RATIO = 0.18f;	// 格子の間の隙間(格子1つの幅に対する比)
			const float cw  = (bx1 - bx0) / NCELL;
			const float gap = cw * CELL_GAP_RATIO;
			const bool  mirrored = SegLowEndOnRight();	// 区域 0(刃の長手の小さい端)が画面の右にある → 格子を左右反転
			for (int c = 0; c < NCELL; ++c)
			{
				const float x0 = bx0 + cw * c + gap * 0.5f, x1 = bx0 + cw * (c + 1) - gap * 0.5f;
				const float fill = subs[k].seg[mirrored ? NCELL - 1 - c : c];
				// 済んだ区域は緑(2026-10-26 ユーザー要望: 「ここはもう加工しなくてよい」と一目で分かる様に)。
				//   済んでいない区域は 9 割で止めてあるので、fill が 1 = 済。
				const ImU32 fillCol = (fill >= 1.0f) ? SEG_DONE_COL : sc;
				dl->AddRectFilled(ImVec2(x0, by), ImVec2(x1, by + bh), BAR_BG_COL);
				if (fill > 0.0f) dl->AddRectFilled(ImVec2(x0, by), ImVec2(x0 + (x1 - x0) * fill, by + bh), fillCol);
				dl->AddRect(ImVec2(x0, by), ImVec2(x1, by + bh), BAR_EDGE_COL, 0.0f, 0, BAR_EDGE_W);
			}
		}
	}
}

//--- 状況から「今何をするか」と「どこへ向かうか」を決める(コンテキストヒント)。
//    工程(配方)は大きな段階しか持たない: 鍛造の工程は両面が仕上がるまで続き、その間に
//    「冷めたので炉へ→熱くなったら金床へ戻る」「片面が終わったので裏返す」が何度も起きる。
//    それらは工程を増やさず(配方=データは不変)、ここで温度/鉄の在り処/面の進捗を見て言い分ける。
//    上から順に、より緊急な状況を先に見る(冷えて叩けない > 裏返し > 工程の基本文)。
//    閾値は既存の物(COLD_LIMIT=冷打になる温度 / IDEAL_MIN=適温帯の下限 / QUENCH_MIN_TEMP)を使う=判定とズレない。
const char* SceneForge::GuideForStep(Station& goal) const
{
	const StepSetting& st = CurrentStep();
	const float heat = m_forging.Heat();
	const bool  inFire = !m_carrying && m_workAt == Station::Hearth;	// 鉄が炉の中に置いてある
	goal = StepStation(st.type);

	// 温度の閾値は工程リスト(RowCompleted)と同じ ReadyTemp/MinWorkTemp を使う=案内文と取り消し線が食い違わない。
	switch (st.type)
	{
	case StepName::Forge:
		if (inFire)
		{
			if (heat < ReadyTemp(st.type)) { goal = Station::Hearth; return (const char*)u8"炉で、赤くなるまで熱する"; }
			// 緑帯に入った: 叩けるが、もっと熱い方が長く叩ける → もう少し待たせる(取り出すかは玩家の自由。行き先はまだ炉)
			if (heat < FORGE_FULL_TEMP) { goal = Station::Hearth; return (const char*)u8"叩ける温度になった。もっと熱いほど多く叩ける。もう少し待とう"; }
			goal = Station::Anvil;
			return (const char*)u8"十分に熱くなった。金床へ運ぶ";
		}
		if (heat < MinWorkTemp(st.type)) { goal = Station::Hearth; return (const char*)u8"鉄が冷めた。炉で熱し直す"; }
		if (m_forging.SideDone(m_forging.Side()) && !m_forging.BothSidesDone())
			return (const char*)u8"この面は仕上がった。{Flip}長押しで裏返す";
		return st.instruction;

	case StepName::Grind:
	{
		// 「Fキーで裏返す」は、今研いでいる面が仕上がっていて、もう片方が残っている時だけ(鍛造と同じ判断)。
		//   裏返した後(今の面がまだ)は普段の案内に戻る=文が変わるので案内は淡出→淡入する(2026-10-07: 裏返しても消えなかった)。
		const float DONE = 1.0f;
		const int  side = GrindSide();
		const bool thisDone  = m_forging.SharpProgress(side)     >= DONE;
		const bool otherDone = m_forging.SharpProgress(1 - side) >= DONE;
		if (thisDone && !otherDone) return (const char*)u8"この面の刃は仕上がった。{Flip}長押しで裏返す";
		return st.instruction;
	}

	case StepName::Quench:
		// 淬火の動画が始まったら(刃を立て始めた後)、水で冷えていくのは正しい=温度の注意は出さない
		if (QuenchStirring()) { goal = Station::Trough; return (const char*)u8"刃を上下に揺すって、蒸気の膜を破る"; }	// 揺する段階(マウス上下)
		if (m_quenchTurn > 0.0f) { goal = Station::Trough; return st.instruction; }
		if (inFire)
		{
			if (heat < ReadyTemp(st.type)) { goal = Station::Hearth; return (const char*)u8"炉で、明るい橙色になるまで熱する"; }
			goal = Station::Trough;
			return (const char*)u8"十分に熱くなった。水槽へ運ぶ";
		}
		if (heat < MinWorkTemp(st.type)) { goal = Station::Hearth; return (const char*)u8"刃が冷めた。炉で熱し直してから水へ"; }
		if (heat > QUENCH_MAX_TEMP) return (const char*)u8"熱すぎる。赤い所から外れるまで少し冷ます";	// 窓の上限(行き先は水槽のまま)
		return st.instruction;

	case StepName::TestCut:
		// 藁人形の前に立つまでは「剣ができた → 藁人形の所へ」だけ。斬り方(長押しで構える…)は藁人形の前で出す
		//   (2026-12-10 ユーザー: 遠くで操作の説明まで並べると説明書きの様で不自然だった)
		if (m_walkMode || m_station != Station::TestCut)
			return (const char*)u8"剣が完成した。藁人形の所へ行って、試し切りをしよう";
		return st.instruction;

	default:
		return st.instruction;
	}
}

//--- 案内文 = 工程の文。ただし見習いで、行き先の工位にいない間は「どのボタンで、どこへ」に替える。
//    2026-12-16 ユーザー: 審査員が鍛造の後、{Interact}で金床を離れると分からず止まった → 見習いは最後まで案内を止めない。
//    工程の文(「鉄が冷めた」等の理由)は工程リストと温度ゲージでも分かるので、ここでは「次に押すボタン」を優先する。
const char* SceneForge::GuideFor(Station& goal) const
{
	const char* text = GuideForStep(goal);
	if (!GuideNeverStops() || Transitioning()) return text;	// 工位⇔歩きの移動中は文を変えない(ちらつかない)
	const char* hint = MoveHint(goal);
	return hint ? hint : text;
}

//--- 行き先の工位にいない時の一文。工位ごとに固定の文 = ポインタが変わらない(UpdateGuide が「文が変わった」をポインタで見る)。
//    3つの場面:
//      工位にいて、鉄がここにある → {Interact}で掴んで持って出る(Interact の実際の動き = BeginExitStation + m_gripAfterExit)
//      工位にいて、鉄はここに無い → {Interact}で離れる
//      歩いている → ▼の工位へ行き {Interact}(鉄を持っていれば置く)
const char* SceneForge::MoveHint(Station goal) const
{
	const char* name = StationName(goal);
	if (!name[0]) return nullptr;
	enum Form { TAKE_IRON, LEAVE, WALK_CARRY, WALK, FORM_COUNT };
	static const Station STATIONS[] = { Station::Anvil, Station::Hearth, Station::Grindstone, Station::Trough, Station::TestCut };
	static const int STATION_COUNT = (int)(sizeof(STATIONS) / sizeof(STATIONS[0]));
	static std::string table[FORM_COUNT][STATION_COUNT];
	static bool built = false;
	if (!built)
	{
		for (int i = 0; i < STATION_COUNT; ++i)
		{
			const std::string n = StationName(STATIONS[i]);
			table[TAKE_IRON][i]  = (const char*)u8"{Interact}で鉄を掴み、" + n + (const char*)u8"へ運ぶ";
			table[LEAVE][i]      = (const char*)u8"{Interact}で離れ、" + n + (const char*)u8"へ向かう";
			table[WALK_CARRY][i] = (const char*)u8"▼の" + n + (const char*)u8"へ行き、{Interact}で鉄を置く";
			table[WALK][i]       = (const char*)u8"▼の" + n + (const char*)u8"へ行き、{Interact}で使う";
		}
		built = true;
	}
	int idx = -1;
	for (int i = 0; i < STATION_COUNT; ++i) if (STATIONS[i] == goal) idx = i;
	if (idx < 0) return nullptr;

	Form form;
	if (m_walkMode)                 form = m_carrying ? WALK_CARRY : WALK;
	else if (m_station == goal)     return nullptr;	// もう行き先にいる = 工程の文のまま
	else                            form = (m_workAt == m_station && !m_carrying && m_station != Station::TestCut) ? TAKE_IRON : LEAVE;	// Interact の takeIron と同じ条件
	return table[form][idx].c_str();
}

//--- 毎フレーム: 案内文と行き先を更新。文が変わった時だけ時刻を記録(淡入のきっかけ)。
//    文言は文字列リテラル(静的)なのでポインタ比較で「変わったか」が分かる。
void SceneForge::UpdateGuide()
{
	Station goal;
	const char* text = GuideFor(goal);
	m_guideGoal = goal;
	if (text != m_guideText) { m_guideText = text; m_guideChangedAt = m_time; }
	UpdateTracker();
}

//--- 加熱が「済」になる温度 = 次の工程を始めるのに十分な熱さ。
//    鍛造: 温度ゲージの緑帯(適温)に入った所 / 焼入れ: 炉で十分に熱い(FORGE_FULL_TEMP = 加熱工程の完了条件と同じ)。
float SceneForge::ReadyTemp(StepName next) const
{
	switch (next)
	{
	case StepName::Forge:  return IDEAL_MIN + FORGE_READY_MARGIN;	// 緑帯に少し入った所(下の MinWorkTemp との幅=ヒステリシス)
	case StepName::Quench: return FORGE_FULL_TEMP;
	default:               return FORGE_FULL_TEMP;
	}
}

//--- 加熱が「済」でなくなる温度 = 次の工程がもうできない冷たさ。
//    鍛造: 緑帯の下端(IDEAL_MIN。これ未満の打撃は有効でない) / 焼入れ: 焼きが入らない温度(QUENCH_MIN_TEMP)。
//    ReadyTemp より低い=「済になる温度」と「済でなくなる温度」の間に幅がある(ヒステリシス)。
//    1つの閾値だと、その前後で温度が揺れた時に取り消し線が毎フレーム付いたり消えたりしてしまう。
float SceneForge::MinWorkTemp(StepName next) const
{
	switch (next)
	{
	case StepName::Forge:  return IDEAL_MIN;
	case StepName::Quench: return QUENCH_MIN_TEMP;
	default:               return 0.0f;
	}
}

//--- i 行目は今「済」か。
//    今の工程/まだの工程 → 済でない。過ぎた工程 → 済(形や刃は戻らない)。
//    ただし「加熱」の行で、その加熱が準備した工程(=すぐ次の行)が今進行中なら、温度で生きている:
//      済だった → MinWorkTemp を下回ったら済でなくなる / 済でなかった → ReadyTemp に達したら済。
//    次の工程が終われば温度はもう関係ないので、以後は普通に済のまま(例: 研ぎは冷えていてよい)。
bool SceneForge::RowCompleted(int i, bool wasCompleted) const
{
	if (!m_recipe || i >= m_stepIdx) return false;
	const std::vector<StepSetting>& steps = m_recipe->steps;
	if (steps[i].type == StepName::Heat && i + 1 == m_stepIdx)
	{
		const StepName next = steps[i + 1].type;
		const float heat = m_forging.Heat();
		return wasCompleted ? heat >= MinWorkTemp(next) : heat >= ReadyTemp(next);
	}
	return true;
}

//--- 各行の completed を判定し、前フレームと違えば(エッジ検出)切り替わった時刻を記録する。
//    描画側(DrawStepTracker)はこの時刻からの経過で取り消し線を伸ばす/縮める。
void SceneForge::UpdateTracker()
{
	if (!m_recipe) return;
	const int n = (int)m_recipe->steps.size();
	if ((int)m_trackerRows.size() != n) m_trackerRows.assign(n, TrackerRow{});
	// 同じフレームで複数の行が切り替わる事がある(工程が進んだ瞬間など)。音は種類ごとに1回だけ鳴らす。
	// 工程リストが画面に出ていない間(タイトル→金床の導入カメラ中)は、済の状態だけ合わせて音もアニメも出さない。
	//   開始時は鉄が熱い(START_HEAT)ので最初の「加熱」は1フレーム目で自動で済になる。玩家がした事ではなく、
	//   リストも見えていないのに鉛筆の音だけが鳴った(2026-10-16 F5)。リストが出た時には線が引き終わっている。
	const bool silent = !PlayHudVisible();
	bool struck = false, erased = false;
	for (int i = 0; i < n; ++i)
	{
		TrackerRow& row = m_trackerRows[i];
		const bool now = RowCompleted(i, row.completed);
		if (now != row.completed)
		{
			row.completed = now;
			if (silent) { row.changedAt = TrackerRow{}.changedAt; continue; }	// 既定(ずっと前)=線は引き終わった状態
			row.changedAt = m_time;
			(now ? struck : erased) = true;
		}
	}
	const float PENCIL_VOLUME = 0.8f;	// 線を引く音
	const float ERASER_VOLUME = 1.0f;	// 線を消す音(素材の平均音量が鉛筆より約7dB小さいので最大に)
	if (struck) Audio::Play(Audio::SE_PENCIL, PENCIL_VOLUME);
	if (erased) Audio::Play(Audio::SE_ERASER, ERASER_VOLUME);
}

//--- 走動中に「次に向かう点」を決める。鉄は瞬間移動しない設計なので、行き先は鉄の在り処で変わる:
//      鉄を手に持っている / 鉄が既に行き先の工位にある → 行き先の工位へ
//      鉄が別の所に置いてある                          → まず鉄を取りに行く
//    行き先は UpdateGuide が状況で決めた物(例: 鍛造中でも冷めていれば炉)。
//    工位で作業中(走動でない)/視点の移動中は出さない。
bool SceneForge::GuideTarget(XMFLOAT3& pos, const char*& label)
{
	if (m_state != GAME_PLAY || !m_walkMode || Transitioning() || SequencePlaying()) return false;
	const Station goal = m_guideGoal;
	if (!m_carrying && m_workAt != goal)
	{
		pos   = StationBase(m_workAt);
		label = (const char*)u8"鉄を取る";
		return true;
	}
	pos = StationBase(goal);
	label = StationName(goal);
	return true;
}

const char* SceneForge::StationName(Station s)
{
	switch (s)
	{
	case Station::Anvil:      return (const char*)u8"金床";
	case Station::Hearth:     return (const char*)u8"炉";
	case Station::Grindstone: return (const char*)u8"砥石";
	case Station::Trough:     return (const char*)u8"水槽";
	case Station::TestCut:    return (const char*)u8"藁人形";
	}
	return "";
}

//--- 工程の札の文を作る: 「<済んだ工程> 完了 → 次：<次の工程>（<工位>へ）」。工程名と工位は配方(データ)から=換武器でも合う。
void SceneForge::ShowStepBanner(int prevIdx)
{
	if (!m_recipe || !PlayHudVisible()) return;	// 導入カメラ中(最初の加熱が自動で済む)は出さない
	const int n = (int)m_recipe->steps.size();
	if (prevIdx < 0 || prevIdx >= n || m_stepIdx < 0 || m_stepIdx >= n) return;
	const StepSetting& next = m_recipe->steps[m_stepIdx];
	m_bannerText  = m_recipe->steps[prevIdx].label;
	m_bannerText += (const char*)u8" 完了　→　次：";
	m_bannerText += next.label;
	m_bannerText += (const char*)u8"（";
	m_bannerText += StationName(StepStation(next.type));
	m_bannerText += (const char*)u8"へ）";
	m_bannerAt = m_time;
	m_trackerPopUntil = m_time + BANNER_IN_SEC + BANNER_HOLD_SEC + BANNER_FLY_SEC + TRACKER_POP_SEC;	// 札が飛び込む工程リストを出しておく
	Audio::Play(Audio::SE_NEXT_STEP, BANNER_SE_VOLUME);
}

//--- 札: 出る(淡入+少し大きく) → 中央に留まる → 工程リストの「今」の行へ縮みながら飛んで消える。
//    飛ぶ先は工程リストが毎フレーム書く m_trackerNowPos=工程リストの位置や大きさを変えても追従する。
void SceneForge::DrawStepBanner()
{
	const float t = m_time - m_bannerAt;
	const float total = BANNER_IN_SEC + BANNER_HOLD_SEC + BANNER_FLY_SEC;
	if (t < 0.0f || t >= total || m_bannerText.empty()) return;
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImFont* jp = DebugUI::FontJP();
	const ImVec2 home(disp.x * 0.5f, disp.y * BANNER_Y_RATIO);
	ImVec2 c = home;
	float scale = 1.0f, alpha = 1.0f;
	if (t < BANNER_IN_SEC)
	{
		const float p = t / BANNER_IN_SEC;
		alpha = p;
		scale = Lerp::Linear(BANNER_IN_SCALE, 1.0f, 1.0f - (1.0f - p) * (1.0f - p));	// ease-out
	}
	else if (t >= BANNER_IN_SEC + BANNER_HOLD_SEC)
	{
		const float p = (t - BANNER_IN_SEC - BANNER_HOLD_SEC) / BANNER_FLY_SEC;
		const float e = p * p;	// ease-in: ゆっくり離れて、吸い込まれる様に速く
		c = ImVec2(Lerp::Linear(home.x, m_trackerNowPos.x, e), Lerp::Linear(home.y, m_trackerNowPos.y, e));
		scale = Lerp::Linear(1.0f, BANNER_END_SCALE, e);
		alpha = 1.0f - e;
	}
	DrawTextOnStripAt(m_uiStrip.get(), m_bannerText.c_str(), c, jp->FontSize * BANNER_TEXT_SCALE * scale, jp, alpha);
}

//--- 光らせる工位 = 目印(▼)と同じ行き先(鉄を取りに行く時は鉄の在る工位)。目印が無い時(工位の中・移動中)と、近づいた時は消す。
void SceneForge::UpdateStationHighlight(float dt)
{
	XMFLOAT3 target; const char* label = nullptr;
	bool on = GuideTarget(target, label);
	if (on)
	{
		m_hiStation = (!m_carrying && m_workAt != m_guideGoal) ? m_workAt : m_guideGoal;
		const XMFLOAT3 foot = m_player.GetPosition();
		const float dx = target.x - foot.x, dz = target.z - foot.z;
		if (dx * dx + dz * dz < STATION_HI_NEAR * STATION_HI_NEAR) on = false;	// 着いた=もう指さない
	}
	m_hiAlpha = Lerp::Damp(m_hiAlpha, on ? 1.0f : 0.0f, on ? STATION_HI_IN : STATION_HI_OUT, dt);
}

float SceneForge::StationHighlight(const std::string& propKey) const
{
	const float MIN_VISIBLE = 0.001f;
	if (m_state != GAME_PLAY || m_hiAlpha < MIN_VISIBLE || m_capturingProbe) return 0.0f;	// 遊んでいる時だけ。反射の写真には写さない(光が焼き付く)
	if (m_shotMode != ShotMode::Normal) return 0.0f;	// 撮影モード: 行き先の工位を光らせる案内も UI の一部=隠す
	const char* key = StationPropKey(m_hiStation);
	if (!key || propKey != key) return 0.0f;
	const float pulse = Lerp::Linear(STATION_HI_PULSE_MIN, 1.0f, 0.5f + 0.5f * sinf(m_time * STATION_HI_PULSE_HZ * XM_2PI));
	return m_hiAlpha * pulse;
}

//--- 工程リストの区域の格子を画面の刃と同じ左右に並べる為: 区域 0 の端(刃のローカル長軸の最小)が、反対の端より画面の右にあるか。
//    刃の両端をビュー空間へ運び、透視の画面上の横位置 x/z で比べる(CPU 側は転置しない行列 GetView(false))。
//    刃が無い・端がカメラの後ろにある時は false(既定の並び)。
bool SceneForge::SegLowEndOnRight()
{
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!m_wpOk || !cam) return false;
	const int la = AimSystem::LongAxis(m_wpMin, m_wpMax);
	XMFLOAT3 lo((m_wpMin.x + m_wpMax.x) * 0.5f, (m_wpMin.y + m_wpMax.y) * 0.5f, (m_wpMin.z + m_wpMax.z) * 0.5f), hi = lo;
	(&lo.x)[la] = (&m_wpMin.x)[la];
	(&hi.x)[la] = (&m_wpMax.x)[la];
	XMFLOAT4X4 v4 = cam->GetView(false);
	const XMMATRIX toView = WeaponWorld() * XMLoadFloat4x4(&v4);
	XMFLOAT3 a, b;
	XMStoreFloat3(&a, XMVector3TransformCoord(XMLoadFloat3(&lo), toView));
	XMStoreFloat3(&b, XMVector3TransformCoord(XMLoadFloat3(&hi), toView));
	const float NEAR_Z = 0.05f;	// これより手前(カメラ側)は比べない
	if (a.z <= NEAR_Z || b.z <= NEAR_Z) return false;
	return a.x / a.z > b.x / b.z;
}

//--- 目印(オブジェクティブマーカー)。行き先が画面内なら真上に▼、画面外(後ろ含む)なら画面端に矢印。
//    「E」提示が出ている間は目印を薄くする(同じ物に2つ重ねない)。
//    CPU 側の投影は転置しない行列(GetView(false)/GetProj(false))=DrawInteractPrompt と同じ規約。
void SceneForge::DrawObjectiveMarker()
{
	XMFLOAT3 target; const char* label = "";
	if (!GuideTarget(target, label)) return;
	CameraBase* cam = GetObj<CameraBase>("Camera");
	if (!cam) return;

	const float LIFT        = 0.35f;	// 作業点からどれだけ上に出すか(ワールド単位)。物に重ならない様に
	const float BOB_AMP     = 0.008f;	// 上下にゆっくり揺らす振幅(画面高さ比)=目に留まる
	const float BOB_FREQ    = 3.0f;		// 揺れの速さ(rad/秒)
	const float SIZE_RATIO  = 0.016f;	// ▼/矢印の大きさ(画面高さ比)
	const float LABEL_RATIO = 0.026f;	// 行き先名の文字の高さ
	const float EDGE_RATIO  = 0.07f;	// 画面外の時、画面端からどれだけ内側に置くか
	const float NEAR_Z      = 0.05f;	// これより手前(カメラ側)は「画面外」扱い
	const float TRI_H       = 1.2f;		// ▼の高さ(大きさ s の何倍)
	const float LABEL_GAP   = 0.004f;	// ▼と行き先名の間(画面高さ比)
	const float ARROW_TIP   = 1.4f;		// 画面端の矢印: 先端までの長さ(s の何倍)
	const float ARROW_BACK  = 0.6f;		// 同: 根元までの長さ(s の何倍)
	const float ARROW_LABEL = 2.5f;		// 同: 文字を矢印から内側へずらす量(s の何倍)
	const float BLINK_MIN   = 0.15f;	// 点滅の一番淡い時の濃さ(0..1)
	float alpha = 1.0f - m_promptAlpha;	// E 提示と入れ替わりに消える
	// 同じ行き先へ WALK_BLINK_AFTER 秒着かなければ、▼と名前を一緒に点滅させる(迷っている人に気付かせる。2026-10-12 ユーザー決定)
	if (m_walkGoalTime >= WALK_BLINK_AFTER)
		alpha *= Lerp::Linear(BLINK_MIN, 1.0f, 0.5f + 0.5f * cosf((m_walkGoalTime - WALK_BLINK_AFTER) * WALK_BLINK_HZ * XM_2PI));
	if (alpha < 0.01f) return;
	const int   a   = (int)(255 * alpha);
	const ImU32 col = IM_COL32(255, 200, 110, a);			// 炉の火の色(工程リストの「今」と同じ=同じ意味)
	const ImU32 shd = IM_COL32(0, 0, 0, (int)(160 * alpha));

	XMFLOAT4X4 v4 = cam->GetView(false), p4 = cam->GetProj(false);
	XMVECTOR vp = XMVector3TransformCoord(XMVectorSet(target.x, target.y + LIFT, target.z, 1.0f), XMLoadFloat4x4(&v4));
	XMFLOAT3 v; XMStoreFloat3(&v, vp);		// ビュー空間(+Z=前, +X=右, +Y=上)

	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = HudDrawList();
	ImFont* jp = DebugUI::FontJPFor(disp.y * LABEL_RATIO);	// 行き先名の大きさに一番近い実寸のフォント
	const float s = disp.y * SIZE_RATIO;
	const float edge = disp.y * EDGE_RATIO;

	bool onScreen = false;
	float sx = 0, sy = 0;
	if (v.z > NEAR_Z)
	{
		XMVECTOR clip = XMVector4Transform(XMVectorSet(v.x, v.y, v.z, 1.0f), XMLoadFloat4x4(&p4));
		float w = XMVectorGetW(clip);
		sx = ( XMVectorGetX(clip) / w * 0.5f + 0.5f) * disp.x;
		sy = (-XMVectorGetY(clip) / w * 0.5f + 0.5f) * disp.y;
		onScreen = sx > edge && sx < disp.x - edge && sy > edge && sy < disp.y - edge;
	}

	if (onScreen)
	{
		sy += sinf(m_time * BOB_FREQ) * disp.y * BOB_AMP;
		// ▼(先端が行き先を指す)= メニューと同じ矢印の画像を下向きに(2026-12-10。旧: 自前の三角)
		const float half = s * TRI_H * 0.5f;
		DrawMenuArrowDir(dl, ImVec2(sx + 1, sy - half + 1), half, ImVec2(0, 1), shd);
		DrawMenuArrowDir(dl, ImVec2(sx, sy - half), half, ImVec2(0, 1), col);
		float px = disp.y * LABEL_RATIO;
		ImVec2 ls = jp->CalcTextSizeA(px, FLT_MAX, 0.0f, label);
		ImVec2 lp(sx - ls.x * 0.5f, sy - s * TRI_H - ls.y - disp.y * LABEL_GAP);
		dl->AddText(jp, px, ImVec2(lp.x + 1, lp.y + 1), shd, label);
		dl->AddText(jp, px, lp, col, label);
		return;
	}

	// 画面外: ビュー空間の (x, y) の向き=画面上の向き。後ろにある時もこの向きで「どちらへ振り向けばよいか」が分かる。
	//   真後ろで向きが決まらない時は下向き(=振り返れ)にする。
	float dx = v.x, dy = -v.y;					// 画面座標は y が下向き
	float len = sqrtf(dx * dx + dy * dy);
	if (len < 1e-4f) { dx = 0.0f; dy = 1.0f; len = 1.0f; }
	dx /= len; dy /= len;
	// 画面中心から (dx,dy) 方向へ伸ばし、内側の矩形(端から edge)にぶつかる所に置く
	float hw = disp.x * 0.5f - edge, hh = disp.y * 0.5f - edge;
	float t = fminf(fabsf(dx) > 1e-4f ? hw / fabsf(dx) : FLT_MAX, fabsf(dy) > 1e-4f ? hh / fabsf(dy) : FLT_MAX);
	ImVec2 c(disp.x * 0.5f + dx * t, disp.y * 0.5f + dy * t);
	// 矢印(先端が行き先の方向)= 同じ矢印の画像を回して。先端 c+dir*TIP / 根元 c-dir*BACK の間に収める
	const float half = s * (ARROW_TIP + ARROW_BACK) * 0.5f;
	const float mid  = s * (ARROW_TIP - ARROW_BACK) * 0.5f;
	DrawMenuArrowDir(dl, ImVec2(c.x + dx * mid, c.y + dy * mid), half, ImVec2(dx, dy), col);
	float px = disp.y * LABEL_RATIO;
	ImVec2 ls = jp->CalcTextSizeA(px, FLT_MAX, 0.0f, label);
	// 文字は矢印の内側(画面中心寄り)に置く=画面からはみ出さない
	ImVec2 lp(c.x - dx * s * ARROW_LABEL - ls.x * 0.5f, c.y - dy * s * ARROW_LABEL - ls.y * 0.5f);
	dl->AddText(jp, px, ImVec2(lp.x + 1, lp.y + 1), shd, label);
	dl->AddText(jp, px, lp, col, label);
}

//--- 出来栄え 0..1: 形の一致度・打撃品質の平均・淬火の出来(膜を早く破ったか)・焼き戻しの色を重み合成する。
//    誤打(冷打/過熱/完成済みを叩く)は品質0の打撃として平均を下げる=罰でなく「腕前」として自然に効く。
float SceneForge::GradeScore() const
{
	// 打撃品質の平均(1打も打たずに淬火した場合は0扱い=除算回避)。
	float qAvg = (m_strikeCount > 0) ? (m_qualitySum / (float)m_strikeCount) : 0.0f;
	float s = GRADE_W_MATCH * m_match + GRADE_W_QUALITY * qAvg + GRADE_W_QUENCH * QuenchScore() + GRADE_W_TEMPER * TemperScore();
	if (s < 0.0f) s = 0.0f;
	if (s > 1.0f) s = 1.0f;
	return s;
}

//--- 鍛造の工程だけの出来: 形の一致度と打撃品質を、出来栄えと同じ重みの比で混ぜる(結算の「鍛造」の行)。
float SceneForge::ForgeScore() const
{
	const float qAvg = (m_strikeCount > 0) ? (m_qualitySum / (float)m_strikeCount) : 0.0f;
	const float s = (GRADE_W_MATCH * m_match + GRADE_W_QUALITY * qAvg) / (GRADE_W_MATCH + GRADE_W_QUALITY);
	return fminf(fmaxf(s, 0.0f), 1.0f);	// 冷打の負の品質(QUALITY_COLD_HIT)で 0 を割り得る → 出来栄えと同じく 0..1 に収める
}

//--- 出来栄えを S/A/B/C に量子化(閾値は header の GRADE_*)。
char SceneForge::GradeLetter() const
{
	return LetterOf(GradeScore());
}

char SceneForge::LetterOf(float s) const
{
	if (s >= GRADE_S) return 'S';
	if (s >= GRADE_A) return 'A';
	if (s >= GRADE_B) return 'B';
	return 'C';
}

//--- 結算の画面(2026-11-09 方向C)。3D の鏡頭・時間軸・音は ResultStage.cpp。ここは文字だけ:
//    右の羊皮紙に工程ごとの「名前 / 時間 / 評価」を1行ずつ書く → 称号(英文の手書き体)を叩き付ける → キー待ちの案内。
//    最初は黒から淡入(剣と鏡頭が試し切りの場所から金床へ跳ぶのを見せない)。
//    紙の上の文字は「濃いインク・影なし」(黒い影は紙の上で文字を濁らせる)。
void SceneForge::DrawResultUI()
{
	ImFont* title = DebugUI::FontTitle();
	ImFont* body  = DebugUI::FontBody();
	ImDrawList* dl = HudDrawList();
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	const float t = m_resultTime;
	auto clamp01 = [](float v) { return fminf(fmaxf(v, 0.0f), 1.0f); };
	auto withAlpha = [](ImU32 c, float a) { return (c & ~IM_COL32_A_MASK) | ((ImU32)(((c >> IM_COL32_A_SHIFT) & 0xFF) * a) << IM_COL32_A_SHIFT); };

	// --- 羊皮紙のカード(右側。工程リスト・一時停止メニューと同じ飾り枠。左には剣が見える
	//     = ResultStage.cpp の鏡頭が剣を左へ寄せる)。2026-11-09 F5: 横長の巻物の画像は右へはみ出し、剣も隠した ---
	const float CARD_LEFT = 0.58f, CARD_RIGHT = 0.94f, CARD_TOP = 0.30f;	// 画面比。下端は行数で決まる
	const float ROW_H = 0.05f;			// 1行の高さ(画面の高さ比)。行数に依らず一定(2026-11-09 F5: 行で割ると1行だけの時に文字が巨大化した)
	const float CARD_CORNER = 0.07f;	// 飾り枠の隅の大きさ(画面の高さ比)
	const float INSET_X = 0.75f, INSET_TOP = 0.95f, INSET_BOTTOM = 0.7f;	// 文字の余白(隅の大きさに対する比。上辺は中央の飾りを避けて広め)
	const float COL_TIME  = 0.66f;	// 時間の列の右端(内側の幅に対する比)。評価は右端に揃える
	const float ROW_TEXT_K = 0.66f;	// 文字の高さ = 1行の高さ × これ
	const float RULE_W = 1.5f;		// 合計の上の線の太さ(px)
	const ImU32 INK  = IM_COL32(40, 20, 8, 255);	// 一番濃い焦茶(紙との対比を最大に)
	const ImU32 SEAL = IM_COL32(150, 25, 10, 255);	// S の評価だけ朱(印章の色)
	const int   lines   = ResultLineCount();
	const float linesAt = ResultLinesAt();
	if (t >= linesAt - RESULT_LINE_GAP && m_uiFrame)	// カードが先に置かれ、1行目はその後に書かれる
	{
		const float corner = disp.y * CARD_CORNER;
		const float rowH = disp.y * ROW_H;
		const float cardH = corner * (INSET_TOP + INSET_BOTTOM) + rowH * lines;
		const ImVec2 pa(disp.x * CARD_LEFT, disp.y * CARD_TOP), pb(disp.x * CARD_RIGHT, disp.y * CARD_TOP + cardH);
		DrawParchment(dl, m_uiFrame.get(), pa, pb, corner);
		const float x0 = pa.x + corner * INSET_X, x1 = pb.x - corner * INSET_X;
		const float y0 = pa.y + corner * INSET_TOP;
		const float px = rowH * ROW_TEXT_K;
		ImFont* jp = DebugUI::FontJPFor(px);
		ImFont* letterFont = title ? title : jp;
		const float xTime = x0 + (x1 - x0) * COL_TIME;
		auto timeText = [](float sec, char* out, size_t n) { const int s = (int)(sec + 0.5f); sprintf_s(out, n, "%d:%02d", s / 60, s % 60); };
		float total = 0.0f;
		for (const StepTime& st : m_stepTimes) total += st.total;
		int step = -1;	// 今の行が表す工程(0 秒の工程は飛ばす = ResultRowShown)
		for (int k = 0; k < lines; ++k)
		{
			const float a = clamp01((t - (linesAt + k * RESULT_LINE_GAP)) / RESULT_LINE_FADE);	// 書かれて浮かび上がる
			if (a <= 0.0f) break;
			const bool isTotal = (k == lines - 1);
			if (!isTotal) { ++step; while (step < (int)m_stepTimes.size() && !ResultRowShown(step)) ++step; }
			if (!isTotal && step >= (int)m_stepTimes.size()) break;
			const char* label = isTotal ? (const char*)u8"合計" : (m_recipe ? m_recipe->steps[step].label : "");
			char tbuf[16]; timeText(isTotal ? total : m_stepTimes[step].total, tbuf, sizeof(tbuf));
			// 評価: 点数のある工程だけ S/A/B/C、試し切りは「何太刀で両断」。他は時間だけ
			char rbuf[32] = "";
			ImFont* rFont = letterFont;
			ImU32 rCol = INK;
			if (!isTotal && m_recipe)
			{
				char letter = 0;
				switch (m_recipe->steps[step].type)
				{
				case StepName::Forge:  letter = LetterOf(ForgeScore());  break;
				case StepName::Quench: letter = LetterOf(QuenchScore()); break;
				case StepName::Temper: letter = LetterOf(TemperScore()); break;
				case StepName::TestCut:
					{ sprintf_s(rbuf, sizeof(rbuf), (const char*)u8"両断 %d/%d", m_cutRecordSevered, CUT_DUMMY_COUNT); rFont = jp; }	// 何体斬れたか(2026-11 審査会)。記録 = 本番の一太刀
					break;
				default: break;
				}
				if (letter) { sprintf_s(rbuf, sizeof(rbuf), "%c", letter); if (letter == 'S') rCol = SEAL; }
			}
			const float yMid = y0 + rowH * (k + 0.5f);
			if (isTotal) dl->AddLine(ImVec2(x0, y0 + rowH * k), ImVec2(x1, y0 + rowH * k), withAlpha(INK, a), RULE_W);
			const ImVec2 ls = jp->CalcTextSizeA(px, FLT_MAX, 0.0f, label);
			dl->AddText(jp, px, ImVec2(x0, yMid - ls.y * 0.5f), withAlpha(INK, a), label);
			const ImVec2 ts = jp->CalcTextSizeA(px, FLT_MAX, 0.0f, tbuf);
			dl->AddText(jp, px, ImVec2(xTime - ts.x, yMid - ts.y * 0.5f), withAlpha(INK, a), tbuf);
			if (rbuf[0])
			{
				const ImVec2 rs = rFont->CalcTextSizeA(px, FLT_MAX, 0.0f, rbuf);
				dl->AddText(rFont, px, ImVec2(x1 - rs.x, yMid - rs.y * 0.5f), withAlpha(rCol, a), rbuf);
			}
		}
	}

	// --- 称号: 英文の手書き体を大きい所から叩き付ける。色で等級が分かる(英語が読めない人にも) ---
	//   S = 流れる虹色 / A = 赤 / B = 青 / C = 灰白
	const float TITLE_X = 0.5f, TITLE_Y = 0.15f, TITLE_H = 0.14f;	// 画面比
	const float TITLE_SLAM_FROM = 2.4f;		// 叩き付ける前の大きさ(倍)
	const float TITLE_SLAM_BACK = 1.7f;		// ease-out-back: 少し小さく行き過ぎて戻る(着地の「ドン」)
	const float RAINBOW_SPEED = 0.35f;		// 虹色が流れる速さ(色相/秒)
	const float RAINBOW_SPAN  = 0.8f;		// 文字列の端から端までで色相がどれだけ変わるか
	const float RAINBOW_SAT = 0.55f, RAINBOW_VAL = 1.0f;
	if (t >= ResultTitleAt())
	{
		const float slam = clamp01((t - ResultTitleAt()) / RESULT_SLAM_SEC);
		const float u = slam - 1.0f;
		const float back = 1.0f + (TITLE_SLAM_BACK + 1.0f) * u * u * u + TITLE_SLAM_BACK * u * u;
		const float scale = Lerp::Linear(TITLE_SLAM_FROM, 1.0f, back);
		const float a = clamp01(slam * 2.0f);
		ImFont* sf = DebugUI::FontScript() ? DebugUI::FontScript() : title;
		const char g = GradeLetter();
		const char* name = (g == 'S') ? "Legendary" : (g == 'A') ? "Masterwork" : (g == 'B') ? "Fine" : "Common";
		const ImU32 col = (g == 'A') ? IM_COL32(200, 40, 30, 255) : (g == 'B') ? IM_COL32(70, 120, 220, 255) : IM_COL32(225, 222, 215, 255);
		const float px = disp.y * TITLE_H * scale;
		const ImVec2 sz = sf->CalcTextSizeA(px, FLT_MAX, 0.0f, name);
		float x = disp.x * TITLE_X - sz.x * 0.5f;
		const float y = disp.y * TITLE_Y - sz.y * 0.5f;
		if (g != 'S') DrawOutlinedText(dl, sf, px, x, y, withAlpha(col, a), name);
		else
		{
			// 1文字ずつ色相をずらし、時間で流す
			for (const char* c = name; *c; ++c)
			{
				const char ch[2] = { *c, 0 };
				const float hue = fmodf(m_time * RAINBOW_SPEED + (x - (disp.x * TITLE_X - sz.x * 0.5f)) / fmaxf(sz.x, 1.0f) * RAINBOW_SPAN, 1.0f);
				float r, gr, b; ImGui::ColorConvertHSVtoRGB(hue, RAINBOW_SAT, RAINBOW_VAL, r, gr, b);
				DrawOutlinedText(dl, sf, px, x, y, IM_COL32((int)(r * 255), (int)(gr * 255), (int)(b * 255), (int)(255 * a)), ch);
				x += sf->CalcTextSizeA(px, FLT_MAX, 0.0f, ch).x;
			}
		}
	}

	// 自由な試し切り(StartFreeCut)では、ここまで = 記録の札と称号だけを試し切りの画面に重ねる(2026-11-30 ユーザー:
	//   札は同じ時間で流れ続ける)。黒からの淡入・剣を回す案内・操作ガイド・クレジットは室内の演出の物
	if (m_state != GAME_RESULT) return;

	// --- 黒からの淡入(最初だけ) ---
	const float fade = 1.0f - clamp01(t / RESULT_FADE_SEC);
	if (fade > 0.0f) dl->AddRectFilled(ImVec2(0, 0), disp, IM_COL32(0, 0, 0, (int)(255 * fade)));

	// 展示の剣を回せる事の案内(剣の下。今の機器で文が変わる)
	if (ResultShowcase() >= 1.0f)
	{
		const float HINT_X = 0.28f, HINT_Y = 0.82f, HINT_H = 0.024f;	// 剣の真下(画面比)。0.88 は下端のクレジットに重なった
		const char* hint = (InputPrompts::Device() == InputDevice::KeyboardMouse) ? (const char*)u8"右クリック＋ドラッグで剣を回す"
		                                                                          : (const char*)u8"右スティックで剣を回す";
		const float hpx = disp.y * HINT_H;
		ImFont* hf = DebugUI::FontJPFor(hpx);
		const float hw = hf->CalcTextSizeA(hpx, FLT_MAX, 0.0f, hint).x;
		DrawOutlinedText(dl, hf, hpx, disp.x * HINT_X - hw * 0.5f, disp.y * HINT_Y, IM_COL32(240, 228, 205, 220), hint);
	}

	// 操作ガイド: 演出の最初から出す(2026-11-30 ユーザー: 演出を見たくない人はすぐ試し切りへ行ける)。
	//   使う = 藁人形の前で自由に試し切り / 決定 = 演出中は飛ばす、終わったらタイトルへ。黒からの淡入と一緒に現れる
	const float HINTS_Y = 0.86f;	// 画面の高さ比。下端のクレジット(0.90〜0.95)に重ならない所
	static const KeyHint RESULT_SHOW_HINTS[] = {
		{ Action::Use,     (const char*)u8"試し切りへ" },
		{ Action::Confirm, (const char*)u8"スキップ" },
	};
	static const KeyHint RESULT_DONE_HINTS[] = {
		{ Action::Use,     (const char*)u8"試し切りへ" },
		{ Action::Confirm, (const char*)u8"タイトルへ" },
	};
	const bool done = (t >= ResultEnd());
	DrawKeyHints(done ? RESULT_DONE_HINTS : RESULT_SHOW_HINTS, done ? (int)_countof(RESULT_DONE_HINTS) : (int)_countof(RESULT_SHOW_HINTS),
	             HINTS_Y, 1.0f - fade);
	// 素材のクレジット(CC BY は作者名の表示が使用条件。一覧は CREDITS.txt)。目立たない様に画面下端に小さく
	const float CREDIT_Y = 0.95f, CREDIT_SCALE = 0.45f, CREDIT_LINE_GAP = 0.025f;	// 行の間隔(下から 音 / 音楽 / モデル)
	const ImU32 CREDIT_COL = IM_COL32(200, 190, 170, 170);
	CenterText("Models: \"Medieval Combat Dummy\" CaptainHC, \"Historical Swords set\" Clint Bellanger (sketchfab.com), CC BY 4.0",
	           CREDIT_Y - 2.0f * CREDIT_LINE_GAP, CREDIT_SCALE, CREDIT_COL, body);
	CenterText("Music: \"Crusade\", \"Five Armies\" Kevin MacLeod (incompetech.com), CC BY 4.0", CREDIT_Y - CREDIT_LINE_GAP, CREDIT_SCALE, CREDIT_COL, body);
	CenterText("Sound: ZijunSANG, soundslikewillem (freesound.org, CC BY-NC 4.0), Jagadamba, Benboncan (freesound.org, CC BY 4.0)", CREDIT_Y, CREDIT_SCALE, CREDIT_COL, body);
}

//--- 羊皮紙の選択パネル(一時停止メニュー / タイトルのモード選択)。工程リストと同じ見た目。
//    項目はマウスのホバーで選び、クリックで決定(戻り値)。実行は呼び出し側の Update=描画の途中で状態を変えない。寸法は画面比。
//    ホバーで選ぶのは「マウスが動いたフレーム」だけ: 止まっている光標が項目の上にあるだけで毎フレーム選び直すと、
//    手柄/キーボードで上下に動かしても次のフレームで光標の下へ戻され、操作できなかった(2026-10-14)。
int SceneForge::DrawChoicePanel(const char* head, const char* const* labels, int n, int& sel, float centerY, bool dimBack, const int* marks,
                                const char* const* icons, const float* iconScales)
{
	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = HudDrawList();

	const ImU32 DIM_COL       = IM_COL32(0, 0, 0, 150);			// 背後の世界を暗く(止まっている事が分かる)
	const float PANEL_W_RATIO = 0.30f;							// パネルの幅(画面幅比)
	const float CORNER_RATIO  = CHOICE_CORNER_RATIO;
	const float HEAD_RATIO    = 0.040f;							// 見出しの文字の高さ
	const float ITEM_RATIO    = 0.034f;							// 項目の文字の高さ
	const float ROW_RATIO     = CHOICE_ROW_RATIO;
	const float HEAD_GAP      = CHOICE_HEAD_GAP;
	const float INSET_TOP     = CHOICE_INSET_TOP, INSET_BOTTOM = CHOICE_INSET_BOTTOM;
	const float MARK_RATIO    = 0.010f;							// 選んでいる項目の左の印(三角)の大きさ
	const float MARK_GAP      = 0.6f;							// 印と文字の間(印の大きさ比)
	const ImU32 INK_HEAD = IM_COL32( 60,  38,  22, 255);		// 工程リストと同じインク
	const ImU32 INK_ITEM = IM_COL32( 60,  42,  28, 220);
	const ImU32 INK_SEL  = IM_COL32(150,  32,  18, 255);		// 選択中 = 朱(工程リストの「今」と同じ)
	const ImU32 INK_CHECK = IM_COL32( 40, 110,  45, 255);		// 済の ✓ = 緑のインク(ユーザーの絵)
	const float CHECK_R_RATIO = 0.016f;							// 右端の ○ の半径(画面高さ比)
	const float CHECK_X_INSET = 1.4f;							// ○ の中心をパネルの右端からどれだけ内へ(隅の大きさ比)
	const float CHECK_LINE_W  = 2.5f;							// ○ と ✓ の線の太さ(px)
	// 項目の左の絵(難しさの鎚)。絵のある一覧は「絵の列 + 左揃えの文字」の表にする(2026-12-13 実機: 文字の幅で絵が左右にずれていた)
	//   絵 = 白い剪影(game-icons.net)。文字と同じインクの色を掛けて描く=羊皮紙に墨で描いた絵に見える
	const float  ICON_ROW_FRAC    = 1.0f;						// 絵の大きさ(行の高さ比)
	const float  ICON_TEXT_GAP    = 0.30f;						// 絵と文字の間(行の高さ比)

	if (dimBack) dl->AddRectFilled(ImVec2(0, 0), disp, DIM_COL);

	const float corner = disp.y * CORNER_RATIO;
	const float row    = disp.y * ROW_RATIO;
	const float panelW = disp.x * PANEL_W_RATIO;
	const float panelH = corner * INSET_TOP + row * HEAD_GAP + row * n + corner * INSET_BOTTOM;
	const ImVec2 pa((disp.x - panelW) * 0.5f, disp.y * centerY - panelH * 0.5f);
	const ImVec2 pb(pa.x + panelW, pa.y + panelH);
	DrawParchment(dl, m_uiFrame.get(), pa, pb, corner);

	const float cx = (pa.x + pb.x) * 0.5f;
	float cy = pa.y + corner * INSET_TOP;
	{
		const float px = disp.y * HEAD_RATIO;
		ImFont* f = DebugUI::FontJPFor(px);
		const ImVec2 sz = f->CalcTextSizeA(px, FLT_MAX, 0.0f, head);
		dl->AddText(f, px, ImVec2(cx - sz.x * 0.5f, cy), INK_HEAD, head);
	}
	cy += row * HEAD_GAP;

	int clicked = -1;
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	const bool   mouseMoved = MouseMovedThisFrame();
	const float  ipx   = disp.y * ITEM_RATIO;
	ImFont* f = DebugUI::FontJPFor(ipx);
	// 絵のある行は表にする: [絵の列][間][左揃えの文字]。その塊(一番長い文字で決まる幅)をパネルの中央に置く
	const float iconSize = row * ICON_ROW_FRAC;
	float iconColX = 0.0f, labelColX = 0.0f;	// 絵の中心の x / 文字の左端の x
	if (icons)
	{
		float maxLabelW = 0.0f;
		for (int i = 0; i < n; ++i)
			if (icons[i]) maxLabelW = fmaxf(maxLabelW, f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, labels[i]).x);
		const float blockW = iconSize + row * ICON_TEXT_GAP + maxLabelW;
		const float blockLeft = cx - blockW * 0.5f;
		iconColX  = blockLeft + iconSize * 0.5f;
		labelColX = blockLeft + iconSize + row * ICON_TEXT_GAP;
	}
	for (int i = 0; i < n; ++i, cy += row)
	{
		// 当たり判定 = パネルの幅いっぱい × 1行(文字の上だけでなく行のどこでも選べる)
		const ImVec2 ra(pa.x + corner * INSET_BOTTOM, cy - (row - ipx) * 0.5f), rb(pb.x - corner * INSET_BOTTOM, ra.y + row);
		const bool hover = mouse.x >= ra.x && mouse.x <= rb.x && mouse.y >= ra.y && mouse.y <= rb.y;
		if (hover && mouseMoved) sel = i;
		if (hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { sel = i; clicked = i; }

		const bool isSel = (i == sel);
		const ImVec2 sz = f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, labels[i]);
		const bool hasIcon = icons && icons[i];
		const float tx = hasIcon ? labelColX : cx - sz.x * 0.5f;	// 絵のある行 = 左揃え / それ以外 = 中央
		dl->AddText(f, ipx, ImVec2(tx, cy), isSel ? INK_SEL : INK_ITEM, labels[i]);
		float arrowRight = tx;	// 選択の矢印を置く所の右端(絵があれば絵の左)
		if (hasIcon)
		{
			std::shared_ptr<Texture> tex = TextureCache::Get(icons[i]);
			const ImVec2 c(iconColX, cy + ipx * 0.5f);	// 絵の中心(全行で同じ列。縦は文字の中央に揃える)
			const float half = iconSize * (iconScales ? iconScales[i] : 1.0f) * 0.5f;	// 身分ごとの大きさ(列の中心は同じ。矢印は列の左端のまま=行ごとに揃う)
			if (tex && tex->GetResource())
				dl->AddImage((ImTextureID)tex->GetResource(), ImVec2(c.x - half, c.y - half),
				             ImVec2(c.x + half, c.y + half), ImVec2(0, 0), ImVec2(1, 1),
				             isSel ? INK_SEL : INK_ITEM);	// 文字と同じインク(選択中は朱)
			arrowRight = c.x - iconSize * 0.5f;
		}
		if (isSel)
		{
			const float m = disp.y * MARK_RATIO, my = cy + ipx * 0.5f, mx = arrowRight - m * (1.0f + MARK_GAP);
			DrawMenuArrow(dl, ImVec2(mx, my), m, true, INK_SEL);
		}
		// 右端の印: ○ = まだ / ○に✓ = 済(課程の一覧)
		if (marks && marks[i] > 0)
		{
			const float r = disp.y * CHECK_R_RATIO;
			const ImVec2 c(pb.x - corner * CHECK_X_INSET, cy + ipx * 0.5f);
			dl->AddCircle(c, r, isSel ? INK_SEL : INK_ITEM, 0, CHECK_LINE_W);
			if (marks[i] == 2)
			{
				const ImVec2 pts[3] = { ImVec2(c.x - r * 0.55f, c.y), ImVec2(c.x - r * 0.1f, c.y + r * 0.5f), ImVec2(c.x + r * 0.9f, c.y - r * 0.8f) };	// ✓ の形(○ から右上へ少しはみ出す)
				dl->AddPolyline(pts, 3, INK_CHECK, 0, CHECK_LINE_W * 1.4f);
			}
		}
	}
	return clicked;
}

//====================================================================
//  設計者用パネル F2 = ライティング確認
//  光源を1つずつ消して「この明るさ/色はどの光から来ているか」を確かめる道具。
//  imgui の標準の窓ではなく、ゲームと同じ羊皮紙+日本語で、項目を絞って描く。
//  光の強さ(調整値)は変えない=見比べる為だけの切り替え(保存しない)。
//====================================================================
void SceneForge::DrawLightPanel()
{
	LightToggles& on = LitRender::Toggles();
	// 項目の表(データ)。recapture = 反射プローブの写真に写る光 → 切り替えたら撮り直す(反射の中だけ古い光が残らない様に)
	struct Row { const char* label; bool* flag; bool recapture; };
	const Row ROWS[] = {
		{ (const char*)u8"炉の火（直接光）",       &on.fire,         true  },
		{ (const char*)u8"太陽（直接光）",         &on.sun,          true  },
		{ (const char*)u8"環境光（部屋の拡散光）", &on.ambient,      true  },
		{ (const char*)u8"環境光の向きと色（IBL）", &on.iblDirection, false },
		{ (const char*)u8"映り込み（IBL 反射）",   &on.reflections,  false },
		{ (const char*)u8"光の筋（体積光）",       &on.volumetric,   false },
		{ (const char*)u8"目の慣れ（自動露出）",   &AutoExposure::Get().enabled, false },	// 明るい窓を見ると暗く、暗い所では明るく(瞳孔)
	};
	const int NROW = (int)_countof(ROWS);
	// まとめて切り替える型(プリセット)。値の並びは ROWS と同じ
	struct Preset { const char* label; bool values[_countof(ROWS)]; };
	const Preset PRESETS[] = {
		{ (const char*)u8"すべて点ける",   { true,  true,  true,  true,  true,  true,  true  } },
		{ (const char*)u8"太陽の光だけ",   { false, true,  false, true,  false, true,  true  } },
		{ (const char*)u8"炉の火の光だけ", { true,  false, false, true,  false, false, true  } },
	};
	const int NPRESET = (int)_countof(PRESETS);

	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = ImGui::GetForegroundDrawList();
	const float PANEL_W_RATIO = 0.30f;		// パネルの幅(画面幅比)。つまみの名前・棒・値が重ならない幅
	const float RIGHT_MARGIN  = 0.02f;		// 画面右端からの余白(画面幅比)
	const float TOP_RATIO     = 0.10f;		// パネル上端(画面高さ比)
	const float CORNER_RATIO  = 0.06f;		// 羊皮紙の隅の大きさ(画面高さ比)
	const float HEAD_RATIO    = 0.034f;		// 見出しの文字の高さ
	const float HINT_RATIO    = 0.020f;		// 操作の案内の文字の高さ
	const float ITEM_RATIO    = 0.022f;		// 項目の文字の高さ
	const float ROW_RATIO     = 0.038f;		// 1行の高さ
	const float SECTION_GAP   = 0.6f;		// 光源とプリセットの間(行の高さ比)
	const float INSET_X       = 0.9f;		// 文字の左右の余白(隅の大きさ比)
	const float INSET_TOP     = 0.8f, INSET_BOTTOM = 0.7f;	// 上下の余白(隅の大きさ比)
	const float DOT_R_RATIO   = 0.009f;		// 点灯の印(●/○)の半径(画面高さ比)
	const float DOT_LINE_W    = 2.0f;		// ○ の線の太さ(px)
	const ImU32 INK_HEAD = IM_COL32( 60,  38,  22, 255);	// 工程リストと同じインク
	const ImU32 INK_ITEM = IM_COL32( 60,  42,  28, 230);
	const ImU32 INK_OFF  = IM_COL32( 60,  42,  28, 120);	// 消している光 = 薄いインク
	const ImU32 INK_SEL  = IM_COL32(150,  32,  18, 255);	// マウスが乗っている行 = 朱
	const ImU32 INK_LINE = IM_COL32( 60,  42,  28,  90);	// 区切り線

	const float corner = disp.y * CORNER_RATIO;
	const float row    = disp.y * ROW_RATIO;
	const float panelW = disp.x * PANEL_W_RATIO;
	const float headH  = disp.y * (HEAD_RATIO + HINT_RATIO) + row * 0.5f;
	// 光の強さのつまみ(調整値そのものを変える = 保存できる)。値は CottageRender::Data() = 編集シーンのパネルと同じ所
	CottageRender::Settings& light = CottageRender::Data();
	// 値の見せ方: 数値 / 時計(time01 → 6:00 起点の時刻) / 分(秒で持つ値を分で見せる)
	enum class Show { Number, Clock, Minutes };
	struct Slider { const char* label; float* value; float minValue, maxValue; Show show; };
	const float SUN_MAX = 64.0f, FIRE_MAX = 64.0f;	// つまみの右端(編集シーンの上限 128 の半分 = 細かく合わせやすい)
	const float BEAM_DENSITY_MAX = 0.3f;			// 光の筋の濃さの右端(1m の空気が散らす割合。0.3 = 煙たい鍛冶場)
	const float DAY_SEC_MIN = 30.0f, DAY_SEC_MAX = 1200.0f;	// 一日の長さ(秒): 30秒(早送り)〜20分
	const float SEC_PER_MIN = 60.0f;
	const Slider SLIDERS[] = {
		{ (const char*)u8"時刻",         &m_sun.time01,     0.0f, 1.0f, Show::Clock },		// 動かすと太陽がそこへ跳ぶ
		{ (const char*)u8"一日の長さ",   &m_sun.dayLengthSec, DAY_SEC_MIN, DAY_SEC_MAX, Show::Minutes },
		{ (const char*)u8"太陽の強さ",   &light.sun.w,     0.0f, SUN_MAX,  Show::Number },	// 昼(真上)の強さ。朝夕・夜は時刻が弱める
		{ (const char*)u8"炉の火の強さ", &light.ambient.w, 0.0f, FIRE_MAX, Show::Number },	// ambient.w = 炉の火の強さ(CottageRender の並び)
		{ (const char*)u8"光の筋の濃さ", &VolumetricLight::Get().density, 0.0f, BEAM_DENSITY_MAX, Show::Number },	// 空気中の塵・煙の量(保存はまだしない)
	};
	const int NSLIDER = (int)_countof(SLIDERS);
	const int NEXTRA  = 2;	// 「時間を進める」+「この明るさを保存」の行
	const float panelH = corner * INSET_TOP + headH + row * NROW + row * SECTION_GAP + row * NSLIDER + row * NEXTRA
	                   + row * SECTION_GAP + row * NPRESET + corner * INSET_BOTTOM;
	const ImVec2 pa(disp.x * (1.0f - RIGHT_MARGIN) - panelW, disp.y * TOP_RATIO);
	const ImVec2 pb(pa.x + panelW, pa.y + panelH);
	DrawParchment(dl, m_uiFrame.get(), pa, pb, corner);

	const float lx = pa.x + corner * INSET_X, rx = pb.x - corner * INSET_X;
	float y = pa.y + corner * INSET_TOP;
	{
		const float px = disp.y * HEAD_RATIO;
		dl->AddText(DebugUI::FontJPFor(px), px, ImVec2(lx, y), INK_HEAD, (const char*)u8"ライティング確認");
		y += px;
		const float hp = disp.y * HINT_RATIO;
		dl->AddText(DebugUI::FontJPFor(hp), hp, ImVec2(lx, y), INK_OFF, (const char*)u8"クリック / 数字キーで切替・F2 で閉じる");
		y += hp + row * 0.5f;
	}

	const ImVec2 mouse = ImGui::GetIO().MousePos;
	const bool   click = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	const float  ipx   = disp.y * ITEM_RATIO;
	ImFont* f = DebugUI::FontJPFor(ipx);
	bool needRecapture = false;
	auto rowHit = [&](float top) { return mouse.x >= pa.x && mouse.x <= pb.x && mouse.y >= top && mouse.y < top + row; };

	// --- 光源ごとの切り替え(1〜5 キーでも) ---
	for (int i = 0; i < NROW; ++i, y += row)
	{
		const bool hover = rowHit(y);
		const bool key   = IsKeyTrigger((BYTE)('1' + i));
		if ((hover && click) || key)
		{
			*ROWS[i].flag = !*ROWS[i].flag;
			needRecapture |= ROWS[i].recapture;
		}
		const bool lit = *ROWS[i].flag;
		const float ty = y + (row - ipx) * 0.5f;
		char label[96];
		snprintf(label, sizeof(label), "%d  %s", i + 1, ROWS[i].label);
		dl->AddText(f, ipx, ImVec2(lx, ty), hover ? INK_SEL : (lit ? INK_ITEM : INK_OFF), label);
		const float r = disp.y * DOT_R_RATIO;
		const ImVec2 c(rx - r, y + row * 0.5f);
		if (lit) dl->AddCircleFilled(c, r, hover ? INK_SEL : INK_ITEM);	// ● = 点いている
		else     dl->AddCircle(c, r, hover ? INK_SEL : INK_OFF, 0, DOT_LINE_W);	// ○ = 消している
	}

	// --- 光の強さ(ドラッグ)。離した時に反射の写真を撮り直す(ドラッグ中に毎フレーム撮ると重い) ---
	y += row * SECTION_GAP * 0.5f;
	dl->AddLine(ImVec2(lx, y), ImVec2(rx, y), INK_LINE, 1.0f);
	y += row * SECTION_GAP * 0.5f;
	//   1行 = [名前 | 棒 | 値] の3列。名前の列幅は一番長い名前に合わせる(=名前・棒・値が重ならない。2026-10-17 F5)
	const float BAR_H     = 0.18f;		// 棒の太さ(行の高さ比)
	const float KNOB_R    = 0.22f;		// つまみの丸の半径(行の高さ比)
	const float COL_GAP   = 0.6f;		// 列の間(行の高さ比)
	const char* VALUE_WIDEST = "00:00";	// 値の列の幅はこの文字列で測る(一番長い表示)
	float nameW = 0.0f;
	for (const Slider& sl : SLIDERS) nameW = fmaxf(nameW, f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, sl.label).x);
	const float valueW = f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, VALUE_WIDEST).x;
	const float barL = lx + nameW + row * COL_GAP + row * KNOB_R;
	const float barR = rx - valueW - row * COL_GAP - row * KNOB_R;
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && m_lightPanelDrag >= 0)
	{
		m_lightPanelDrag = -1;
		ReflectionProbe::RequestRecapture();
	}
	for (int s = 0; s < NSLIDER; ++s, y += row)
	{
		const Slider& sl = SLIDERS[s];
		const bool hover = rowHit(y);
		if (hover && click && mouse.x >= barL - row * KNOB_R) { m_lightPanelDrag = s; m_lightPanelSaved = false; }	// 棒の上だけ(名前を押して 0 にならない様に)
		if (m_lightPanelDrag == s)
		{
			const float t = fminf(fmaxf((mouse.x - barL) / (barR - barL), 0.0f), 1.0f);
			*sl.value = sl.minValue + t * (sl.maxValue - sl.minValue);
		}
		const bool active = hover || m_lightPanelDrag == s;
		const ImU32 ink = active ? INK_SEL : INK_ITEM;
		const float ty = y + (row - ipx) * 0.5f;
		dl->AddText(f, ipx, ImVec2(lx, ty), ink, sl.label);
		char value[32];
		if (sl.show == Show::Clock)
		{
			const float h = m_sun.Hour();
			snprintf(value, sizeof(value), "%02d:%02d", (int)h, (int)((h - floorf(h)) * SEC_PER_MIN));
		}
		else if (sl.show == Show::Minutes) snprintf(value, sizeof(value), (const char*)u8"%.1f分", *sl.value / SEC_PER_MIN);
		else snprintf(value, sizeof(value), *sl.value < 1.0f ? "%.2f" : "%.1f", *sl.value);
		const float vw = f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, value).x;
		dl->AddText(f, ipx, ImVec2(rx - vw, ty), ink, value);	// 値は右揃え
		const float cy = y + row * 0.5f, bh = row * BAR_H;
		const float t  = fminf(fmaxf((*sl.value - sl.minValue) / (sl.maxValue - sl.minValue), 0.0f), 1.0f);
		const float kx = barL + (barR - barL) * t;
		dl->AddRectFilled(ImVec2(barL, cy - bh * 0.5f), ImVec2(barR, cy + bh * 0.5f), INK_LINE, bh * 0.5f);
		dl->AddRectFilled(ImVec2(barL, cy - bh * 0.5f), ImVec2(kx, cy + bh * 0.5f), ink, bh * 0.5f);
		dl->AddCircleFilled(ImVec2(kx, cy), row * KNOB_R, ink);
	}
	{	// 時間を進める / 止める(止めると今の光で見比べられる)
		const bool hover = rowHit(y);
		if (hover && click) m_sun.running = !m_sun.running;
		dl->AddText(f, ipx, ImVec2(lx, y + (row - ipx) * 0.5f), hover ? INK_SEL : INK_ITEM, (const char*)u8"時間を進める");
		const float r = disp.y * DOT_R_RATIO;
		const ImVec2 c(rx - r, y + row * 0.5f);
		if (m_sun.running) dl->AddCircleFilled(c, r, hover ? INK_SEL : INK_ITEM);
		else               dl->AddCircle(c, r, hover ? INK_SEL : INK_OFF, 0, DOT_LINE_W);
		y += row;
	}
	{
		const bool hover = rowHit(y);
		if (hover && click) m_lightPanelSaved = CottageRender::Save();	// Assets/cottage_materials.txt(編集シーンの「Save cottage look」と同じ)
		const char* text = m_lightPanelSaved ? (const char*)u8"保存しました" : (const char*)u8"この明るさを保存";
		dl->AddText(f, ipx, ImVec2(lx, y + (row - ipx) * 0.5f), hover ? INK_SEL : INK_ITEM, text);
		y += row;
	}

	// --- まとめて切り替え ---
	y += row * SECTION_GAP * 0.5f;
	dl->AddLine(ImVec2(lx, y), ImVec2(rx, y), INK_LINE, 1.0f);
	y += row * SECTION_GAP * 0.5f;
	for (int p = 0; p < NPRESET; ++p, y += row)
	{
		const bool hover = rowHit(y);
		if (hover && click)
			for (int i = 0; i < NROW; ++i)
				if (*ROWS[i].flag != PRESETS[p].values[i]) { *ROWS[i].flag = PRESETS[p].values[i]; needRecapture |= ROWS[i].recapture; }
		bool active = true;	// 今の状態がこの型と同じか(同じなら ▸ を付ける)
		for (int i = 0; i < NROW; ++i) active &= (*ROWS[i].flag == PRESETS[p].values[i]);
		const float ty = y + (row - ipx) * 0.5f;
		dl->AddText(f, ipx, ImVec2(lx, ty), hover ? INK_SEL : INK_ITEM, PRESETS[p].label);
		if (active)
		{
			const float m = disp.y * DOT_R_RATIO, my = y + row * 0.5f, mx = rx - m;
			dl->AddTriangleFilled(ImVec2(mx - m, my - m), ImVec2(mx - m, my + m), ImVec2(mx + m * 0.6f, my), INK_SEL);
		}
	}

	if (needRecapture) ReflectionProbe::RequestRecapture();	// 反射の写真も今の光で撮り直す(次のフレーム)
}

//====================================================================
//  設計者用パネル F3 = 処理の重さ(GPU 計時)
//  フレームの各段階が GPU で何ミリ秒かかったか(GpuProfiler のタイムスタンプ)。最適化は「推測でなく測定」から:
//  一番重い所(朱)から手を付け、直したらここで数字が下がったかを確かめる。見るだけなのでゲームは止めない。
//====================================================================
void SceneForge::DrawProfilerPanel()
{
	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = ImGui::GetForegroundDrawList();
	const float PANEL_W_RATIO = 0.34f;		// パネルの幅(画面幅比)
	const float LEFT_MARGIN   = 0.02f;		// 画面左端からの余白
	const float TOP_RATIO     = 0.10f;		// パネル上端
	const float CORNER_RATIO  = 0.06f;
	const float HEAD_RATIO    = 0.032f, HINT_RATIO = 0.019f, ITEM_RATIO = 0.021f, ROW_RATIO = 0.034f;
	const float INSET_X = 0.9f, INSET_TOP = 0.8f, INSET_BOTTOM = 0.7f;
	const float BAR_H   = 0.35f;			// 棒の太さ(行の高さ比)
	const float COL_GAP = 0.5f;				// 列の間(行の高さ比)
	const float FRAME_BUDGET_MS = 1000.0f / 60.0f;	// 60fps で 1 フレームに使える時間(棒の右端の目安)
	const ImU32 INK_HEAD = IM_COL32( 60,  38,  22, 255);
	const ImU32 INK_ITEM = IM_COL32( 60,  42,  28, 230);
	const ImU32 INK_HINT = IM_COL32( 60,  42,  28, 130);
	const ImU32 INK_HOT  = IM_COL32(150,  32,  18, 255);	// 一番重い段階 = 朱
	const ImU32 INK_LINE = IM_COL32( 60,  42,  28,  60);

	const std::vector<GpuProfiler::Entry>& rows = GpuProfiler::Results();
	const float corner = disp.y * CORNER_RATIO, row = disp.y * ROW_RATIO;
	const float panelW = disp.x * PANEL_W_RATIO;
	const int   nInfo  = 3;	// 「1フレーム全体」「CPU」「FPS」の行
	const float headH  = disp.y * (HEAD_RATIO + HINT_RATIO) + row * 0.5f;
	const float panelH = corner * INSET_TOP + headH + row * (nInfo + (float)rows.size()) + row * 0.5f + corner * INSET_BOTTOM;
	const ImVec2 pa(disp.x * LEFT_MARGIN, disp.y * TOP_RATIO), pb(pa.x + panelW, pa.y + panelH);
	DrawParchment(dl, m_uiFrame.get(), pa, pb, corner);

	const float lx = pa.x + corner * INSET_X, rx = pb.x - corner * INSET_X;
	float y = pa.y + corner * INSET_TOP;
	{
		const float px = disp.y * HEAD_RATIO, hp = disp.y * HINT_RATIO;
		dl->AddText(DebugUI::FontJPFor(px), px, ImVec2(lx, y), INK_HEAD, (const char*)u8"処理の重さ（GPU）");
		y += px;
		dl->AddText(DebugUI::FontJPFor(hp), hp, ImVec2(lx, y), INK_HINT, (const char*)u8"F3 で閉じる・ゲームは止まらない・数フレームの平均");
		y += hp + row * 0.5f;
	}
	const float ipx = disp.y * ITEM_RATIO;
	ImFont* f = DebugUI::FontJPFor(ipx);
	char text[96];
	// 全体
	const float frameMs = GpuProfiler::FrameMs();
	snprintf(text, sizeof(text), (const char*)u8"1フレーム全体（GPU）  %.2f ms  / 60fps の予算 %.1f ms", frameMs, FRAME_BUDGET_MS);
	dl->AddText(f, ipx, ImVec2(lx, y + (row - ipx) * 0.5f), frameMs > FRAME_BUDGET_MS ? INK_HOT : INK_ITEM, text);
	y += row;
	// CPU が描画命令を出すのに掛かった時間。GPU の合計とほぼ同じなら、GPU は CPU を「待って」いる(=CPU 側が遅い)
	snprintf(text, sizeof(text), (const char*)u8"CPU（描画命令を出す時間）  %.2f ms", GpuProfiler::CpuMs());
	dl->AddText(f, ipx, ImVec2(lx, y + (row - ipx) * 0.5f), INK_ITEM, text);
	y += row;
	snprintf(text, sizeof(text), "FPS  %.0f", ImGui::GetIO().Framerate);
	dl->AddText(f, ipx, ImVec2(lx, y + (row - ipx) * 0.5f), INK_ITEM, text);
	y += row + row * 0.25f;
	dl->AddLine(ImVec2(lx, y), ImVec2(rx, y), INK_LINE, 1.0f);
	y += row * 0.25f;

	// 段階ごと: [名前 | 棒(1フレームの予算に対する割合) | ms]。一番重い段階を朱で
	float nameW = 0.0f, maxMs = 0.0f;
	for (const GpuProfiler::Entry& e : rows) { nameW = fmaxf(nameW, f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, e.name).x); maxMs = fmaxf(maxMs, e.ms); }
	const float valueW = f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, "00.00 ms").x;
	const float barL = lx + nameW + row * COL_GAP, barR = rx - valueW - row * COL_GAP;
	for (const GpuProfiler::Entry& e : rows)
	{
		const bool hot = (e.ms == maxMs && maxMs > 0.0f);
		const ImU32 ink = hot ? INK_HOT : INK_ITEM;
		const float ty = y + (row - ipx) * 0.5f;
		dl->AddText(f, ipx, ImVec2(lx, ty), ink, e.name);
		snprintf(text, sizeof(text), "%.2f ms", e.ms);
		dl->AddText(f, ipx, ImVec2(rx - f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, text).x, ty), ink, text);
		const float cy = y + row * 0.5f, bh = row * BAR_H;
		const float t = fminf(e.ms / FRAME_BUDGET_MS, 1.0f);
		if (barR > barL)
		{
			dl->AddRectFilled(ImVec2(barL, cy - bh * 0.5f), ImVec2(barR, cy + bh * 0.5f), INK_LINE, bh * 0.5f);
			dl->AddRectFilled(ImVec2(barL, cy - bh * 0.5f), ImVec2(barL + (barR - barL) * t, cy + bh * 0.5f), ink, bh * 0.5f);
		}
		y += row;
	}
}

//--- 「レッスン完了」: 画面中央の羊皮紙に課程の名前と完了。課程の一覧と同じ見た目(羊皮紙+インク)。
void SceneForge::DrawCourseComplete()
{
	if (!m_recipe || m_courseIdx < 0 || m_courseIdx >= (int)m_recipe->courses.size()) return;
	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = HudDrawList();
	const float FADE_SEC      = 0.4f;	// 現れる速さ(秒)
	const float PANEL_W_RATIO = 0.30f, PANEL_H_RATIO = 0.26f, CORNER_RATIO = 0.085f;	// 課程の一覧と同じ隅の大きさ
	const float NAME_RATIO = 0.034f, DONE_RATIO = 0.052f;	// 課程の名前 / 「レッスン完了」の文字の高さ
	const float NAME_Y = 0.42f, DONE_Y = 0.55f;				// 文字の縦位置(パネル内の比)
	const ImU32 INK_HEAD = IM_COL32( 60,  38,  22, 255);
	const ImU32 INK_DONE = IM_COL32(150,  32,  18, 255);	// 朱(印章の色)
	const float a01 = fminf((m_time - m_courseCompleteAt) / FADE_SEC, 1.0f);
	const float pw = disp.x * PANEL_W_RATIO, ph = disp.y * PANEL_H_RATIO;
	const ImVec2 pa((disp.x - pw) * 0.5f, (disp.y - ph) * 0.5f), pb(pa.x + pw, pa.y + ph);
	DrawParchment(dl, m_uiFrame.get(), pa, pb, disp.y * CORNER_RATIO);
	auto center = [&](const char* t, float px, float yRatio, ImU32 col)
	{
		ImFont* f = DebugUI::FontJPFor(px);
		const ImVec2 sz = f->CalcTextSizeA(px, FLT_MAX, 0.0f, t);
		const ImU32 c = (col & ~IM_COL32_A_MASK) | ((ImU32)(255 * a01) << IM_COL32_A_SHIFT);
		dl->AddText(f, px, ImVec2((disp.x - sz.x) * 0.5f, pa.y + ph * yRatio - sz.y * 0.5f), c, t);
	};
	center(m_recipe->courses[m_courseIdx].label, disp.y * NAME_RATIO, NAME_Y, INK_HEAD);
	center((const char*)u8"レッスン完了", disp.y * DONE_RATIO, DONE_Y, INK_DONE);
}

//--- 設定の画面(一時停止メニューと同じ羊皮紙)。行 = 「教学アニメの速さ ◀ 1.0倍 ▶」/「震動 ◀ 100% ▶」/ 戻る。
//    速さの行を選んでいる間は、パネルの右に瞄準の指示図を今の速さで動かして見せる(変えた結果がその場で分かる)。
void SceneForge::DrawOptionsMenu()
{
	ImVec2 disp = ImGui::GetIO().DisplaySize;
	ImDrawList* dl = HudDrawList();
	const ImU32 DIM_COL       = IM_COL32(0, 0, 0, 150);
	const float PANEL_W_RATIO = 0.42f, CORNER_RATIO = 0.085f;	// 一時停止メニューより少し広い(値の列がある)
	const float HEAD_RATIO = 0.040f, ITEM_RATIO = 0.028f, ROW_RATIO = 0.052f, HEAD_GAP = 1.3f;	// 行は 9 個(2026-10-26 画面/音量を追加)= 画面に収まる行の高さ
	// 分類の見出し(2026-10-26 ユーザー: 画面と音が混ざって分かりにくい)。見出しは選べない=上下の移動は項目だけ
	const float SECTION_RATIO = 0.022f;		// 見出しの文字の高さ(画面高さ比)
	const float SECTION_ROW   = 0.040f;		// 見出し1つ分の高さ(画面高さ比)
	struct Section { OptionItem first; const char* name; };
	const Section SECTIONS[] = {
		{ OptionItem::DisplayMode, (const char*)u8"画面" },
		{ OptionItem::VolMaster,   (const char*)u8"音" },
		{ OptionItem::LessonSpeed, (const char*)u8"操作" },
	};
	const ImU32 INK_SECTION = IM_COL32(120, 70, 40, 230);	// 見出し(項目より淡い茶)
	const ImU32 INK_RULE    = IM_COL32( 60, 42, 28,  60);	// 見出しの下の細い線
	const float INSET_TOP = 0.95f, INSET_BOTTOM = 0.75f, INSET_SIDE = 0.75f;
	const float ARROW_RATIO = 0.011f;		// ◀ ▶ の大きさ(画面高さ比)
	const float VALUE_W_RATIO = 0.115f;		// ◀ と ▶ の間(値の欄)の幅(画面幅比)。「フルスクリーン」が矢印に重ならない幅(2026-10-26)
	const float PREVIEW_GAP = 0.13f;		// パネルの右端から見本の中心まで(画面幅比)
	const float PREVIEW_SCALE = 1.2f;		// 見本の大きさ(案内の図に対する倍率)
	const ImU32 INK_HEAD = IM_COL32( 60,  38,  22, 255);
	const ImU32 INK_ITEM = IM_COL32( 60,  42,  28, 220);
	const ImU32 INK_SEL  = IM_COL32(150,  32,  18, 255);
	const ImU32 INK_OFF  = IM_COL32( 60,  42,  28,  70);	// 端でこれ以上変えられない矢印(薄い)

	dl->AddRectFilled(ImVec2(0, 0), disp, DIM_COL);
	const float corner = disp.y * CORNER_RATIO, row = disp.y * ROW_RATIO;
	const int   n = (int)OptionItem::Count;
	const float secRow = disp.y * SECTION_ROW;
	const float pw = disp.x * PANEL_W_RATIO, ph = corner * INSET_TOP + row * HEAD_GAP + row * n + secRow * _countof(SECTIONS) + corner * INSET_BOTTOM;
	const ImVec2 pa((disp.x - pw) * 0.5f, (disp.y - ph) * 0.5f), pb(pa.x + pw, pa.y + ph);
	DrawParchment(dl, m_uiFrame.get(), pa, pb, corner);

	float cy = pa.y + corner * INSET_TOP;
	{
		const float px = disp.y * HEAD_RATIO;
		ImFont* f = DebugUI::FontJPFor(px);
		const char* head = (const char*)u8"設定";
		const ImVec2 sz = f->CalcTextSizeA(px, FLT_MAX, 0.0f, head);
		dl->AddText(f, px, ImVec2((pa.x + pb.x - sz.x) * 0.5f, cy), INK_HEAD, head);
	}
	cy += row * HEAD_GAP;

	const ImVec2 mouse = ImGui::GetIO().MousePos;
	const bool   click = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	const bool   mouseMoved = MouseMovedThisFrame();	// ホバーで選ぶのはマウスが動いた時だけ(DrawChoicePanel と同じ)
	const float  ipx = disp.y * ITEM_RATIO;
	ImFont* f = DebugUI::FontJPFor(ipx);
	const float xL = pa.x + corner * INSET_SIDE, xR = pb.x - corner * INSET_SIDE;
	auto hit = [&](ImVec2 a, ImVec2 b) { return mouse.x >= a.x && mouse.x <= b.x && mouse.y >= a.y && mouse.y <= b.y; };
	for (int i = 0; i < n; ++i, cy += row)
	{
		for (const Section& sec : SECTIONS)	// この項目から新しい分類が始まる → 見出し + 細い線
		{
			if ((int)sec.first != i) continue;
			const float spx = disp.y * SECTION_RATIO;
			dl->AddText(DebugUI::FontJPFor(spx), spx, ImVec2(xL, cy), INK_SECTION, sec.name);
			const float ly = cy + spx * 1.25f;
			dl->AddLine(ImVec2(xL, ly), ImVec2(xR, ly), INK_RULE, 1.0f);
			cy += secRow;
		}
		const ImVec2 ra(xL, cy - (row - ipx) * 0.5f), rb(xR, ra.y + row);
		if (hit(ra, rb) && (mouseMoved || click)) m_optionsSel = i;
		const bool isSel = (i == m_optionsSel);
		const ImU32 ink = isSel ? INK_SEL : INK_ITEM;
		// 値のある行: 名前(左)+ ◀ 値 ▶(右寄せ)。矢印はクリックでも変えられる。端では薄く(もう動かない)
		auto steppedRow = [&](const char* name, const char* value, int idx, int nStep)
		{
			dl->AddText(f, ipx, ImVec2(xL, cy), ink, name);
			const float a = disp.y * ARROW_RATIO, my = cy + ipx * 0.5f;
			const float vx1 = xR - a * 2.0f, vx0 = vx1 - disp.x * VALUE_W_RATIO;
			const ImVec2 lc(vx0 - a * 1.5f, my), rc(xR - a, my);
			const bool canL = idx > 0, canR = idx < nStep - 1;
			DrawMenuArrow(dl, lc, a, false, canL ? ink : INK_OFF);
			DrawMenuArrow(dl, rc, a, true,  canR ? ink : INK_OFF);
			const ImVec2 vs = f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, value);
			dl->AddText(f, ipx, ImVec2((vx0 + vx1 - vs.x) * 0.5f, cy), ink, value);
			if (click && hit(ImVec2(lc.x - a * 2, my - a * 2), ImVec2(lc.x + a * 2, my + a * 2))) m_optionsStep = -1;
			if (click && hit(ImVec2(rc.x - a * 2, my - a * 2), ImVec2(rc.x + a * 2, my + a * 2))) m_optionsStep = +1;
		};
		const int PERCENT = 100;
		char val[24];
		if (i == (int)OptionItem::LessonSpeed)
		{
			sprintf_s(val, sizeof(val), "%g%s", LessonSpeed(), (const char*)u8"倍");	// 0.5倍 / 1.25倍 …(%g = 余分な 0 を付けない)
			steppedRow((const char*)u8"案内アニメの速さ", val, m_lessonSpeedIdx, (int)_countof(LESSON_SPEED_STEPS));
		}
		else if (i == (int)OptionItem::Rumble)
		{
			if (m_rumbleIdx == 0) strcpy_s(val, sizeof(val), (const char*)u8"オフ");
			else                  sprintf_s(val, sizeof(val), "%d%%", (int)(RUMBLE_STEPS[m_rumbleIdx] * PERCENT + 0.5f));	// 25% / 50% …
			steppedRow((const char*)u8"震動(コントローラー)", val, m_rumbleIdx, (int)_countof(RUMBLE_STEPS));
		}
		else if (i == (int)OptionItem::TimeOfDay)
			steppedRow((const char*)u8"時刻", TimeOfDayName(m_timeOfDayIdx), m_timeOfDayIdx, TIME_OF_DAY_COUNT);
		else if (i == (int)OptionItem::Quality)
		{
			strcpy_s(val, sizeof(val), m_qualityIdx == 0 ? (const char*)u8"標準" : (const char*)u8"高画質");
			steppedRow((const char*)u8"画質", val, m_qualityIdx, (int)_countof(QUALITY_STEPS));
		}
		else if (i == (int)OptionItem::DisplayMode)
		{
			const char* MODE_NAMES[] = { (const char*)u8"ウィンドウ", (const char*)u8"ボーダーレス", (const char*)u8"フルスクリーン" };
			static_assert(_countof(MODE_NAMES) == (size_t)Display::Mode::Count, "one name per display mode");
			steppedRow((const char*)u8"画面モード", MODE_NAMES[m_displayMode], m_displayMode, (int)Display::Mode::Count);
		}
		else if (i == (int)OptionItem::Resolution)	// 3つの画面モードで同じ一覧(Display)
		{
			const Display::Size s = Display::SizeAt(m_displaySizeIdx);
			sprintf_s(val, sizeof(val), "%ux%u", s.w, s.h);
			steppedRow((const char*)u8"解像度", val, m_displaySizeIdx, DisplaySizeCount());
		}
		else if (i == (int)OptionItem::VolMaster || i == (int)OptionItem::VolBgm || i == (int)OptionItem::VolSe)
		{
			const int idx = (i == (int)OptionItem::VolMaster) ? m_volMasterIdx : (i == (int)OptionItem::VolBgm) ? m_volBgmIdx : m_volSeIdx;
			const char* name = (i == (int)OptionItem::VolMaster) ? (const char*)u8"音量（全体）"
			                 : (i == (int)OptionItem::VolBgm)    ? (const char*)u8"音量（BGM）" : (const char*)u8"音量（効果音）";
			sprintf_s(val, sizeof(val), "%d%%", (int)(VolumeOf(idx) * PERCENT + 0.5f));
			steppedRow(name, val, idx, VOLUME_STEP_COUNT);
		}
		else
		{
			const char* back = (const char*)u8"戻る";
			const ImVec2 sz = f->CalcTextSizeA(ipx, FLT_MAX, 0.0f, back);
			dl->AddText(f, ipx, ImVec2((pa.x + pb.x - sz.x) * 0.5f, cy), ink, back);
			if (click && hit(ra, rb)) m_optionsRequest = i;
		}
	}

	// 見本: 瞄準の指示図を今の速さで(m_lessonClock は一時停止中も設定の速さで進む)
	if (m_optionsSel == (int)OptionItem::LessonSpeed)
		DrawLessonPicture(LessonId::Aim, pb.x + disp.x * PREVIEW_GAP, (pa.y + pb.y) * 0.5f, 1.0f, PREVIEW_SCALE, IM_COL32(255, 255, 255, 255));
}

//--- 一時停止メニュー: 画面を暗くし、中央に選択パネル。クリックは m_pauseRequest へ(実行は UpdatePause)。
void SceneForge::DrawPauseMenu()
{
	if (m_optionsOpen) { DrawOptionsMenu(); DrawMenuButtonGuide(); return; }	// 設定の画面
	static const char* LABELS[(int)PauseItem::Count] = {
		(const char*)u8"ゲームを続ける", (const char*)u8"設定", (const char*)u8"タイトルへ戻る", (const char*)u8"ゲームを終了する" };
	const float CENTER_Y = 0.5f;
	const int clicked = DrawChoicePanel((const char*)u8"一時停止", LABELS, (int)PauseItem::Count, m_pauseSel, CENTER_Y, true);
	if (clicked >= 0) m_pauseRequest = (PauseItem)clicked;
	DrawMenuButtonGuide();
}

//--- メニューの右下のボタンガイド(主機のゲームの約束事)。「どのボタンで決める/戻るか」を今の機器の絵で。
void SceneForge::DrawMenuButtonGuide()
{
	const float GUIDE_Y = 0.95f;	// 縦位置(画面高さ比)= 画面の下端近く
	static const KeyHint MENU_HINTS[] = {
		{ Action::Confirm, (const char*)u8"決定" },
		{ Action::Back,    (const char*)u8"戻る" },
	};
	DrawKeyHints(MENU_HINTS, _countof(MENU_HINTS), GUIDE_Y, 1.0f, true);
}

//--- チュートリアル: 金床の工位で鍛造できる状態か(高亮・「ここで叩く」を出す条件)。
bool SceneForge::TutorialAtAnvil() const
{
	return m_tutorial && m_state == GAME_PLAY && !m_walkMode && !Transitioning() && !m_carrying
	    && m_station == Station::Anvil && m_workAt == Station::Anvil && m_flipPhase == FlipPhase::None && !m_clearDecided;
}

//--- 秒 → "分:秒"(例 65.3 → "1:05")
static void FormatMinSec(char* buf, size_t size, float sec)
{
	const int s = (int)sec;
	sprintf_s(buf, size, "%d:%02d", s / 60, s % 60);
}

//--- プレイテスト計時の表示(右下の羊皮紙。工程リスト/説明パネルと同じ見た目)。
//    列 = 工程名 / その工程の時間 / うち移動(歩く+工位への出入り)。下に合計と目標(3分)、目標に対する割合のバー。
//    今の工程と、目標を超えた合計は朱(工程リストの「今」と同じ色)=目に留まる。
void SceneForge::DrawPlaytestTimer()
{
	if (!m_recipe || m_stepTimes.empty()) return;
	ImVec2 disp = ImGui::GetIO().DisplaySize;		// 寸法はすべて画面比(解像度非依存)
	ImDrawList* dl = ImGui::GetForegroundDrawList();

	const float PANEL_RIGHT_RATIO  = 0.985f;	// 右端(画面幅比)=説明パネルと揃える
	const float PANEL_BOTTOM_RATIO = 0.86f;		// 下端(画面高さ比)=下の操作ガイド(0.93)に掛からない
	const float PANEL_W_RATIO      = 0.20f;
	const float CORNER_RATIO       = 0.065f;	// 隅の大きさ=説明パネルと同じ
	const float INSET_TOP = 0.95f, INSET_BOTTOM = 0.75f, INSET_SIDE = 0.60f;
	const float HEAD_RATIO   = 0.021f;			// 見出し「計時」
	const float TEXT_RATIO   = 0.018f;			// 工程の行
	const float COLHEAD_RATIO= 0.014f;			// 列の見出し(時間 / 移動)
	const float ROW_SPACING  = 1.45f;			// 行の間隔(文字の高さに対する比)
	const float HEAD_GAP     = 1.5f;			// 見出しから列見出しまで(〃)
	const float COL_TIME     = 0.62f;			// 「時間」列の右端(中身の幅に対する比)
	const float COL_MOVE     = 1.00f;			// 「移動」列の右端(〃)
	const float RULE_GAP     = 0.5f;			// 合計の上の罫線の前後の余白(行の高さ比)
	const float BAR_H_RATIO  = 0.008f;			// 目標バーの太さ
	const float LINE_W       = 1.0f;			// 罫線/バー輪郭の太さ(px)
	const ImU32 INK_HEAD    = IM_COL32( 60,  38,  22, 255);	// 工程リストと同じインク
	const ImU32 INK_TEXT    = IM_COL32( 60,  42,  28, 220);
	const ImU32 INK_DIM     = IM_COL32(110,  88,  64, 200);	// 列見出し・移動の列(補足=薄く)
	const ImU32 INK_NOW     = IM_COL32(150,  32,  18, 255);	// 今の工程 / 目標超過 = 朱
	const ImU32 BAR_BG_COL  = IM_COL32( 60,  42,  28, 110);	// 工程リストの進捗バーと同じ溝

	const int   n      = (int)m_stepTimes.size();
	const float corner = disp.y * CORNER_RATIO;
	const float panelW = disp.x * PANEL_W_RATIO;
	const float hpx = disp.y * HEAD_RATIO, tpx = disp.y * TEXT_RATIO, cpx = disp.y * COLHEAD_RATIO;
	const float row = tpx * ROW_SPACING;
	ImFont* hf = DebugUI::FontJPFor(hpx);
	ImFont* tf = DebugUI::FontJPFor(tpx);
	ImFont* cf = DebugUI::FontJPFor(cpx);

	// パネルの高さは中身から: 見出し + 列見出し + 工程 n 行 + 罫線 + 合計 + バー
	const float contentH = hpx * HEAD_GAP + row + row * n + row * RULE_GAP * 2.0f + row + disp.y * BAR_H_RATIO;
	const float panelH = corner * INSET_TOP + contentH + corner * INSET_BOTTOM;
	const ImVec2 pb(disp.x * PANEL_RIGHT_RATIO, disp.y * PANEL_BOTTOM_RATIO);
	const ImVec2 pa(pb.x - panelW, pb.y - panelH);
	DrawParchment(dl, m_uiFrame.get(), pa, pb, corner);

	const float x0 = pa.x + corner * INSET_SIDE, x1 = pb.x - corner * INSET_SIDE;
	const float xTime = x0 + (x1 - x0) * COL_TIME, xMove = x0 + (x1 - x0) * COL_MOVE;
	auto rightText = [&](ImFont* f, float px, float xr, float y, ImU32 col, const char* s)	// 右揃え(数字の桁が揃う)
	{
		const float w = f->CalcTextSizeA(px, FLT_MAX, 0.0f, s).x;
		dl->AddText(f, px, ImVec2(xr - w, y), col, s);
	};

	float y = pa.y + corner * INSET_TOP;
	dl->AddText(hf, hpx, ImVec2(x0, y), INK_HEAD, (const char*)u8"計時");
	y += hpx * HEAD_GAP;
	rightText(cf, cpx, xTime, y, INK_DIM, (const char*)u8"時間");
	rightText(cf, cpx, xMove, y, INK_DIM, (const char*)u8"うち移動");
	y += row;

	char buf[16];
	float total = 0.0f;
	for (int i = 0; i < n; ++i, y += row)
	{
		const StepTime& t = m_stepTimes[i];
		total += t.total;
		const bool  now = (m_state == GAME_PLAY && i == m_stepIdx);
		const ImU32 col = now ? INK_NOW : INK_TEXT;
		const char* label = (i < (int)m_recipe->steps.size()) ? m_recipe->steps[i].label : "";
		dl->AddText(tf, tpx, ImVec2(x0, y), col, label);
		FormatMinSec(buf, sizeof(buf), t.total); rightText(tf, tpx, xTime, y, col, buf);
		FormatMinSec(buf, sizeof(buf), t.move);  rightText(tf, tpx, xMove, y, INK_DIM, buf);
	}

	// 罫線 → 合計 / 目標
	y += row * RULE_GAP;
	dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), INK_DIM, LINE_W);
	y += row * RULE_GAP;
	const bool  over     = total > PLAYTEST_BUDGET_SEC;
	const ImU32 totalCol = over ? INK_NOW : INK_HEAD;
	dl->AddText(tf, tpx, ImVec2(x0, y), totalCol, (const char*)u8"合計");
	FormatMinSec(buf, sizeof(buf), total);
	rightText(tf, tpx, xTime, y, totalCol, buf);
	char budget[24], bb[16];
	FormatMinSec(bb, sizeof(bb), PLAYTEST_BUDGET_SEC);
	sprintf_s(budget, sizeof(budget), "/ %s", bb);
	rightText(tf, tpx, xMove, y, INK_DIM, budget);
	y += row;

	// 目標に対する割合のバー(満タン=3分。超えたら朱)
	const float bh = disp.y * BAR_H_RATIO;
	const float fill = fminf(total / PLAYTEST_BUDGET_SEC, 1.0f);
	dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + bh), BAR_BG_COL);
	dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + (x1 - x0) * fill, y + bh), totalCol);
	dl->AddRect(ImVec2(x0, y), ImVec2(x1, y + bh), INK_HEAD, 0.0f, 0, LINE_W);
}

void SceneForge::DrawUI()
{
	// 配置/材質/炭火/カメラの編集はすべて SCENE_STAGE_EDITOR に移設。
	// ゲーム側は焼き込み済みの値で表示するだけ(調整パネルはクリーン)。

	switch (m_state)
	{
	case GAME_TITLE:
		if (m_titleShotBlack > 0.0f)	// 鏡頭の切り替えの黒(Title.cpp UpdateTitleShot)。場面だけ暗くし、メニューやロゴはこの上に描く
			HudDrawList()->AddRectFilled(ImVec2(0, 0), ImGui::GetIO().DisplaySize, IM_COL32(0, 0, 0, (int)(255.0f * fminf(m_titleShotBlack, 1.0f))));
		if (m_introPhase == IntroPhase::Splash) { DrawSplash(); break; }	// 起動の札(ロゴ / 注意)。黒は上の m_titleShotBlack
		// 開場(Opening.cpp)の間はロゴもメニューも出さない。出すのは小さな「スキップ」の案内だけ(撮影モードでは消す)
		if (m_introPhase == IntroPhase::Opening) { if (m_shotMode == ShotMode::Normal) DrawOpeningHint(); break; }
		// 撮影モードではロゴと「PRESS START」を隠す(メニューを開いている時は操作に要るので出す)
		if (m_shotMode == ShotMode::Normal || TitleMenuOpen()) DrawTitleUI();
		break;
	case GAME_PLAY:
		// タイトル→金床へカメラが移っている間は何も出さない(ロゴは既に消えている。映像だけを見せる)。
		if (PlayHudVisible()) DrawPlayUI();
		else if (m_shotMode != ShotMode::Normal && m_clearDecided) DrawLetterbox();	// 撮影モードでも終幕の黒帯は映像の一部として出す
		if (!m_paused)
		{
			if (m_shotMode != ShotMode::CleanNoBanner) DrawSeverBanner();	// 「一刀両断」(終幕の間も出す)
		}
		if (m_paused) DrawPauseMenu();
		break;
	case GAME_RESULT: DrawResultUI(); break;
	}
	if (m_state == GAME_PLAY && m_courseComplete && m_shotMode == ShotMode::Normal) DrawCourseComplete();	// チュートリアルの課程を終えた
	if (m_lightPanelOpen) DrawLightPanel();	// F2: 設計者用のライティング確認(ゲームと同じ羊皮紙の見た目)
	if (m_profilerPanelOpen) DrawProfilerPanel();	// F3: 処理の重さ(GPU の各段階の時間)
	// プレイテスト計時: 遊んでいる間(導入カメラ・終幕の映像中は出さない)と結果画面(=最終の内訳を見る)
	if (m_showPlaytestTimer
	 && ((m_state == GAME_PLAY && m_introPhase == IntroPhase::None && !m_clearDecided) || m_state == GAME_RESULT))
		DrawPlaytestTimer();

	if (m_toolsPanelOpen) DrawToolsPanel();	// F4: 検査ツール(見える化・工程へ飛ぶ・進み具合)
	if (m_feelPanelOpen)  DrawFeelPanel();	// F5: 手感の調整(試遊の後に触る数値)
	if (m_swordPanelOpen) DrawSwordPanel();	// F6: 剣の姿勢(構え・溜め・柄)
	DrawGrassMapPreview();	// 草の踏み跡の貼图(F4 のチェックで ON。F4 を閉じて歩きながらも見られる)

	m_fade.Draw();	// 最後に全画面の黒幕(前景層)を重ねる=遷移の淡入淡出
}


//====================================================================================
//  設計者用パネル F4(検査ツール)/ F5(手感の調整)
//  2026-10-25: 何でも入っていた F1 の調整窓(imgui の折り畳み見出しの山)を廃止し、1キー=1つの仕事に分けた。
//  F2/F3 と同じ羊皮紙+日本語の見た目。ただしスライダ・コンボを使う為、中身は imgui の部品(=自前で当たり判定を書かない)。
//  見えない値は forge_tuning.txt に残る(滑条を消しても値は消えない。SaveTuning/LoadTuning/TuningRefs は別)。
//====================================================================================
static const float TOOL_TOP_RATIO    = 0.08f;	// パネル上端(画面高さ比)
static const float TOOL_MAX_H_RATIO  = 0.84f;	// これより長い中身はパネル内でスクロール
static const float TOOL_CORNER_RATIO = 0.06f;	// 羊皮紙の隅の大きさ(F2/F3 と同じ)
static const float TOOL_INSET        = 0.85f;	// 文字を隅の飾りから離す量(隅の大きさ比)
static const float TOOL_HEAD_RATIO   = 0.032f;	// 見出しの文字の高さ(画面高さ比)
static const float TOOL_HINT_RATIO   = 0.019f;	// 操作の一言
static const float TOOL_ITEM_RATIO   = 0.020f;	// 部品の文字
static const float TOOL_SIDE_MARGIN  = 0.02f;	// 画面の端からの余白(画面幅比)
static const float TOOLS_W_RATIO     = 0.30f;	// F4 の幅(画面幅比)。左に出す(F2 は右)
static const float FEEL_W_RATIO      = 0.30f;	// F5 の幅。右に出す
static const float SWORD_W_RATIO     = 0.30f;	// F6 の幅。左に出す(F4 と同じ側。両方を同時に開く事は少ない)
// 墨の色(F3 の処理の重さパネルと同じ)
static const ImVec4 TOOL_INK      (60 / 255.0f, 42 / 255.0f, 28 / 255.0f, 0.95f);
static const ImVec4 TOOL_INK_HINT (60 / 255.0f, 42 / 255.0f, 28 / 255.0f, 0.55f);
static const ImVec4 TOOL_INK_HOT  (150 / 255.0f, 32 / 255.0f, 18 / 255.0f, 1.0f);	// 朱: つまみ・チェック
static const ImVec4 TOOL_INK_DONE (40 / 255.0f, 110 / 255.0f, 40 / 255.0f, 1.0f);	// 区域が済んだ=緑の墨
static const int TOOL_NUM_COLORS = 19;	// BeginToolWindow で積む部品の色の数(EndToolWindow で同じ数を戻す)
static ImVec4 ToolInk(float a) { return ImVec4(TOOL_INK.x, TOOL_INK.y, TOOL_INK.z, a); }

void SceneForge::BeginToolWindow(const char* id, const char* title, const char* hint, float leftRatio, float widthRatio)
{
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	const float corner = disp.y * TOOL_CORNER_RATIO;
	const float width  = disp.x * widthRatio;
	ImGui::SetNextWindowPos(ImVec2(disp.x * leftRatio, disp.y * TOOL_TOP_RATIO), ImGuiCond_Always);
	ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, disp.y * TOOL_MAX_H_RATIO));

	// 部品の色を墨と朱に(この窓の間だけ。編集シーンの imgui 窓は元の配色のまま)
	const ImVec4 CLEAR(0.0f, 0.0f, 0.0f, 0.0f);
	const ImGuiCol cols[] = { ImGuiCol_Text, ImGuiCol_TextDisabled, ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive,
	                          ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive, ImGuiCol_CheckMark,
	                          ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive,
	                          ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive,
	                          ImGuiCol_Separator, ImGuiCol_PopupBg, ImGuiCol_ScrollbarBg, ImGuiCol_ScrollbarGrab, ImGuiCol_Border };
	const ImVec4 vals[] = { TOOL_INK, TOOL_INK_HINT, ToolInk(0.10f), ToolInk(0.18f), ToolInk(0.26f),
	                        ToolInk(0.70f), TOOL_INK_HOT, TOOL_INK_HOT,
	                        ToolInk(0.12f), ToolInk(0.22f), ToolInk(0.32f),
	                        ToolInk(0.18f), ToolInk(0.26f), ToolInk(0.34f),
	                        ToolInk(0.30f), ImVec4(0.93f, 0.87f, 0.74f, 0.98f), CLEAR, ToolInk(0.30f), CLEAR };
	static_assert(_countof(cols) == _countof(vals), "tool panel colors: one value per slot");
	static_assert(_countof(cols) == TOOL_NUM_COLORS, "EndToolWindow pops TOOL_NUM_COLORS colors");
	for (int i = 0; i < (int)_countof(cols); ++i) ImGui::PushStyleColor(cols[i], vals[i]);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(corner * TOOL_INSET, corner * TOOL_INSET));

	const ImGuiWindowFlags FLAGS = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
	                             | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings
	                             | ImGuiWindowFlags_AlwaysAutoResize;
	ImGui::Begin(id, nullptr, FLAGS);

	// 下地の羊皮紙(窓の描画リストの最初=部品の下)。窓の切り抜きの外(余白)まで描く
	const ImVec2 pa = ImGui::GetWindowPos();
	const ImVec2 pb(pa.x + ImGui::GetWindowSize().x, pa.y + ImGui::GetWindowSize().y);
	ImDrawList* dl = ImGui::GetWindowDrawList();
	dl->PushClipRect(pa, pb, false);
	DrawParchment(dl, m_uiFrame.get(), pa, pb, corner);
	dl->PopClipRect();

	// 見出しと一言(F2/F3 と同じ大きさ)。部品の文字は描く大きさに近い実寸の日本語フォント
	const float headPx = disp.y * TOOL_HEAD_RATIO, hintPx = disp.y * TOOL_HINT_RATIO, itemPx = disp.y * TOOL_ITEM_RATIO;
	ImFont* head = DebugUI::FontJPFor(headPx);
	ImGui::PushFont(head);
	ImGui::SetWindowFontScale(headPx / head->FontSize);
	ImGui::TextUnformatted(title);
	ImGui::PopFont();
	ImFont* item = DebugUI::FontJPFor(itemPx);
	ImGui::PushFont(item);
	ImGui::SetWindowFontScale(hintPx / item->FontSize);
	ImGui::TextDisabled("%s", hint);
	ImGui::SetWindowFontScale(itemPx / item->FontSize);	// 以後の部品はこの大きさ(PopFont は EndToolWindow)
}

void SceneForge::EndToolWindow()
{
	ImGui::PopFont();
	ImGui::End();
	ImGui::PopStyleVar();
	ImGui::PopStyleColor(TOOL_NUM_COLORS);
}

//--- F4 = 検査ツール: 見えない物を見る・工程へ飛ぶ・進み具合を確かめる。スライダはほぼ置かない(数値の調整は F5)
void SceneForge::DrawToolsPanel()
{
	BeginToolWindow("##toolsF4", (const char*)u8"検査ツール", (const char*)u8"F4 で閉じる・チェックは閉じても残る",
	                TOOL_SIDE_MARGIN, TOOLS_W_RATIO);

	// --- 見える化(壁越しの X 線表示。F4 を閉じて歩きながらも見られる) ---
	ImGui::SeparatorText((const char*)u8"見える化");
	ImGui::Checkbox((const char*)u8"衝突の形", &m_showCollision);	// 水色=凸包 / 橙=壁 / 赤=接触中 / 黄=玩家
	ImGui::SameLine();
	ImGui::Checkbox((const char*)u8"操作できる範囲（E）", &m_showInteract);	// 灰=範囲外 / 緑=範囲内 / 黄=E が出ている + 白=目線
	ImGui::Checkbox((const char*)u8"道具の箱（金床・鉄）", &m_showPropBoxes);	// 緑=金床の AABB / 黄=鉄条の箱
	ImGui::SameLine();
	ImGui::Checkbox((const char*)u8"草の踏み跡", &m_showGrassMap);	// 真上から見た踏み跡の貼图を小窓で
	ImGui::Checkbox((const char*)u8"影の範囲", &m_showShadowRange);	// 水色の正方形。線の外は影の計算をしない
	ImGui::SameLine();
	ImGui::TextDisabled((const char*)u8"（%s %.0fm）", ShadowCameraIndoors() ? (const char*)u8"屋内" : (const char*)u8"屋外", SunStage::Data().width);
	ImGui::Checkbox((const char*)u8"切り株の断面（試し切り）", &m_showCutDebug);
	ImGui::Checkbox((const char*)u8"矮人の握り（白=柄 黄=打つ面 赤=小指→人差し指 青=手首→指）", &m_showGripDebug);	// 赤∥白・青∥黄 = 正しい握り	// 断片が乗っている切り株の断面(橙の円)
	ImGui::Checkbox((const char*)u8"反射の部屋の箱", &ReflectionProbe::ShowRoomBox());	// 橙の箱 = 映り込みを壁へ投影する部屋(壁の内面に合っているか)
	ImGui::Checkbox((const char*)u8"試遊の計時（右下）", &m_showPlaytestTimer);	// 工程ごとの所要時間。調整値と一緒に保存
	bool vsync = GetVSyncEnabled();
	if (ImGui::Checkbox((const char*)u8"垂直同期（GPU の負荷を抑える）", &vsync)) SetVSyncEnabled(vsync);

	// --- 戸口の敷居のチラつき(屋外の地面と家の地基が 1.4cm で重なる)の確認 ---
	ImGui::SeparatorText((const char*)u8"戸口のチラつき");
	ImGui::Checkbox((const char*)u8"地面の深度バイアス", &m_yardDepthBias);
	ImGui::SameLine();
	ImGui::Checkbox((const char*)u8"地面を隠す", &m_hideYard);
	const int YARD_BIAS_SLIDER_MAX = 4000;
	ImGui::SliderInt((const char*)u8"バイアス（単位）", &m_yardBiasUnits, 0, YARD_BIAS_SLIDER_MAX);

	// --- 工程へ飛ぶ・区域の進み(済んでいない区域は朱=「99% で止まる」の調査用) ---
	if (m_state == GAME_PLAY && m_recipe)
	{
		ImGui::SeparatorText((const char*)u8"工程");
		const int n = (int)m_recipe->steps.size();
		if (m_debugJumpIdx >= n) m_debugJumpIdx = n - 1;
		char cur[32]; sprintf_s(cur, "%d: %s", m_debugJumpIdx + 1, StepKey(m_recipe->steps[m_debugJumpIdx].type));	// 名前は英語の状態キー
		const float JUMP_COMBO_W_RATIO = 0.5f;	// コンボの幅(パネルの中身の幅比)
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * JUMP_COMBO_W_RATIO);
		if (ImGui::BeginCombo("##jumpstep", cur))
		{
			for (int i = 0; i < n; ++i)
			{
				char item[32]; sprintf_s(item, "%d: %s", i + 1, StepKey(m_recipe->steps[i].type));
				if (ImGui::Selectable(item, i == m_debugJumpIdx)) m_debugJumpIdx = i;
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		if (ImGui::Button((const char*)u8"この工程へ飛ぶ")) StartAtStep(m_debugJumpIdx, true);

		const char* FACE_NAME[ForgingSim::NSIDES] = { (const char*)u8"表", (const char*)u8"裏" };
		for (int side = 0; side < ForgingSim::NSIDES; ++side)
		{
			ImGui::Text((const char*)u8"鍛造 %s:", FACE_NAME[side]);
			for (int s = 0; s < ForgingSim::NSEG; ++s)
			{
				ImGui::SameLine();
				ImGui::TextColored(m_forging.SegDoneOf(side, s) ? TOOL_INK_DONE : TOOL_INK_HOT, "%3.0f", m_forging.SegProgOf(side, s) * 100.0f);
			}
		}
		// 長手セルごとの進み(打撃が実際に書く値)。左=ローカル長手 0 側。ハンマーの頭が今どのセル位置か=端に届くかの確認
		ImGui::Text((const char*)u8"ハンマーの頭: セル %.2f / %d", StrikeLenCoord(), ForgingSim::NL);
		const float CELL_GAP = 2.0f;	// セルの数字の間(px)
		for (int side = 0; side < ForgingSim::NSIDES; ++side)
		{
			ImGui::Text((const char*)u8"セル %s:", FACE_NAME[side]);
			for (int i = 0; i < ForgingSim::NL; ++i)
			{
				ImGui::SameLine(0.0f, CELL_GAP);
				ImGui::TextColored(m_forging.CellDoneOf(side, i) ? TOOL_INK_DONE : TOOL_INK_HOT, "%2.0f", fminf(m_forging.CellProgOf(side, i) * 100.0f, 99.0f));	// 2桁に収める(済=緑)
			}
		}
		for (int side = 0; side < ForgingSim::NSIDES; ++side)
		{
			ImGui::Text((const char*)u8"研ぎ %s:", FACE_NAME[side]);
			for (int s = 0; s < ForgingSim::NSEG; ++s)
			{
				ImGui::SameLine();
				ImGui::TextColored(m_forging.SharpDoneOf(side, s) ? TOOL_INK_DONE : TOOL_INK_HOT, "%3.0f", m_forging.SharpRatioOf(side, s) * 100.0f);
			}
		}
		// 研ぎの長手セルごとの進み(砥石が実際に削る値)。砥石が今どのセル位置か(wheel)も出す=刀尖/刀根の端まで届くかの確認
		ImGui::Text((const char*)u8"砥石の位置: セル %.2f / %d", GrindLenCoord(), ForgingSim::NL);
		for (int side = 0; side < ForgingSim::NSIDES; ++side)
		{
			ImGui::Text((const char*)u8"研ぎセル %s:", FACE_NAME[side]);
			for (int i = 0; i < ForgingSim::NL; ++i)
			{
				ImGui::SameLine(0.0f, CELL_GAP);
				ImGui::TextColored(m_forging.EdgeCellDoneOf(side, i) ? TOOL_INK_DONE : TOOL_INK_HOT, "%2.0f", fminf(m_forging.EdgeCellProgOf(side, i) * 100.0f, 99.0f));	// 2桁に収める(済=緑)
			}
		}
		// 研ぎを進めずに「区域が仕上がった」演出だけを出す(光と音を、判定と切り離して確かめる)
		if (ImGui::Button((const char*)u8"研ぎの光と音を試す"))
		{
			const int seg = (int)frand(0.0f, (float)ForgingSim::NSEG) % ForgingSim::NSEG;
			SpawnGlint(seg, frand(0.0f, 1.0f), GRIND_SEG_FLASH_SEC, 1.0f, true);
			Audio::Play(Audio::SE_SEG_DONE, GRIND_SEG_SE_VOLUME);
		}
		// 焼き戻しの色(刃先の位置 0..1)。全セルを同じ色にする=色の並びを待たずに確かめられる(0 = 色なし)
		float preview = TemperAvg();
		if (ImGui::SliderFloat((const char*)u8"焼き戻しの色（全体）", &preview, 0.0f, 1.0f, "%.2f"))
			for (float& t : m_temperCell) t = preview;
		ImGui::TextDisabled((const char*)u8"評価 %.2f  刃の位置 %.2f", TemperScore(), m_temperU);
	}

	// --- 試し切り・タイトルの取景(一発のボタンだけ) ---
	ImGui::SeparatorText((const char*)u8"置き場所");
	if (ImGui::Button((const char*)u8"わら人形を目の前に置く")) PlaceCutTargetInFront();
	ImGui::SameLine();
	if (ImGui::Button((const char*)u8"わら人形を戻す")) ResetTestCut();
	if (!m_cutModelError.empty())  ImGui::TextWrapped("dummy: %s", m_cutModelError.c_str());	// モデルが読めない時だけ
	if (!m_hiltModelError.empty()) ImGui::TextWrapped("hilt: %s", m_hiltModelError.c_str());
	if (!m_cutArmorError.empty())  ImGui::TextWrapped("armor: %s", m_cutArmorError.c_str());
	// 「この画がいい」と思った所で押す=今のカメラの位置と注視点をタイトルのカメラにする(終了時に保存)
	if (ImGui::Button((const char*)u8"今の視点をタイトルのカメラにする"))
		if (CameraBase* cam = GetObj<CameraBase>("Camera"))
		{
			XMFLOAT3 cp = cam->GetPos(), cl = cam->GetLook();
			m_titleCamPos[0]  = cp.x; m_titleCamPos[1]  = cp.y; m_titleCamPos[2]  = cp.z;
			m_titleCamLook[0] = cl.x; m_titleCamLook[1] = cl.y; m_titleCamLook[2] = cl.z;
		}

	EndToolWindow();
}

//--- F5 = 手感の調整: 試遊の後に実際に触る数値だけ。それ以外の値は forge_tuning.txt / header の既定に残る
void SceneForge::DrawFeelPanel()
{
	const float left = 1.0f - TOOL_SIDE_MARGIN - FEEL_W_RATIO;	// 右寄せ
	BeginToolWindow("##feelF5", (const char*)u8"手感の調整", (const char*)u8"F5 で閉じる・終了時に自動で保存", left, FEEL_W_RATIO);

	if (ImGui::Button((const char*)u8"今すぐ保存")) SaveTuning();
	ImGui::SameLine();
	if (ImGui::Button((const char*)u8"起動時の値に戻す（F8）")) RestoreTuning();

	// --- 鍛造 ---
	ImGui::SeparatorText((const char*)u8"鍛造");
	ImGui::SliderFloat((const char*)u8"1面の打数", &m_forging.strikesPerFace, 4.0f, 40.0f, "%.0f");
	ImGui::SliderFloat((const char*)u8"照準の感度", &m_aimSens, 0.0006f, 0.0050f, "%.4f");	// 低=重い
	ImGui::SliderFloat((const char*)u8"鉄が付いて来る速さ", &m_ironSlideRate, 2.0f, 40.0f, "%.1f");	// 小=重い
	// 金床の構図(KCD2): 鉄の向き / 画面で斜めにする角 / 見下ろす角。目の高さは歩く時と同じで固定
	ImGui::SliderAngle((const char*)u8"鉄の向き（金床に対して）", &m_anvilIronYaw, -90.0f, 90.0f);
	ImGui::SliderAngle((const char*)u8"鉄の画面での斜め", &m_anvilViewSkew, -80.0f, 80.0f);
	ImGui::SliderFloat((const char*)u8"金床からの距離", &m_anvilViewDist, 0.4f, 2.5f, "%.2f m");	// 近い=真下寄り / 遠い=浅く
	ImGui::SliderAngle((const char*)u8"画角", &m_camFov, 30.0f, 90.0f);
	ImGui::SliderFloat((const char*)u8"打つ時の画面の揺れ", &CAM_SHAKE_AMP, 0.0f, 0.2f, "%.3f");
	ImGui::SliderFloat((const char*)u8"冷打の震え（大きさ）", &m_coldBuzzAmp, 0.0f, 0.05f, "%.3f m");	// 冷打は縦揺れでなく小さく速い震え
	ImGui::SliderFloat((const char*)u8"冷打の震え（速さ）", &m_coldBuzzHz, 5.0f, 60.0f, "%.0f 回/s");
	ImGui::SliderFloat((const char*)u8"冷打の震え（長さ）", &m_coldBuzzTime, 0.05f, 0.6f, "%.2f s");

	// --- タイトルの矮人(Dwarf.cpp)。背丈は目の高さから自動 ---
	ImGui::SeparatorText((const char*)u8"矮人（タイトル）");
	ImGui::SliderAngle((const char*)u8"向きのずれ", &m_dwarfYaw, -180.0f, 180.0f);	// モデルの正面がカメラを向く様に
	ImGui::SliderFloat((const char*)u8"振る速さ", &m_titleTempo, 0.5f, 1.5f, "%.2fx");
	ImGui::SliderFloat((const char*)u8"当たる前後に腕を合わせる時間", &m_titleFitWindow, 0.08f, 0.5f, "%.2f s");
	ImGui::SliderAngle((const char*)u8"鎚の向き（柄の軸の周り）", &m_dwarfHammerRoll, -180.0f, 180.0f);
	ImGui::SliderFloat((const char*)u8"正しい握りへ（0 = 動画の反手）", &m_dwarfGripBlend, 0.0f, 1.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"肘を動かさない重さ", &m_dwarfGripPoleWeight, 0.0f, 2.0f, "%.2f");	// 大きい = 肘は動画のまま、手首で合わせる
	ImGui::SliderFloat((const char*)u8"肘を下げる", &m_dwarfGripElbowDown, 0.0f, 3.0f, "%.2f");	// 大きい = 肘が下 = 前腕と手首が下から握る
	ImGui::Text((const char*)u8"肘 %.0f°  前腕のねじれ %.0f°  手首 %.0f°  届く %.2f", XMConvertToDegrees(m_gripDbgPole), XMConvertToDegrees(m_gripDbgTwist), XMConvertToDegrees(m_gripDbgBend), m_gripDbgReach);
	ImGui::SliderFloat((const char*)u8"ねじれの前腕の割合", &m_dwarfGripTwistShare, 0.0f, 1.0f, "%.2f");	// 残りは手首
	ImGui::SliderAngle((const char*)u8"鉄を避けて回る（当たる点が中心）", &m_dwarfTitleYaw, -90.0f, 90.0f);
	ImGui::SliderFloat3((const char*)u8"火钳: 外・上・前", m_dwarfTongsOff, -0.3f, 0.3f, "%.2f m");	// 左腿に下げる点
	// --- タイトルの鏡頭(Title.cpp)。値は起点からの 右・上・手前(m)。手前 = 鏡頭1のカメラの側 ---
	ImGui::SeparatorText((const char*)u8"タイトルの鏡頭（右・上・手前 m）");
	static const char* const SHOT_NAME[TITLE_SHOTS] = {
		(const char*)u8"1: 矮人の横 → 左へ（起点 = 矮人の足元）",
		(const char*)u8"2: 打つ所へ寄る（起点 = 鎚の当たる点）",
		(const char*)u8"3: 炉から引いて上がる（起点 = 炉の火床）" };
	ImGui::Text((const char*)u8"今: %s", SHOT_NAME[m_titleShotIdx]);
	ImGui::Combo((const char*)u8"調整する鏡頭", &m_titleShotEdit, SHOT_NAME, TITLE_SHOTS);
	TitleShot& ts = m_titleShots[m_titleShotEdit];
	const float SHOT_RANGE_M = 8.0f;	// スライダの範囲(±m)
	ImGui::SliderFloat3((const char*)u8"カメラ 始め", ts.eye0,  -SHOT_RANGE_M, SHOT_RANGE_M, "%.2f");
	ImGui::SliderFloat3((const char*)u8"カメラ 終わり", ts.eye1,  -SHOT_RANGE_M, SHOT_RANGE_M, "%.2f");
	ImGui::SliderFloat3((const char*)u8"見る所 始め", ts.look0, -SHOT_RANGE_M, SHOT_RANGE_M, "%.2f");
	ImGui::SliderFloat3((const char*)u8"見る所 終わり", ts.look1, -SHOT_RANGE_M, SHOT_RANGE_M, "%.2f");
	ImGui::SliderFloat((const char*)u8"鏡頭の長さ", &ts.sec, 2.0f, 30.0f, "%.1f s");
	ImGui::SliderFloat((const char*)u8"黒くなる時間（共通）", &m_titleShotFade, 0.2f, 3.0f, "%.2f s");
	ImGui::SliderFloat((const char*)u8"開始・終了で黒くなる時間", &m_introFadeSec, 0.5f, 5.0f, "%.2f s");
	if (ImGui::Button((const char*)u8"この鏡頭を最初から")) { m_titleShotIdx = m_titleShotEdit; m_titleShotTime = 0.0f; }
	ImGui::SameLine();
	ImGui::Checkbox((const char*)u8"この鏡頭だけ繰り返す", &m_titleShotHold);
	ImGui::SliderFloat2((const char*)u8"結算: 画面の位置", m_dwarfResultScreen, 0.0f, 1.0f, "%.2f");	// 足元を置く画面の点(左上 0,0)

	// --- 開場(Opening.cpp)。値は裏口の扉からの 横(外から扉を見て右)・上・外(m) ---
	ImGui::SeparatorText((const char*)u8"開場（扉から 横・上・外 m）");
	ImGui::Checkbox((const char*)u8"起動時にロゴと開場を流す（切ると次の起動から直接タイトル）", &m_openingOn);
	// 調整用: 起動し直さずにロゴから流し直す(タイトルで何もしていない時だけ。タイトル BGM は開場の終わりで鳴らし直す)
	if (m_state == GAME_TITLE && m_introPhase == IntroPhase::None && !m_fade.IsBusy()
	 && ImGui::Button((const char*)u8"ロゴから流し直す"))
	{
		Audio::Stop(Audio::BGM_TITLE);
		BeginSplash();
	}
	{
		static const char* const OPEN_SHOT_NAME[OPENING_SHOTS] = {
			(const char*)u8"1: 遠景（家と歩いて来る矮人）",
			(const char*)u8"2: 扉の横から矮人を追う" };
		ImGui::Combo((const char*)u8"調整する開場の鏡頭", &m_openShotEdit, OPEN_SHOT_NAME, OPENING_SHOTS);
		OpeningShot& os = m_openShots[m_openShotEdit];
		const float OPEN_RANGE_M = 15.0f;	// スライダの範囲(±m)。遠景は家から離れる
		ImGui::SliderFloat3((const char*)u8"開場 カメラ 始め", os.eye0, -OPEN_RANGE_M, OPEN_RANGE_M, "%.2f");
		ImGui::SliderFloat3((const char*)u8"開場 カメラ 終わり", os.eye1, -OPEN_RANGE_M, OPEN_RANGE_M, "%.2f");
		ImGui::Checkbox((const char*)u8"矮人を見る", &os.lookDwarf);
		if (!os.lookDwarf)
		{
			ImGui::SliderFloat3((const char*)u8"開場 見る所 始め", os.look0, -OPEN_RANGE_M, OPEN_RANGE_M, "%.2f");
			ImGui::SliderFloat3((const char*)u8"開場 見る所 終わり", os.look1, -OPEN_RANGE_M, OPEN_RANGE_M, "%.2f");
		}
		ImGui::SliderFloat((const char*)u8"開場 鏡頭の長さ", &os.sec, 1.0f, 20.0f, "%.1f s");
		ImGui::SliderFloat2((const char*)u8"歩き出す点（外・横）", m_openStart, -OPEN_RANGE_M, OPEN_RANGE_M, "%.2f m");
		ImGui::SliderFloat((const char*)u8"扉の前（外へ）", &m_openDoorFront, 0.3f, 3.0f, "%.2f m");
		ImGui::SliderFloat((const char*)u8"入ってから歩く（中へ）", &m_openInside, 0.5f, 5.0f, "%.2f m");
		ImGui::SliderFloat((const char*)u8"歩く速さの倍率", &m_openSpeedScale, 0.5f, 2.0f, "%.2fx");
		ImGui::Text((const char*)u8"歩く速さ %.2f m/s（動作の歩幅から）", OpeningWalkSpeed());
		ImGui::SliderFloat((const char*)u8"最初の黒", &m_openBlackSec, 0.5f, 5.0f, "%.1f s");
		ImGui::SliderFloat((const char*)u8"明ける時間", &m_openFadeInSec, 0.5f, 5.0f, "%.1f s");
		ImGui::SliderFloat((const char*)u8"鶏が鳴くまで", &m_openCrowAt, 0.0f, 3.0f, "%.1f s");
		ImGui::SliderFloat((const char*)u8"終わりの黒", &m_openEndFadeSec, 0.3f, 3.0f, "%.1f s");
		ImGui::SliderFloat((const char*)u8"開場の時刻（0 = 日の出）", &m_openSunTime, 0.0f, 0.25f, "%.3f");
	}

	// --- ハンマー(ばね-ダンパ = 打った後の跳ね返り) ---
	ImGui::SeparatorText((const char*)u8"ハンマー（ばね-ダンパ）");
	ImGui::SliderFloat((const char*)u8"硬さ k", &m_hammer.stiffness, 20.0f, 600.0f, "%.0f");	// 剛性=速さ
	ImGui::SliderFloat((const char*)u8"減衰 c", &m_hammer.damping,   0.0f,  40.0f, "%.2f");	// 小=よく跳ねる
	ImGui::SliderFloat((const char*)u8"質量 m", &m_hammer.mass,      0.2f,  4.0f,  "%.2f");	// 重さ/鈍さ
	ImGui::SliderFloat((const char*)u8"振り下ろし（離した速さ）", &m_hammer.swingSpeedMin,  0.0f, 8.0f,  "%.1f m/s");	// 溜め無しで離した時の下向きの速さ
	ImGui::SliderFloat((const char*)u8"振り下ろし（溜めの分）",   &m_hammer.swingSpeedGain, 0.0f, 8.0f,  "%.1f m/s");	// 溜め切った時に足される速さ
	ImGui::SliderFloat((const char*)u8"振り下ろし（加速度）",     &m_hammer.swingAccel,     0.0f, 40.0f, "%.0f m/s2");	// 腕の押し + 重力
	ImGui::SliderFloat((const char*)u8"反発係数（熱い鉄）",   &m_hammer.restitutionHot,   0.0f, 1.0f, "%.2f");	// 跳ね返る速さ / 当たった速さ
	ImGui::SliderFloat((const char*)u8"反発係数（冷たい鉄）", &m_hammer.restitutionCold,  0.0f, 1.0f, "%.2f");	// 緑帯の下端(硬い)
	ImGui::SliderFloat((const char*)u8"反発係数（冷打）", &m_hammer.restitutionColdHit, 0.0f, 1.0f, "%.2f");	// 緑帯より冷たい = 弾き返される
	ImGui::SliderFloat((const char*)u8"反発係数（金床）",     &m_hammer.restitutionAnvil, 0.0f, 1.0f, "%.2f");

	// --- 裏返し(F を押し続ける間の拍) ---
	ImGui::SeparatorText((const char*)u8"打撃の手応え（WEAK / GOOD / PERFECT）");	// 2026-12-16: 3段の差をはっきり。成形できた打撃だけ
	{
		const char* TIER_NAMES[TIER_COUNT] = { "WEAK", "GOOD", "PERFECT" };
		for (int t = 0; t < TIER_COUNT; ++t)
		{
			ImGui::PushID(t);
			ImGui::TextDisabled("%s", TIER_NAMES[t]);
			ImGui::SliderFloat((const char*)u8"画面の揺れ", &m_strikeFeel[t].shake,  0.0f, 1.5f, "%.2f");
			ImGui::SliderFloat((const char*)u8"震動（倍）", &m_strikeFeel[t].rumble, 0.0f, 1.0f, "%.2f");
			ImGui::SliderFloat((const char*)u8"火花（倍）", &m_strikeFeel[t].sparks, 0.0f, 3.0f, "%.2f");
			ImGui::SliderFloat((const char*)u8"金床音の大きさ", &m_strikeFeel[t].volume, 0.0f, 1.0f, "%.2f");
			ImGui::PopID();
		}
		ImGui::SliderFloat((const char*)u8"PERFECT：ヒットストップ", &m_perfectHitstop, 0.0f, 0.2f, "%.3f 秒");	// 鎚が鉄に食い込んだまま止まる
		ImGui::SliderFloat((const char*)u8"PERFECT：横揺れ", &m_perfectSideShake, 0.0f, 1.5f, "%.2f");	// 縦に加えて左右にも揺れる
		ImGui::SliderFloat((const char*)u8"雷：見えている秒", &m_boltLife, 0.1f, 1.0f, "%.2f");
		ImGui::SliderFloat((const char*)u8"雷：刃の端まで這う秒", &m_boltCrawlSec, 0.02f, 0.6f, "%.2f");
		ImGui::SliderFloat((const char*)u8"雷：太さ", &m_boltWidth, 0.002f, 0.04f, "%.3f m");
		ImGui::SliderFloat((const char*)u8"雷：明るさ", &m_boltIntensity, 0.5f, 10.0f, "%.1f");
		ImGui::SliderFloat((const char*)u8"雷：音の大きさ", &m_boltVolume, 0.0f, 1.0f, "%.2f");
		if (ImGui::Button((const char*)u8"雷を出してみる")) SpawnStrikeLightning();	// 金床で鉄を置いたまま、叩かずに確かめる
		ImGui::TextDisabled((const char*)u8"冷打の弾かれ（動けない間は 打つ・裏返す・離れる が全部できない）");
		ImGui::SliderFloat((const char*)u8"弾かれ：動けない秒", &m_coldStunSec, 0.0f, 4.0f, "%.2f");
		ImGui::SliderFloat((const char*)u8"弾かれ：跳ね返りの倍率", &m_coldStunKick, 1.0f, 2.0f, "%.2f");
		ImGui::SliderFloat((const char*)u8"弾かれ：放り上げる角度", &m_coldStunThrow, 0.0f, 1.6f, "%.2f rad");
		ImGui::SliderFloat((const char*)u8"弾かれ：手前へ引く距離", &m_coldStunBack, 0.0f, 0.4f, "%.2f m");
		ImGui::SliderFloat((const char*)u8"弾かれ：持ち上がる高さ", &m_coldStunRaise, 0.0f, 0.4f, "%.2f m");
		ImGui::SliderFloat((const char*)u8"弾かれ：画面の横揺れ", &m_coldStunSide, 0.0f, 1.5f, "%.2f");
	}
	ImGui::SeparatorText((const char*)u8"裏返し（秒）");
	ImGui::SliderFloat((const char*)u8"火ばさみを取る", &m_flipTongsOutTime, 0.2f, 3.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"刃を掴む",       &m_flipGripTime,     0.1f, 2.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"裏返す",         &m_flipTurnSec,      0.3f, 2.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"火ばさみを戻す", &m_flipPutBackTime,  0.2f, 3.0f, "%.2f");

	// --- 動き(掴む/置く動作・工位への移動・歩く) ---
	ImGui::SeparatorText((const char*)u8"動き");
	ImGui::SliderFloat((const char*)u8"動作の時間（倍率・小=速い）", &m_seqTimeScale, 0.3f, 1.5f, "%.2f");	// 拍どうしの比は表のまま
	ImGui::SliderFloat((const char*)u8"工位への移動の速さ", &m_transSpeed,   0.5f, 6.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"移動の最短（秒）",   &m_transMinTime, 0.1f, 2.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"移動の最長（秒）",   &m_transMaxTime, 0.3f, 4.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"歩く速さ",           &m_walkSpeed,    0.5f, 8.0f, "%.2f");

	// --- 研ぎ ---
	ImGui::SeparatorText((const char*)u8"研ぎ");
	ImGui::SliderFloat((const char*)u8"片側を研ぐ時間（秒）", &m_forging.grindSecondsPerSide, 3.0f, 60.0f, "%.0f");
	ImGui::SliderFloat((const char*)u8"研げる範囲（セル）", &m_forging.grindSpread, 0.3f, 4.0f, "%.2f");	// 砥石が当たった所から長手に広がる幅(小=当てた所だけ)
	ImGui::SliderFloat((const char*)u8"研ぎの自動仕上げ（割合）", &m_grindAutoFinish, 0.5f, 1.0f, "%.2f");	// ここまで研いだら残りは根元から自動で仕上がる。1 = 自動仕上げなし
	ImGui::SliderFloat((const char*)u8"研いでいない鋼の明るさ", &m_grindUngroundTint,  0.2f, 1.0f, "%.2f");	// 小 = 暗い = 研いだ所との差が大きい
	ImGui::SliderFloat((const char*)u8"研いでいない鋼の粗さ",   &m_grindUngroundRough, 0.2f, 1.0f, "%.2f");	// 大 = 艶なし
	ImGui::SliderFloat((const char*)u8"研いだ鋼の粗さ",         &m_grindPolishRough,   0.03f, 0.5f, "%.2f");	// 小 = 鏡に近い
	ImGui::SliderFloat((const char*)u8"研ぐ前の厚み（倍）",       &m_grindThick,    1.0f, 4.0f, "%.2f");	// 砥石の上で、研いでいない所の厚み
	ImGui::SliderFloat((const char*)u8"研ぐ前の厚みのうねり",     &m_grindWave,     0.0f, 0.5f, "%.2f");	// 0 = 平ら
	ImGui::SliderFloat((const char*)u8"研ぐ前の切っ先の丸さ",     &m_grindTipRound, 0.0f, 0.9f, "%.2f");	// 0 = 尖ったまま
	ImGui::SliderFloat((const char*)u8"研ぎの火花：奥へ", &m_grindSparkOff.x, -0.4f, 0.4f, "%.3f m");	// 砥石と刃の接点からのずれ
	ImGui::SliderFloat((const char*)u8"研ぎの火花：横へ", &m_grindSparkOff.y, -0.4f, 0.4f, "%.3f m");
	ImGui::SliderFloat((const char*)u8"研ぎの火花：上へ", &m_grindSparkOff.z, -0.4f, 0.4f, "%.3f m");
	ImGui::SliderFloat((const char*)u8"1回踏んだ加速", &m_wheel.pedalImpulse, 0.5f, 6.0f,  "%.2f");
	ImGui::SliderFloat((const char*)u8"最高回転",      &m_wheel.maxSpeed,     2.0f, 30.0f, "%.1f");
	ImGui::SliderFloat((const char*)u8"空転の減速",    &m_wheel.friction,     0.05f, 2.0f, "%.2f");

	// --- 試し切り ---
	ImGui::SeparatorText((const char*)u8"試し切り");
	ImGui::SliderFloat((const char*)u8"傷の開き", &m_cutParams.woundOpen, 0.05f, 0.80f, "%.2f rad");	// 切れかかった時に上半分が傾く角度(大=大きく開く)
	ImGui::SliderFloat((const char*)u8"集中している間の世界の速さ", &m_focusTimeScale, 0.05f, 1.0f, "%.2f");	// 小 = 遅い(刃と視点は実時間)
	ImGui::TextDisabled((const char*)u8"前の一太刀: 使った %.1f / 予算 %.1f（藁人形何体分）", m_lastCutCost, m_lastCutBudget);
	{
		// 各藁人形に何が起きたか(手前から 1..4)。両断 = 胴を通った / 胴以外 = 頭や柱だけ(両断にならない)
		auto why = [](CutWhy w) -> const char* {
			switch (w)
			{
			case CutWhy::OutOfReach: return (const char*)u8"届かない";
			case CutWhy::Missed:     return (const char*)u8"外れ";
			case CutWhy::Crossed:    return (const char*)u8"刃が届く";
			case CutWhy::Severed:    return (const char*)u8"両断";
			case CutWhy::Chipped:    return (const char*)u8"斬ったが 1/5 未満";
			case CutWhy::Stuck:      return (const char*)u8"止まった";
			case CutWhy::NotReached: return (const char*)u8"手前で止まった";
			default:                 return "-";
			}
		};
		for (int i = 0; i < CUT_DUMMY_COUNT; ++i) ImGui::TextDisabled((const char*)u8"  %d: %s（斬り落とし %.0f%%）", i + 1, why(m_lastCutWhy[i]), m_lastCutShare[i] * 100.0f);
	}
	ImGui::SliderFloat((const char*)u8"ヒットストップ：斬り抜けた時", &m_cutHitstopCut, 0.0f, 0.4f, "%.2f 秒");	// 当たった瞬間に全てが止まる長さ
	ImGui::SliderFloat((const char*)u8"ヒットストップ：止まった時", &m_cutHitstopStuck, 0.0f, 0.4f, "%.2f 秒");
	ImGui::TextDisabled((const char*)u8"手応えの倍率（震動・揺れ・視点の振れ・視界の詰まり）。剣の等級ごと");
	ImGui::SliderFloat((const char*)u8"手応え：S", &m_cutFeel[0], 0.0f, 1.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"手応え：A", &m_cutFeel[1], 0.0f, 1.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"手応え：B", &m_cutFeel[2], 0.0f, 1.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"手応え：C", &m_cutFeel[3], 0.0f, 1.0f, "%.2f");
	ImGui::SliderFloat((const char*)u8"刃が止まる秒", &m_cutStuckSec, 0.1f, 1.5f, "%.2f");
	ImGui::SliderFloat((const char*)u8"引き抜く秒", &m_cutPullSec, 0.1f, 1.5f, "%.2f");
	ImGui::SliderFloat((const char*)u8"藁人形の揺れ：硬さ k", &m_cutParams.sway.stiffness, 300.0f, 8000.0f, "%.0f");	// 大=速く小さく揺れる(柱が硬い)
	ImGui::SliderFloat((const char*)u8"藁人形の揺れ：減衰 c", &m_cutParams.sway.damping, 0.0f, 400.0f, "%.0f");	// 大=すぐ止まる
	ImGui::TextDisabled((const char*)u8"等級 %c  両断 %d / %d", GradeLetter(), CutSeveredCount(), CUT_DUMMY_COUNT);
	ImGui::TextDisabled((const char*)u8"剣の構え・溜めの姿勢は F6");

	EndToolWindow();
}

//--- F6 = 剣の姿勢: 試し切りの剣の構え(歩く時)・溜め(長押し)・柄の位置。2026-10-29 ユーザー: 見た目の姿勢は自分で合わせたい
//   (Claude は画面を見られない)。全部 forge_tuning(swordhold / swordwind)に保存。距離は目から m。
void SceneForge::DrawSwordPanel()
{
	BeginToolWindow("##swordF6", (const char*)u8"剣の姿勢", (const char*)u8"F6 で閉じる・終了時に自動で保存", TOOL_SIDE_MARGIN, SWORD_W_RATIO);
	if (ImGui::Button((const char*)u8"今すぐ保存")) SaveTuning();

	// --- 構え(歩く時・振っていない時): 鍔を画面の右下の外へ、刃を中央寄りへ斜めに立てる ---
	ImGui::SeparatorText((const char*)u8"構え（歩く時）");
	ImGui::SliderFloat((const char*)u8"手：前",   &m_holdHand.x, 0.15f, 0.80f, "%.2f m");
	ImGui::SliderFloat((const char*)u8"手：右",   &m_holdHand.y, -0.40f, 0.50f, "%.2f m");
	ImGui::SliderFloat((const char*)u8"手：上",   &m_holdHand.z, -0.60f, 0.10f, "%.2f m");
	ImGui::SliderFloat((const char*)u8"刃の向き：前", &m_holdDir.x, -0.5f, 1.5f, "%.2f");	// 大=切っ先が奥へ倒れる
	ImGui::SliderFloat((const char*)u8"刃の向き：右", &m_holdDir.y, -1.0f, 1.0f, "%.2f");	// 負=画面の中央へ傾く
	ImGui::SliderFloat((const char*)u8"刃の向き：上", &m_holdDir.z,  0.0f, 1.5f, "%.2f");	// 大=立てる
	ImGui::SliderFloat((const char*)u8"刃のねじり", &m_holdRollDeg, -90.0f, 90.0f, "%.0f 度");	// 0=平らな面が正面
	ImGui::SliderFloat((const char*)u8"歩く揺れの速さ", &m_swordBobPerMeter, 0.1f, 1.6f, "%.2f 回/m");	// 1m 歩く間の揺れの回数(小=ゆっくり)
	if (ImGui::Button((const char*)u8"構えを既定値に戻す"))
	{
		m_holdHand = HOLD_HAND_DEFAULT; m_holdDir = HOLD_DIR_DEFAULT; m_holdRollDeg = HOLD_ROLL_DEFAULT;
	}

	// --- 溜め(長押し = Zornhut: 柄を前・刃を肩越しに後ろ)。パネル中は長押しできないので、姿勢を止めて見せる ---
	ImGui::SeparatorText((const char*)u8"溜め（長押し）");
	ImGui::Checkbox((const char*)u8"溜めの姿勢で止めて見る", &m_previewWind);
	ImGui::SliderFloat((const char*)u8"溜め：手：前", &m_windHand.x, 0.05f, 0.70f, "%.2f m");
	ImGui::SliderFloat((const char*)u8"溜め：手：右", &m_windHand.y, -0.20f, 0.50f, "%.2f m");
	ImGui::SliderFloat((const char*)u8"溜め：手：上", &m_windHand.z, -0.50f, 0.30f, "%.2f m");
	ImGui::SliderFloat((const char*)u8"溜め：刃の角度", &m_windDeg, -175.0f, -60.0f, "%.0f 度");	// -90=真横に立つ / より負=後ろへ倒れる(見えにくくなる)
	if (ImGui::Button((const char*)u8"溜めを既定値に戻す"))
	{
		m_windHand = WIND_HAND_DEFAULT; m_windDeg = WIND_DEG_DEFAULT;
	}

	// --- 柄: 刃の根元に対する鍔の位置 ---
	ImGui::SeparatorText((const char*)u8"柄");
	ImGui::SliderFloat((const char*)u8"柄の位置（刃に沿って）", &m_hiltSeat, -0.10f, 0.10f, "%.3f m");	// 正=切っ先の方へ(鍔が根元を覆う) / 負=根元から離す
	if (ImGui::Button((const char*)u8"柄を既定値に戻す")) m_hiltSeat = HILT_SEAT_DEFAULT;

	EndToolWindow();
}