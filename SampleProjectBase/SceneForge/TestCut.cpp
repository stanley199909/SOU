// Part of SceneForge: the test cut (tameshigiri). 2026-10-20 stage 1, 10-21 made a recipe step,
// 10-22 one focused strike instead of a combo.
// This file carries a UTF-8 BOM so the Japanese text compiles correctly under MSVC.
//
// The step (data: WeaponRecipe, state: TestCutStep):
//   tempering done -> the screen fades and the hilt is fitted (FitHilt); from now on the sword is
//   held in the hand, also while walking (low guard). At the dummy, E = stand ready (feet fixed,
//   free mouse look). Then:
//     hold  = wind up (Zornhut: hilt forward, blade back over the right shoulder) and FOCUS: the aim drifts with the
//             breath; at the end of the out-breath it is stillest (a glint on the tip) -- release then
//     release = the strike (Zornhau): one diagonal cut from the upper right to the lower left
//
// The rule (user 2026-11-01, one formula):
//   needed = strokes by the sword's grade (S 1, A 2, B 3, C 4)
//   each slash through the MIDDLE of the torso: gathered += power (0.5 .. 1.5, by how still the release was)
//   gathered >= needed -> the dummy is cut in two, the step is done.
// A slash short of that stops INSIDE the dummy, where its energy runs out against the real mesh's
// cross-section (CutTarget::Judge: area opened), quivers, and is pulled back out along the way it came in. The wound really opens: the upper part tips about where the blade
// stopped (CutTarget). There is one wound: later slashes that count go into it, wherever they were
// aimed in the middle. A slash off the middle gathers nothing and is not counted ("aim at the torso").
// The cut only ever happens through the middle, so it is never a chip.
//
// Feel (user 2026-10-21: "fast is not the same as satisfying" -- God of War (2018) / Capcom swords):
//   the weight comes from CONTRAST and from the target's reaction, not from raw speed:
//   a visible wind-up that cocks the blade on screen -> a swing that accelerates into the hit ->
//   a heavy, decelerating follow-through; the body leans into it (camera), the hit freezes for a
//   moment scaled by power (hit stop), straw bits fly out of the cut, the cut part is thrown along the
//   swing; a clean cut in two hangs a beat before the half slides off, in slow motion, with the
//   "一刀両断" brush stroke slammed onto the screen.
//
// Split of responsibilities:
//   here (SceneForge) = HOW the player swings: input, the swing animation, the strength, feedback;
//   CutTarget         = WHAT gets cut: shape, kinds, the middle of the torso, slicing, falling pieces.
//
// The swing is a procedural animation (no clips): a sword pose = where the guard (the hand) is +
// where the blade points + where the edge faces, built from the camera's axes along an arc.
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "CameraBase.h"
#include "Audio.h"
#include "InputActions.h"
#include "Gamepad.h"		// 斬鉄モード: 右スティックを倒して離す
#include "Haptics.h"
#include "AimSystem.h"
#include "LitRender.h"
#include "PropMaterials.h"
#include "TextureCache.h"
#include "Texture.h"
#include "MeshBuffer.h"
#include "DebugUI.h"
#include "Lerp.h"
#include "imgui.h"
#include "assimp/Importer.hpp"
#include "assimp/scene.h"
#include "assimp/postprocess.h"
#include "assimp/config.h"
#include <cmath>
#include <cstring>
#include <cctype>

using namespace DirectX;

namespace
{
    // --- assets (2026-10-29: Sketchfab CC BY models, prepared in Blender -- see CREDITS.txt). Missing files fall back to boxes. ---
    // Model files without the extension: the first of MODEL_EXTENSIONS that assimp can read is used.
    //   (2026-10-21: assimp could not parse the ChatGPT FBX -- "FBX-Parser ... unexpected data type" --
    //    so an OBJ / glTF export of the same model can simply be dropped next to it.)
    const char* const DUMMY_MODEL  = "Assets/Model/TestCut/medieval-combat-dummy/Medieval_Combat_Dummy";   // "Medieval Combat Dummy" (CaptainHC)
    const char* const HILT_MODEL   = "Assets/Model/TestCut/Longsword_Hilt";   // the LongSword of "Historical Swords set" (Clint Bellanger)
    const char* const MODEL_EXTENSIONS[] = { ".obj", ".glb", ".gltf", ".fbx" };
    const char* const SEVER_BRUSH  = "Assets/Model/TestCut/Ichitou_Ryoudan.png";   // 「一刀両断」 brush calligraphy
    const char* const HILT_GUARD_MESH = "Guard", * const HILT_GRIP_MESH = "Grip", * const HILT_POMMEL_MESH = "Pommel";
    const char* const HILT_METAL_KEY = "HiltMetal";   // PropMaterials: guard + pommel
    const char* const HILT_GRIP_KEY  = "HiltGrip";    // PropMaterials: the grip
    // A model in centimetres instead of metres would be ~100x too tall; anything taller than this
    // many times the expected height is taken to be in centimetres.
    const float CM_DETECT_FACTOR = 10.0f;
    const float CM_TO_M = 0.01f;

    // Base color images (the models' own textures, mapped by their UVs).
    const char* const DUMMY_TEX      = "Assets/Model/TestCut/medieval-combat-dummy/textures/Dummy_BaseColor_compressed.jpg";   // one atlas for all parts
    const char* const HILT_METAL_TEX = "Assets/Model/TestCut/historical-swords-set/textures/steel_diffuse.png";   // guard + pommel
    const char* const HILT_GRIP_TEX  = "Assets/Model/TestCut/historical-swords-set/textures/leather_darker.png";  // the grip
    // The cut faces sample the atlas where it shows the part's inside (uv: image left/top = 0). The scale keeps
    // a cut face as wide as the torso with its cross-beam (~0.9 m) inside that island of the atlas.
    const MeshSlicer::CapUv CAP_STRAW = { XMFLOAT2(0.655f, 0.28f), 0.06f };   // the grey hay island (top middle-right), its widest part
    const MeshSlicer::CapUv CAP_WOOD  = { XMFLOAT2(0.18f,  0.28f), 0.06f };   // the wooden plank island (upper left)

    // The armored dummy's breastplate (2026-12-08): "Low poly armor" (Rafilly, itch.io, free for games), fitted onto
    // the dummy in Blender = the same space as DUMMY_MODEL (Shrinkwrap out of the torso + Solidify = a closed shell),
    // its materials baked into one base color image. Missing file -> the box stand-in (BreastplateDef).
    const char* const ARMOR_MODEL = "Assets/Model/TestCut/breastplate/Breastplate";
    const char* const ARMOR_TEX   = "Assets/Model/TestCut/breastplate/Breastplate_BaseColor.png";
    const char* const ARMOR_KEY   = "CutArmor";   // PropMaterials
    // lift 1 mm: the fitted plate still passes through the straw torso in places (2026-12-16: 377 torso edges cross the
    //   steel, the arm stubs through its sides) -> where the two cut faces overlap, the steel one must win (no flicker)
    const float CAP_STEEL_LIFT = 0.001f;
    const MeshSlicer::CapUv CAP_STEEL = { XMFLOAT2(0.24f, 0.72f), 0.05f, CAP_STEEL_LIFT };   // a large plain steel island of the baked image (lower left)

    const float PLACE_DISTANCE = 1.6f;    // F4 "Place in front of me": metres ahead of the player

    // Layout of the box stand-in (and the expected heights of the model): parts STACKED along y,
    // never overlapping (2026-10-20 F5: nested parts made two caps on the same plane = z-fighting),
    // each starting PART_GAP above the last (touching faces would z-fight too).
    const float PART_GAP    = 0.002f;
    const float POST_TOP    = 0.553f;     // post + base: ground .. here (the prepared model's heights, 2026-10-29)
    const float WAIST_TOP   = 0.762f;     // hips: post .. here
    const float TORSO_TOP   = 1.470f;     // torso: waist .. here
    const float HEAD_TOP    = 1.800f;     // head: torso .. here (= the dummy's height)
    const float POST_HALF_W = 0.06f;
    const XMFLOAT2 WAIST_HALF(0.20f, 0.14f);
    const XMFLOAT2 TORSO_HALF(0.23f, 0.17f);
    const float HEAD_HALF_W = 0.13f;

    using Kind = CutTarget::PartKind;
    // Box spanning y0..y1 (with the gap at the bottom).
    CutTarget::PartDef Stacked(const char* mesh, const char* material, const char* image, float y0, float y1,
                               float halfX, float halfZ, Kind kind, bool core, const MeshSlicer::CapUv& capUv)
    {
        const float b = y0 + PART_GAP;
        return { mesh, material, image, XMFLOAT3(0.0f, (b + y1) * 0.5f, 0.0f), XMFLOAT3(halfX, (y1 - b) * 0.5f, halfZ),
                 kind, core, capUv };
    }

    // --- the strike (seconds). One decisive cut from the guard -- no combo (user 2026-10-22: the theme is
    //     "cut in two in one stroke"). Its weight comes from the contrast: a long, tense guard, then a
    //     swing that accelerates into the hit and drags through, then a slow return. ---
    const float RAISE_OVERSHOOT    = 1.4f;    // ease-out-back: the raise overshoots a little and settles (a "snap")
    const float SWING_SEC          = 0.16f;   // guard -> follow-through
    const float SWING_HIT_FRAC     = 0.5f;    // share of the swing before the hit (accelerating) ...
    const float SWING_IN_POW       = 1.6f;    // ... ease-in into the hit (fastest at the hit)
    const float SWING_OUT_POW      = 3.0f;    // ... then ease-out: the follow-through drags to a stop (weight)
    const float SWING_BLEND_FRAC   = 0.25f;   // share of the swing spent blending from the start pose into the arc
    const float RECOVER_SEC        = 0.60f;   // back to the low guard (slow = the sword is heavy, and the moment is over)
    // --- one decisive cut (2026-11-22 user: focus -> aim -> one cut). Hold Use = focus: the sword is raised slowly
    //     (a ritual) and the world slows down; aim with the crosshair and turn the edge's angle; let go = the cut. ---
    const float RITUAL_RAISE_SEC   = 1.0f;    // the slow raise while holding Use
    const float CUT_ANGLE_SPEED    = XMConvertToRadians(150.0f);   // rad/s the edge's angle turns at full A/D / left stick
    const float CUT_SIDESTEP_MAX   = 0.3f;    // m: how far Q/E (LB/RB) can shift the body sideways while focusing (optional)
    const float CUT_SIDESTEP_SPEED = 0.9f;    // m/s: how fast it shifts
    const float CUT_SIDE_RETURN_LAMBDA = 4.0f;// 1/s: back to the middle after the cut (frame-rate independent damping)
    const float FINISH_SLAM_FROM   = 2.0f;    // the "両断 N/4" banner at the end: slams in from this scale ...
    const float FINISH_SLAM_SHAKE  = 0.6f;    // ... and shakes the camera this much as it lands
    const float CUT_PRACTICE_RESET_SEC = 3.0f; // tutorial: after a cut, a new row of dummies stands this many seconds later
    // the free cutting after the result (2026-11-30 user): after a cut the pieces lie a moment, fade away, and the lost
    // part grows back out of the cut face (CutTarget::BeginRestore)
    const float FREE_CUT_RESTORE_DELAY_SEC = 1.5f;  // the cut is done (blade back) -> the restore starts (the pieces have landed)
    const float FREE_CUT_FADE_SEC          = 0.8f;  // the fallen pieces fade out (screen-door)
    const float FREE_CUT_GROW_SEC          = 1.0f;  // then the lost part grows back
    const float FREE_CUT_STRAW_INTERVAL    = 0.08f; // s between puffs of straw at the growing front
    const int   FREE_CUT_STRAW_COUNT       = 3;     // straws per puff (a light dusting, not a burst)
    // the cut line shown while focusing (through the crosshair, along the edge's angle): screen ratios
    const float CUT_LINE_HALF_RATIO = 0.30f;  // half its length (screen height)
    const float CUT_LINE_W_RATIO    = 0.0022f;// its width
    const float CUT_LINE_ARROW_RATIO = 0.018f;// the arrowhead at the end the blade travels to
    const ImU32 CUT_LINE_COL = IM_COL32(255, 245, 230, 170);
    // the hit stop lengths are tunable (m_cutHitstopCut / m_cutHitstopStuck, F5)
    // --- the blade's recoil spring (see the end of UpdateTestCutStation) ---
    const float RECOIL_STIFFNESS = 900.0f;   // k (1/s^2): sqrt(k) = 30 rad/s, a quick snap back
    const float RECOIL_DAMPING   = 24.0f;    // c (1/s): ~0.4 of critical (2 sqrt k) = it overshoots once and settles
    // (peak knock-back ~ kick / sqrt(k): 3.0 -> ~10 cm, 5.0 -> ~17 cm. 1.2 / 2.2 = 4 / 7 cm could not be felt, 2026-11-10)
    const float RECOIL_KICK_CUT   = 3.0f;    // m/s given at the hit: going through, a jolt
    const float RECOIL_KICK_STUCK = 5.0f;    // stopped dead: knocked back hard
    // --- not strong enough: the blade stops INSIDE, quivers, and is pulled back out (2026-10-29, user's design) ---
    // ... then it stays stuck for m_cutStuckSec ...
    const float STUCK_QUIVER_AMP  = 0.006f;  // ... quivering across the cut (m) ...
    const float STUCK_QUIVER_HZ    = 14.0f;   // ... this fast ...
    const float STUCK_QUIVER_DECAY = 10.0f;   // ... dying away (1/s, exp)
    // ... and takes m_cutPullSec to be pulled back out along the swing's path
    const float PULL_EASE_POW     = 2.0f;    // ease-in: slow while the straw holds the blade, then it comes free
    const float PULL_CLEAR         = 0.15f;   // m: pulled this far past where it went in (clear of the dummy)
    const float PULL_BACK          = 0.25f;   // m: the hands also draw back toward the body
    // --- the blade's push on the dummy (N s, CutTarget::Push -> it sways on its post) ---
    const float BITE_IMPULSE = 12.0f;   // the blade stops inside: all its momentum (~1.4 kg at ~9 m/s) goes into the dummy
    const float CUT_IMPULSE  = 4.0f;    // it goes through: only part of it
    const float PULL_IMPULSE = 5.0f;    // pulled out: the straw drags the dummy toward the player until the blade comes free
    const float THETA_SEARCH_LIMIT = XMConvertToRadians(80.0f);  // ThetaAtOffset searches the arc within this of the front
    const int   THETA_BISECT_STEPS = 24;
    const float STRIKE_CONE = XMConvertToRadians(35.0f);   // the dummy counts as "in front" within this angle of the view (the blade sweeps wide)

    // --- the swing arc ---
    // The blade turns in the plane spanned by the line of sight F and the swing direction s:
    //   dir(theta) = cos(theta) F + sin(theta) s
    // theta < 0 = raised on the side it comes from, 0 = straight at the target (the hit), > 0 = followed
    // through to the other side. The strike: Zornhau ("wrath strike") from the guard over the right
    // shoulder (Vom Tag) diagonally down to the lower left. Search: "Vom Tag longsword", "Zornhau".
    // The wind-up angle is tunable (m_windDeg, F5): Zornhut, the blade laid back over the right shoulder.
    const float ARC_FWD    = XMConvertToRadians(100.0f);   // follow-through angle
    const float HAND_RADIUS = 0.24f;   // the hand travels a smaller arc than the blade (m)
    const float HAND_FWD    = 0.30f;   // the arc's center is this far ahead of the eye
    const float HAND_DROP   = -0.20f;  // ... and this much below it
    const float HAND_SIDE   = 0.10f;   // ... and a little to the right (a right-handed swing)
    const float BLADE_ROLL  = XMConvertToRadians(35.0f);   // turn the flat a little toward the camera (else
                                                           // the blade is seen edge-on = a thin stick). Feel > exact edge alignment.

    // --- held guard (walking / not raised): the pose itself is tunable (m_holdHand / m_holdDir / m_holdRollDeg, F6) ---
    const float HOLD_BREATH_AMP   = 0.006f;   // m: the hands drift this much with the breath (standing still too)
    const float HOLD_BREATH_SPEED = 0.70f;    // noise time scale = a slow breath (same as the station camera's)
    const float HOLD_BREATH_SEED_X = 2.3f, HOLD_BREATH_SEED_Y = 6.9f;   // two independent drifts (any distinct values)
    const float HOLD_TIP_LAG      = 1.5f;     // the blade's direction turns against the hands' sway by this share (inertia)
    const int   AVOID_STEPS = 6;       // low guard / recover: lift the blade toward upright in this many steps while it would enter the dummy

    // --- the body behind the blade (camera) ---
    const float LEAN = 0.08f;          // rad: the view turns along the swing as the body commits
    const float LUNGE = 0.10f;         // m: the eye moves forward into the cut
    const float COIL = 0.35f;          // while in the guard, the body turns the other way by this share (the coil before the release)
    const float LEAN_LAMBDA = 22.0f;   // 1/s: how fast the lean follows (frame-rate independent damping)
    const float FOV_PUNCH_CUT = 0.07f, FOV_PUNCH_SEVER = 0.16f;   // share the view narrows on impact
    const float FOV_LAMBDA = 9.0f;

    // --- camera kick when the blade lands (rad, decays back) ---
    const float KICK_CUT    = 0.06f;   // along the swing (follows through)
    const float KICK_STUCK  = 0.04f;   // along the swing, then it stops dead
    const float KICK_LAMBDA = 16.0f;

    // --- the cut part is thrown along the swing (x CutTarget::pushSpeed) ---
    const float PUSH_SCALE = 3.0f;   // 2026-11-10: 1.8 let the cut-off half slump; now it is thrown off

    // --- straw bits knocked out where the blade goes in (light chaff, Particles::SpawnStraw) ---
    const int   STRAW_CUT = 150, STRAW_STUCK = 34, STRAW_PULL = 14;   // a cut in two bursts the straw open
    const float STRAW_SPREAD = 0.9f, STRAW_SPEED_MIN = 0.6f, STRAW_SPEED_MAX = 2.4f;

    // --- weapon trail ---
    const int   TRAIL_SEGMENTS = 24;          // samples along the arc
    const float TRAIL_ARC      = XMConvertToRadians(130.0f);   // longest streak behind the blade
    const float TRAIL_INNER    = 0.30f;       // the streak starts this share of the blade out from the guard
    const float TRAIL_FADE_SEC = 0.20f;       // after the swing it fades out in this time
    const XMFLOAT4 TRAIL_COLOR(1.0f, 0.88f, 0.70f, 1.0f);

    // --- feedback ---
    const float SWING_VOLUME = 0.85f;     // the whoosh, at the release
    const float SEVER_VOLUME = 1.0f;      // it goes through, exactly at the hit
    // ... layered with the "piang" the cut through the armor used to make (SE_COLD raised; 2026-11-09 user:
    // the straw cut alone lacked punch. Not the anvil clang: that was the bounce off metal)
    const float SEVER_PIANG_VOLUME = 0.7f, SEVER_PIANG_PITCH = 1.1f;
    const float BITE_VOLUME  = 0.9f;      // the blade stops in the straw
    const float PULL_VOLUME  = 0.6f;      // pulled out
    const float FALL_VOLUME  = 0.9f;      // the upper part hits the ground
    const float CUT_SHAKE = 0.9f, STUCK_SHAKE = 0.7f;           // camera shake (m_shake)
    // the impact frame: the screen flashes white for an instant as the dummy is cut in two (a common
    // action-game cue for "a decisive hit"; search: "impact frame", "hit flash")
    const float SEVER_FLASH_SEC = 0.12f, SEVER_FLASH_ALPHA = 0.45f;
    // controller rumble = the most direct sensation of the test cut (2026-11-10 user: "too weak, make it the
    // strongest"). Both motors + the right trigger at full; held flat at full for the whole hit stop
    // (RUMBLE_HITSTOP_HOLD, UpdateTestCutStation), then the pulse fades out over *_SEC.
    const Rumble RUMBLE_CUT    = { 1.0f, 1.0f, 0.0f, 1.0f };
    const Rumble RUMBLE_STUCK  = { 1.0f, 1.0f, 0.0f, 1.0f };
    const Rumble RUMBLE_SEVER  = { 1.0f, 1.0f, 1.0f, 1.0f };   // cut in two: both triggers too = the whole pad
    const Rumble RUMBLE_HITSTOP_HOLD = { 1.0f, 1.0f, 0.0f, 1.0f };
    const float RUMBLE_CUT_SEC = 0.45f, RUMBLE_STUCK_SEC = 0.40f, RUMBLE_SEVER_SEC = 0.70f;
    const unsigned int VOICE_COL = IM_COL32(255, 200, 90, 255);   // the smith's mutter (same color as the other lines)

    // --- what one cut can get through: the grade (6c, 2026-11 review: the forged quality comes back as sharpness) ---
    // A cut has a budget counted in dummies. Going nearest-first along the row, each dummy the plane crosses costs 1
    // (+ CUT_STEEL_COST if it crosses the armor). Where the budget runs out, the blade stops inside that dummy, as deep
    // as the rest of the budget reaches (the cut-off share of its real cross-section, CutTarget::Judge).
    // 2026-11-25 F5: the first version priced each dummy by its measured area -- a long diagonal cost more than one
    // "dummy", so even the first one could stop the blade. Counting dummies is predictable.
    // 2026-11-30 (user, after F5: an A sword with S quench / S temper still could not cut the row = too hard):
    // S and A cut all 3 (the difference is the feel: S goes through with no hit stop + slow motion, A stops for a beat
    // in the steel), B cuts two and stops in the armor, C cuts one. The armored one costs 1 + CUT_STEEL_COST = 3.
    struct CutBudget { char grade; float dummies; };
    const CutBudget CUT_BUDGETS[] = {
        { 'S', 99.0f },   // S: through everything, the armor too
        { 'A', 5.0f  },   // the whole row: 1 + 1 + (1 + steel) = 5
        { 'B', 2.5f  },   // two straw dummies, then it bites a little into the armored one
        { 'C', 1.5f  },   // one, then stops halfway through the second
    };
    const float CUT_BUDGET_TUTORIAL = 99.0f;   // the tutorial: every cut goes through (practice, never a failure)
    float CutBudgetDummies(char grade)
    {
        for (const CutBudget& b : CUT_BUDGETS) if (b.grade == grade) return b.dummies;
        return CUT_BUDGETS[_countof(CUT_BUDGETS) - 1].dummies;   // an unknown letter: the lowest
    }
    const float CUT_STEEL_COST = 2.0f;   // crossing the armor costs this many dummies more
    // S: the blade goes through without a hit stop and follows through, then the world drifts in slow motion
    const float S_SLOWMO_SEC = 0.9f, S_SLOWMO_SCALE = 0.25f;
    const float CUT_HOLD_SEC = 0.25f;    // a cut-off half hangs this long before it slides (the film "beat")
    const float BANNER_SLAM_SEC  = 0.18f;   // scale-down time of the slam
    const float BANNER_SLAM_BACK = 1.7f;    // ease-out-back: overshoots smaller then settles (the "thud")
    const float BANNER_HOLD_SEC  = 2.0f;    // then stays ...
    const float BANNER_FADE_SEC  = 0.4f;    // ... and fades
    const float BANNER_Y         = 0.38f;   // vertical position (screen-height ratio)
    const float BANNER_W         = 0.62f;   // brush image width (screen-width ratio)
    const float BANNER_TEXT_H    = 0.075f;  // text height (screen-height ratio)
    const float BANNER_SLAM_VOLUME = 1.0f;  // as it lands

    // Share of the blade length searched at each end to tell the tip (narrow) from the tang end (wide).
    const float TIP_END_FRAC = 0.1f;

    XMVECTOR Orthonormal(FXMVECTOR v, FXMVECTOR against)   // v minus its part along 'against', length 1
    {
        XMVECTOR o = XMVectorSubtract(v, XMVectorScale(against, XMVectorGetX(XMVector3Dot(v, against))));
        const float SMALL = 1e-8f;
        if (XMVectorGetX(XMVector3LengthSq(o)) < SMALL) return XMVector3Orthogonal(against);
        return XMVector3Normalize(o);
    }

    std::shared_ptr<MeshBuffer> UploadMesh(const MeshSlicer::Mesh& m)
    {
        MeshBuffer::Description d = {};
        d.pVtx = m.verts.data(); d.vtxSize = sizeof(MeshSlicer::Vertex); d.vtxCount = (UINT)m.verts.size();
        d.pIdx = m.indices.data(); d.idxSize = sizeof(uint32_t); d.idxCount = (UINT)m.indices.size();
        d.isWrite = false; d.topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        return std::make_shared<MeshBuffer>(d);
    }

    void Append(MeshSlicer::Mesh& dst, const MeshSlicer::Mesh& src)
    {
        const uint32_t base = (uint32_t)dst.verts.size();
        dst.verts.insert(dst.verts.end(), src.verts.begin(), src.verts.end());
        for (uint32_t i : src.indices) dst.indices.push_back(base + i);
    }

    bool ContainsNoCase(const char* text, const char* word)
    {
        const size_t n = strlen(word);
        for (const char* p = text; *p; ++p)
        {
            size_t k = 0;
            while (k < n && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)word[k])) ++k;
            if (k == n) return true;
        }
        return false;
    }

    // Read every mesh of a model into slicer meshes, keyed by mesh name (left-handed like the other
    // models, vertices pre-transformed, identical vertices joined = an indexed closed surface).
    // basePath has no extension: MODEL_EXTENSIONS are tried in order. error = why nothing was read.
    // expectedHeight: the unit check (see CM_DETECT_FACTOR); 0 = no check.
    struct NamedMesh { std::string name; MeshSlicer::Mesh mesh; };
    std::vector<NamedMesh> LoadMeshes(const char* basePath, float expectedHeight, std::string& error)
    {
        std::vector<NamedMesh> out;
        Assimp::Importer imp;
        // Pre-transforming would MERGE meshes that share a material (all 4 parts came out as one mesh,
        // 2026-10-22). Keeping the hierarchy keeps each part its own mesh.
        imp.SetPropertyBool(AI_CONFIG_PP_PTV_KEEP_HIERARCHY, true);
        const unsigned int flags = aiProcess_Triangulate | aiProcess_ConvertToLeftHanded | aiProcess_PreTransformVertices
                                 | aiProcess_JoinIdenticalVertices;
        const aiScene* sc = nullptr;
        error.clear();
        for (const char* ext : MODEL_EXTENSIONS)
        {
            const std::string path = std::string(basePath) + ext;
            FILE* fp = nullptr;
            if (fopen_s(&fp, path.c_str(), "rb") != 0 || !fp) continue;   // no such file
            fclose(fp);
            sc = imp.ReadFile(path, flags);
            if (sc) break;
            error += std::string(ext) + ": " + imp.GetErrorString() + "  ";
        }
        if (!sc) { if (error.empty()) error = "no model file"; return out; }
        float minY = FLT_MAX, maxY = -FLT_MAX;
        for (unsigned int m = 0; m < sc->mNumMeshes; ++m)
        {
            const aiMesh* me = sc->mMeshes[m];
            NamedMesh nm;
            nm.name = me->mName.C_Str();
            for (unsigned int j = 0; j < me->mNumVertices; ++j)
            {
                MeshSlicer::Vertex v;
                v.pos = XMFLOAT3(me->mVertices[j].x, me->mVertices[j].y, me->mVertices[j].z);
                const aiVector3D n = me->HasNormals() ? me->mNormals[j] : aiVector3D(0, 1, 0);
                v.normal = XMFLOAT3(n.x, n.y, n.z);
                const aiVector3D uv = me->HasTextureCoords(0) ? me->mTextureCoords[0][j] : aiVector3D(0, 0, 0);
                v.uv = XMFLOAT2(uv.x, uv.y);
                nm.mesh.verts.push_back(v);
                minY = fminf(minY, v.pos.y); maxY = fmaxf(maxY, v.pos.y);
            }
            for (unsigned int f = 0; f < me->mNumFaces; ++f)
            {
                const aiFace& fa = me->mFaces[f];
                if (fa.mNumIndices != 3) continue;
                for (int k = 0; k < 3; ++k) nm.mesh.indices.push_back(fa.mIndices[k]);
            }
            out.push_back(std::move(nm));
        }
        if (expectedHeight > 0.0f && maxY - minY > expectedHeight * CM_DETECT_FACTOR)
            for (NamedMesh& nm : out)
                for (MeshSlicer::Vertex& v : nm.mesh.verts) v.pos = XMFLOAT3(v.pos.x * CM_TO_M, v.pos.y * CM_TO_M, v.pos.z * CM_TO_M);
        return out;
    }
}

// The dummy, local space: the foot of the post at the origin, y up, metres. Mesh names = the model's.
const CutTarget::PartDef SceneForge::CUT_PARTS[] = {
    //       mesh     material     image      bottom      top        half x        half z        kind         core   cut face
    Stacked("Post",  "CutDummy",  DUMMY_TEX, 0.0f,       POST_TOP,  POST_HALF_W,  POST_HALF_W,  Kind::Stand, false, CAP_WOOD),    // holds it up
    Stacked("Hips",  "CutDummy",  DUMMY_TEX, POST_TOP,   WAIST_TOP, WAIST_HALF.x, WAIST_HALF.y, Kind::Body,  false, CAP_STRAW),   // the hips
    Stacked("Torso", "CutDummy",  DUMMY_TEX, WAIST_TOP,  TORSO_TOP, TORSO_HALF.x, TORSO_HALF.y, Kind::Body,  true,  CAP_STRAW),   // the torso = the goal
    Stacked("Head",  "CutDummy",  DUMMY_TEX, TORSO_TOP,  HEAD_TOP,  HEAD_HALF_W,  HEAD_HALF_W,  Kind::Body,  false, CAP_STRAW),   // the head
};
const int SceneForge::NUM_CUT_PARTS = _countof(SceneForge::CUT_PARTS);

//--- The stand-in breastplate of the armored dummy (until the armor model arrives): a thin steel box just in front of
//    the torso (the side the player faces = local +Z), as wide and a little shorter than the torso. Its own part, not
//    overlapping the torso (two cut faces on one plane would z-fight). The torso's front is read from the model when
//    there is one (else the box stand-in's size).
CutTarget::PartDef SceneForge::BreastplateDef() const
{
    if (!m_cutArmorMesh.Empty())   // the fitted model: its box only matters as the slicer's fallback, so take its bounds
    {
        XMFLOAT3 lo(FLT_MAX, FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX, -FLT_MAX);
        for (const MeshSlicer::Vertex& v : m_cutArmorMesh.verts)
        {
            lo = XMFLOAT3(fminf(lo.x, v.pos.x), fminf(lo.y, v.pos.y), fminf(lo.z, v.pos.z));
            hi = XMFLOAT3(fmaxf(hi.x, v.pos.x), fmaxf(hi.y, v.pos.y), fmaxf(hi.z, v.pos.z));
        }
        return { "Breastplate", ARMOR_KEY, ARMOR_TEX,
                 XMFLOAT3(0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)),
                 XMFLOAT3(0.5f * (hi.x - lo.x), 0.5f * (hi.y - lo.y), 0.5f * (hi.z - lo.z)),
                 Kind::Steel, false, CAP_STEEL };
    }
    const float PLATE_THICK  = 0.012f;   // m: plate steel
    const float PLATE_GAP    = 0.004f;   // m: off the straw (no touching faces)
    const float PLATE_W_FRAC = 0.95f;    // share of the torso's width it covers
    const float PLATE_H_FRAC = 0.80f;    // share of the torso's height it covers (centered)
    const int   TORSO = 2;               // CUT_PARTS row of the torso
    float front = TORSO_HALF.y, halfW = TORSO_HALF.x;
    if ((int)m_cutModelParts.size() > TORSO && !m_cutModelParts[TORSO].verts.empty())
    {
        float zMax = -FLT_MAX, xMin = FLT_MAX, xMax = -FLT_MAX;
        for (const MeshSlicer::Vertex& v : m_cutModelParts[TORSO].verts) { zMax = fmaxf(zMax, v.pos.z); xMin = fminf(xMin, v.pos.x); xMax = fmaxf(xMax, v.pos.x); }
        front = zMax; halfW = 0.5f * (xMax - xMin);
    }
    const float halfH = 0.5f * (TORSO_TOP - WAIST_TOP) * PLATE_H_FRAC;
    CutTarget::PartDef d = { "Breastplate", HILT_METAL_KEY, HILT_METAL_TEX,
                             XMFLOAT3(0.0f, 0.5f * (WAIST_TOP + TORSO_TOP), front + PLATE_GAP + PLATE_THICK * 0.5f),
                             XMFLOAT3(halfW * PLATE_W_FRAC, halfH, PLATE_THICK * 0.5f),
                             Kind::Steel, false, CAP_WOOD };
    return d;
}

//====================================================================
//  models
//====================================================================
//--- The dummy's parts from the model, matched to CUT_PARTS by mesh name. Done once; a part the
//    model does not have stays a box.
void SceneForge::LoadCutModels()
{
    if (m_cutModelsLoaded) return;
    m_cutModelsLoaded = true;
    m_cutModelParts.assign(NUM_CUT_PARTS, MeshSlicer::Mesh());
    for (NamedMesh& nm : LoadMeshes(DUMMY_MODEL, HEAD_TOP, m_cutModelError))
        for (int i = 0; i < NUM_CUT_PARTS; ++i)
            if (m_cutModelParts[i].Empty() && ContainsNoCase(nm.name.c_str(), CUT_PARTS[i].meshName))
                m_cutModelParts[i] = std::move(nm.mesh);
    m_cutModelFound = 0;
    for (const MeshSlicer::Mesh& m : m_cutModelParts) if (!m.Empty()) ++m_cutModelFound;

    m_cutArmorMesh = MeshSlicer::Mesh();
    for (NamedMesh& nm : LoadMeshes(ARMOR_MODEL, 0.0f, m_cutArmorError))
        if (ContainsNoCase(nm.name.c_str(), "Breastplate")) Append(m_cutArmorMesh, nm.mesh);
}

//--- The hilt: guard + pommel (metal) and grip, from the model or boxes.
void SceneForge::BuildHilt()
{
    MeshSlicer::Mesh metal, grip;
    for (NamedMesh& nm : LoadMeshes(HILT_MODEL, 0.0f, m_hiltModelError))
    {
        if (ContainsNoCase(nm.name.c_str(), HILT_GRIP_MESH)) Append(grip, nm.mesh);
        else if (ContainsNoCase(nm.name.c_str(), HILT_GUARD_MESH) || ContainsNoCase(nm.name.c_str(), HILT_POMMEL_MESH)) Append(metal, nm.mesh);
    }
    if (metal.Empty() || grip.Empty())   // no model: boxes in the same frame (origin = guard, +y = toward the tip)
    {
        const XMFLOAT3 GUARD_HALF(0.11f, 0.015f, 0.022f);
        const float GRIP_LEN = 0.20f, GRIP_HALF_W = 0.018f, POMMEL_HALF = 0.03f;
        metal = MakeBoxMesh(XMFLOAT3(0.0f, -GUARD_HALF.y, 0.0f), GUARD_HALF);
        Append(metal, MakeBoxMesh(XMFLOAT3(0.0f, -(2.0f * GUARD_HALF.y + GRIP_LEN + POMMEL_HALF), 0.0f), XMFLOAT3(POMMEL_HALF, POMMEL_HALF, POMMEL_HALF)));
        grip = MakeBoxMesh(XMFLOAT3(0.0f, -(2.0f * GUARD_HALF.y + GRIP_LEN * 0.5f), 0.0f), XMFLOAT3(GRIP_HALF_W, GRIP_LEN * 0.5f, GRIP_HALF_W));
    }
    m_hiltMetal = UploadMesh(metal);
    m_hiltGrip  = UploadMesh(grip);
}

//====================================================================
//  reset / per-frame
//====================================================================
void SceneForge::ResetTestCut()
{
    // The meshes are only marked for rebuilding (next update). ResetRunState also runs at
    // shutdown, where creating GPU buffers would be wasted (or unsafe).
    m_cutNeedsBuild  = true;
    m_resultPending  = false;
    m_cutLookYaw = m_cutLookPitch = 0.0f;   // 新しい一回の始まり: 藁人形の正面から
    ResetCutSwing();
}

//--- The swing and its aftermath back to "ready" (the dummies themselves are not touched). After a free cut's
//    restore the dummies are whole already, so only this part runs (no rebuild).
void SceneForge::ResetCutSwing()
{
    m_cutRestoring   = false;
    m_cutStrawAcc    = 0.0f;
    m_cutStrikes     = 0;
    m_cutSevered     = false;
    // 視線(m_cutLookYaw/Pitch)はここで戻さない: 自由な試し切りで藁人形が生え戻るたびに準心が藁人形の正面へ
    //   引き戻されて不快だった(2026-12-08 ユーザー)。正面へ戻すのは工位に入った時(CameraAim.cpp)と ResetTestCut だけ
    m_slashPhase   = SlashPhase::Idle;
    m_plan         = StrikePlan{};
    m_stuckTime    = 0.0f;
    m_slashT = m_slashHitstop = 0.0f;
    m_swordRecoil = m_swordRecoilVel = 0.0f;
    m_slashStruck  = false;
    m_trailAlpha   = 0.0f;
    m_cutKick      = XMFLOAT2(0.0f, 0.0f);
    m_cutLean = m_cutFovPunch = m_cutSlowmo = 0.0f;
    m_cutBannerAt  = -1.0f;
    m_cutPracticeResetAt = -1.0f;
    m_cutSide = 0.0f;
    m_cutAngle = atan2f(-sinf(m_cutSlashTilt), -cosf(m_cutSlashTilt));   // the first angle: Zornhau, upper right -> lower left
}

//--- Where dummy i stands: the first one at m_cutPosXZ, the rest in a row behind it, away from where the
//    player stands (the player always stands in front of the first one, see SetupStationView).
XMFLOAT3 SceneForge::CutDummyFoot(int i)
{
    // Straight back from the first one, each one stepped the same way sideways (CUT_ROW_JOG): the row is one tidy
    // diagonal line (2026-12-16; the old zig-zag looked untidy from the side) and the heads behind can be seen. The cut plane runs level-forward (PlanStrike), so a row straight behind is crossed at the aimed
    // height all along: aim at the first torso and the cut reaches all four (if the sword is good enough).
    const float back = CUT_ROW_SPACING * (float)i;
    const float side = CUT_ROW_JOG * (float)i;
    const float s = sinf(m_cutYaw), c = cosf(m_cutYaw);   // front = (s, 0, c) points at the player; its side = (c, 0, -s)
    return XMFLOAT3(m_cutPosXZ[0] - s * back + c * side, CutGroundY(), m_cutPosXZ[1] - c * back - s * side);
}

//--- The nearest standing dummy of the row along a ray (world): its index, -1 if none. t = distance along the ray.
int SceneForge::CutRowRayHit(const XMFLOAT3& origin, const XMFLOAT3& dir, float& t) const
{
    int best = -1;
    for (int i = 0; i < CUT_DUMMY_COUNT; ++i)
    {
        float ti = 0.0f;
        if (m_cutTargets[i].RayHit(origin, dir, ti) && (best < 0 || ti < t)) { best = i; t = ti; }
    }
    return best;
}

//--- How many dummies of the row have been cut in two (the result: "両断 N/4").
int SceneForge::CutSeveredCount() const
{
    int n = 0;
    for (const CutTarget& t : m_cutTargets) if (t.Severed()) ++n;
    return n;
}

//--- The bounding box of every standing dummy of the row together (interaction prompt / range).
bool SceneForge::CutRowBox(XMFLOAT3& mn, XMFLOAT3& mx) const
{
    bool any = false;
    for (const CutTarget& t : m_cutTargets)
    {
        XMFLOAT3 a, b;
        if (!t.WorldBox(a, b)) continue;
        if (!any) { mn = a; mx = b; any = true; continue; }
        mn = XMFLOAT3(fminf(mn.x, a.x), fminf(mn.y, a.y), fminf(mn.z, a.z));
        mx = XMFLOAT3(fmaxf(mx.x, b.x), fmaxf(mx.y, b.y), fmaxf(mx.z, b.z));
    }
    return any;
}

//--- The ground the dummy stands on: the top of the outdoor ground, which lies lower than the cottage floor
//    (m_walkFloorY). 2026-11-09 F5: placed on the walking floor, the dummy floated ~16 cm above the grass.
//    No outdoor ground -> the walking floor.
float SceneForge::CutGroundY()
{
    const char* const OUTDOOR_GROUND_KEY = "StOutdoorGround";
    Prop* g = GetProp(OUTDOOR_GROUND_KEY);
    XMFLOAT3 mn, mx;
    return (g && PropWorldBox(*g, mn, mx)) ? mx.y : m_walkFloorY;
}

//--- Time scale of the test cut: 0 during the hit stop, slow motion after a clean cut. Real seconds keep the timers.
float SceneForge::TestCutTimeScale() const
{
    if (m_slashHitstop > 0.0f) return 0.0f;   // the hit stop: the whole test cut stands still
    float s = (m_cutSlowmo > 0.0f) ? m_cutSlowmoScale : 1.0f;
    if (FocusSlowsWorld()) s = fminf(s, m_focusTimeScale);   // focusing: the world moves slowly (the blade and the view do not, see UpdateTestCutStation)
    return s;
}

//--- The world is slowed while focusing and while the released blade is on its way (until it lands).
bool SceneForge::FocusSlowsWorld() const
{
    return m_slashPhase == SlashPhase::Focus || (m_slashPhase == SlashPhase::Swing && !m_slashStruck);
}

//--- The one cut hit something: the test cut is over (TestCutStep), and the count lands as a banner: 「両断 N/4」.
void SceneForge::FinishTestCut()
{
    m_cutSevered     = true;
    m_cutRecordSevered = CutSeveredCount();   // the record (the result card). The free cuts at the result do not change it
    m_cutBannerAt    = m_time;
    m_cutBannerBrush = (CutSeveredCount() >= CUT_DUMMY_COUNT);   // the whole row in one cut = the 「一刀両断」 brush; else the count 「両断 N/4」
    m_cutBannerSlam  = FINISH_SLAM_FROM;
    m_cutBannerShake = FINISH_SLAM_SHAKE;
    m_cutBannerLanded = false;
}

//--- After the one cut of the run (the last step) and its banner: the record is written now (so leaving the result early
//    loses nothing), then behind a fade the result in the smithy plays (FinishGame -> StartResultStage).
//    2026-11-30 user: the smithy result gives the sense of achievement; from it the player may go and cut freely
//    at any time (UpdateResult -> StartFreeCut). The record (m_cutRecordSevered) was set by the one cut.
void SceneForge::BeginCutResult()
{
    WritePlaytestLog();
    UpdateBestRecord();
    m_resultPending = true;   // the fade to the result starts as soon as no other fade is running (UpdateTestCut)
}

//--- From the smithy result (Use, at any moment, also during its show): back to the dummies to cut for fun.
//    Only the smithy show (the sword on the anvil, its camera) is left behind: the record card keeps playing on the
//    same clock over the test cut, and the music with it (2026-11-30 user). No grade banner, no record change; after
//    each cut the fallen pieces fade and the dummies grow back (AfterCut -> UpdateTestCut). Confirm: skip / title.
void SceneForge::StartFreeCut()
{
    Audio::Play(Audio::SE_UI_CONFIRM, UI_CONFIRM_VOLUME);
    m_fade.Transition([this] {
        m_state       = GAME_PLAY;
        m_resultAtCut = true;                   // = the free cutting
        m_station     = Station::TestCut;       // the result laid the sword on the anvil: it is back in the hand
        m_workAt      = Station::TestCut;
        m_carrying    = false;
        m_walkMode    = false;
        m_modeTrans   = ModeTrans::None;
        SetupStationView(Station::TestCut);
        ResetTestCut();                         // a whole row, the sword lowered (m_resultTime runs on: the card)
    });
}

//--- The best record (the title shows it: a reason to play again, 2026-11 review). Kept in a small text file so it
//    survives a restart: "grade <letter>" and "severed <n>". The two are best separately (the best grade and the most
//    dummies cut in two need not come from the same run).
namespace
{
    const char* const BEST_RECORD_PATH = "Assets/best_record.txt";
    int GradeRank(char g) { const char* order = "CBAS"; const char* p = g ? strchr(order, g) : nullptr; return p ? (int)(p - order) : -1; }
}

void SceneForge::LoadBestRecord()
{
    m_bestGrade = 0; m_bestSevered = 0;
    FILE* fp = nullptr;
    if (fopen_s(&fp, BEST_RECORD_PATH, "r") != 0 || !fp) return;
    char key[32]; char letter = 0; int n = 0;
    while (fscanf_s(fp, "%31s", key, (unsigned)sizeof(key)) == 1)
    {
        if (strcmp(key, "grade") == 0 && fscanf_s(fp, " %c", &letter, 1) == 1 && GradeRank(letter) >= 0) m_bestGrade = letter;
        else if (strcmp(key, "severed") == 0 && fscanf_s(fp, "%d", &n) == 1) m_bestSevered = (n < CUT_DUMMY_COUNT) ? n : CUT_DUMMY_COUNT;   // a record from a longer row (4 dummies before 2026-11-30) must not read "4/3"
    }
    fclose(fp);
}

void SceneForge::UpdateBestRecord()
{
    if (CutPractice()) return;   // the tutorial is practice, not a record
    const char g = GradeLetter();
    bool changed = false;
    if (GradeRank(g) > GradeRank(m_bestGrade)) { m_bestGrade = g; changed = true; }
    if (m_cutRecordSevered > m_bestSevered)    { m_bestSevered = m_cutRecordSevered; changed = true; }
    if (!changed) return;
    FILE* fp = nullptr;
    if (fopen_s(&fp, BEST_RECORD_PATH, "w") != 0 || !fp) return;
    fprintf(fp, "grade %c\nsevered %d\n", m_bestGrade, m_bestSevered);
    fclose(fp);
}

//--- The cut is over (the swing, or the pull-out of a stuck blade). It hit something = the test is done;
//    it cut only air = lower the sword and try again (the reward is not taken away by a bad aim).
void SceneForge::AfterCut()
{
    if (m_plan.cutSomething && m_resultAtCut)
    {
        // The free cutting after the result (2026-11-30 user): no count, no grade -- just let the pieces fall, then
        // they fade and the dummies grow back (UpdateTestCut)
        m_cutPracticeResetAt = m_time + FREE_CUT_RESTORE_DELAY_SEC;
    }
    else if (m_plan.cutSomething && CutRepeats())
    {
        // The tutorial (practice): show the count, let the halves fall, then a fade puts a new row up (UpdateTestCut).
        // The course counts as learned (its ✓).
        m_cutBannerAt    = m_time;
        m_cutBannerBrush = (CutSeveredCount() >= CUT_DUMMY_COUNT);
        m_cutBannerSlam  = FINISH_SLAM_FROM;
        m_cutBannerShake = FINISH_SLAM_SHAKE;
        m_cutBannerLanded = false;
        m_cutPracticeResetAt = m_time + CUT_PRACTICE_RESET_SEC;
        if (CutPractice() && m_courseIdx >= 0 && m_courseIdx < (int)m_courseDone.size()) m_courseDone[m_courseIdx] = true;
    }
    else if (m_plan.cutSomething) FinishTestCut();
    else Say((const char*)u8"空を斬った…", VOICE_COL);
    BeginSlashPhase(SlashPhase::Recover);
}

//--- While focusing: the cut line through the crosshair at the edge's angle, with an arrowhead at the end the
//    blade travels to. The cut always goes through the crosshair; only its angle is chosen (as in MGR's blade mode).
void SceneForge::DrawCutLine()
{
    if (m_slashPhase != SlashPhase::Focus || !SwordAtStation()) return;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImDrawList* dl = HudDrawList();
    const ImVec2 c(disp.x * 0.5f, disp.y * 0.5f);
    const float half = disp.y * CUT_LINE_HALF_RATIO;
    const ImVec2 d(cosf(m_cutAngle), -sinf(m_cutAngle));   // screen: y goes down
    const ImVec2 from(c.x - d.x * half, c.y - d.y * half), to(c.x + d.x * half, c.y + d.y * half);
    dl->AddLine(from, to, CUT_LINE_COL, disp.y * CUT_LINE_W_RATIO);
    const float a = disp.y * CUT_LINE_ARROW_RATIO;
    const ImVec2 n(-d.y, d.x);   // across the line
    dl->AddTriangleFilled(ImVec2(to.x + d.x * a, to.y + d.y * a), ImVec2(to.x + n.x * a * 0.6f, to.y + n.y * a * 0.6f),
                          ImVec2(to.x - n.x * a * 0.6f, to.y - n.y * a * 0.6f), CUT_LINE_COL);
}

void SceneForge::UpdateTestCut(float tick)
{
    if (m_cutNeedsBuild)
    {
        LoadCutModels();
        for (int i = 0; i < CUT_DUMMY_COUNT; ++i)
        {
            if (i != CUT_ARMORED_DUMMY) { m_cutTargets[i].Build(CUT_PARTS, NUM_CUT_PARTS, &m_cutModelParts); continue; }
            // The last dummy wears steel (2026-11 review: a stronger target for the sense of achievement; only a
            // good sword gets through). The fitted breastplate model, its own part over the torso (worn, not merged).
            std::vector<CutTarget::PartDef> defs(CUT_PARTS, CUT_PARTS + NUM_CUT_PARTS);
            std::vector<MeshSlicer::Mesh>   meshes = m_cutModelParts;
            defs.push_back(BreastplateDef());
            meshes.push_back(m_cutArmorMesh);   // empty (no file) = the box stand-in
            m_cutTargets[i].Build(defs.data(), (int)defs.size(), &meshes);
        }
        m_cutNeedsBuild = false;
    }
    for (int i = 0; i < CUT_DUMMY_COUNT; ++i)
    {
        CutTarget& t = m_cutTargets[i];
        t.SetTuning(m_cutParams);                      // one set of tunables for the whole row (F5 tunes them all)
        t.SetPlacement(CutDummyFoot(i), m_cutYaw);     // follows F4 "place in front of me"
        t.Update(tick * TestCutTimeScale());
        XMFLOAT3 landedAt;
        if (t.TakeLanded(landedAt)) Audio::PlayAt(Audio::SE_CUT_FALL, landedAt, FALL_VOLUME);
    }
    if (m_cutSlowmo > 0.0f && m_slashHitstop <= 0.0f) m_cutSlowmo -= tick;   // the slow motion starts after the freeze (it is not eaten by it)
    // the one cut is over and recorded: behind a fade, the smithy result (a fade already running is waited out, not lost)
    if (m_resultPending && !m_fade.IsBusy())
    {
        m_resultPending = false;
        m_fade.Transition([this] { FinishGame(); });
    }
    // the free cutting after the result: the pieces have fallen -> they fade and every dummy grows back (CutTarget::BeginRestore)
    if (m_resultAtCut && m_cutPracticeResetAt >= 0.0f && m_time >= m_cutPracticeResetAt)
    {
        m_cutPracticeResetAt = -1.0f;
        for (CutTarget& t : m_cutTargets) t.BeginRestore(FREE_CUT_FADE_SEC, FREE_CUT_GROW_SEC);
        m_cutRestoring = true;
    }
    if (m_cutRestoring)
    {
        // the growing front sheds a little straw (it hides the seam where the part is still being revealed)
        m_cutStrawAcc += tick;
        const bool shed = (m_cutStrawAcc >= FREE_CUT_STRAW_INTERVAL);
        if (shed) m_cutStrawAcc = 0.0f;
        bool any = false;
        for (const CutTarget& t : m_cutTargets)
        {
            if (t.Restoring()) any = true;
            XMFLOAT3 front, out;
            if (shed && t.Growing(front, out))
                m_particles.SpawnStraw(front, out, STRAW_SPREAD, FREE_CUT_STRAW_COUNT, STRAW_SPEED_MIN, STRAW_SPEED_MAX, CutGroundY());
        }
        if (!any) ResetCutSwing();   // whole again: ready for the next cut
    }
    // tutorial practice: the halves have fallen -> behind a fade, a new row stands (a cut never "heals" in view)
    if (m_cutPracticeResetAt >= 0.0f && m_time >= m_cutPracticeResetAt && !m_fade.IsBusy())
    {
        m_cutPracticeResetAt = -1.0f;
        m_fade.Transition([this] {
            ResetTestCut();
            Say((const char*)u8"もう一度。（{Pause}で終える）", VOICE_COL);
        });
    }
}

//====================================================================
//  the hilt: fitted while the screen is black, as the test-cut step begins
//====================================================================
//--- Tempering is done and the blade is still in the tongs: fit the hilt behind a fade. From then on
//    the sword is held in the hand (no more heating = no more tongs, user 2026-10-22). Called by
//    TestCutStep on entry; does nothing when the sword is already in the hand (F4 jump / lesson start).
void SceneForge::FitHilt()
{
    if (!m_carrying || m_workAt == Station::TestCut) return;
    m_fade.Transition([this] {
        m_carrying  = false;                    // the tongs let go (they go back to the hip)
        m_workAt    = Station::TestCut;         // the sword now belongs to the test cut: in the hand
        m_slashPhase = SlashPhase::Idle;
        m_vmFwdInit = false;                    // the sword's sway starts from the current view
    });
}

//====================================================================
//  the sword in the hand
//====================================================================
//--- The hilted sword is in the hand: from FitHilt on, walking and at the dummy alike.
bool SceneForge::SwordInHand() const
{
    return m_state == GAME_PLAY && m_workAt == Station::TestCut && !m_carrying;
}

//--- Standing ready at the dummy (feet fixed): the guard and the strike can be used.
bool SceneForge::SwordAtStation() const
{
    return SwordInHand() && AtStation(Station::TestCut);
}

//--- Which end of the blade is the tip: the narrower end (the tang end stays wide). Looked up once
//    on the finished shape; the morph never changes which end is which.
int SceneForge::SwordTipSign()
{
    if (m_swordTipSign != 0) return m_swordTipSign;
    m_swordTipSign = 1;
    if (m_wpStage.empty() || m_wpThickAxis < 0) return m_swordTipSign;
    const int la = AimSystem::LongAxis(m_wpMin, m_wpMax);
    const int wa = 3 - la - m_wpThickAxis;
    const std::vector<XMFLOAT3>& pos = m_wpStage.back().pos;
    const float lo = (&m_wpFinMin.x)[la], hi = (&m_wpFinMax.x)[la];
    const float band = (hi - lo) * TIP_END_FRAC;
    float minW[2] = { FLT_MAX, FLT_MAX }, maxW[2] = { -FLT_MAX, -FLT_MAX };   // [0] = low end, [1] = high end
    for (const XMFLOAT3& p : pos)
    {
        const float a = (&p.x)[la], w = (&p.x)[wa];
        const int end = (a <= lo + band) ? 0 : (a >= hi - band) ? 1 : -1;
        if (end < 0) continue;
        minW[end] = fminf(minW[end], w); maxW[end] = fmaxf(maxW[end], w);
    }
    const float widthLow = maxW[0] - minW[0], widthHigh = maxW[1] - minW[1];
    m_swordTipSign = (widthHigh <= widthLow) ? 1 : -1;
    return m_swordTipSign;
}

//--- Rotation of the held sword: the blade's local axes onto the pose's world axes.
//    long axis (toward the tip) -> pose.dir, width axis -> pose.edge, thickness -> the third axis.
//    Rows of a DirectX matrix are the images of the local x, y, z axes (row vectors: v * M).
XMMATRIX SceneForge::SwordRotation() const
{
    const int la = AimSystem::LongAxis(m_wpMin, m_wpMax);
    const int ta = (m_wpThickAxis >= 0) ? m_wpThickAxis : (la + 1) % 3;
    const int wa = 3 - la - ta;
    const XMVECTOR d = XMVector3Normalize(XMLoadFloat3(&m_swordPose.dir));
    const XMVECTOR e = Orthonormal(XMLoadFloat3(&m_swordPose.edge), d);
    XMVECTOR rows[3];
    rows[la] = XMVectorScale(d, (float)(m_swordTipSign != 0 ? m_swordTipSign : 1));
    rows[wa] = e;
    rows[ta] = XMVector3Cross(d, e);
    XMMATRIX m(rows[0], rows[1], rows[2], XMVectorSet(0, 0, 0, 1));
    if (XMVectorGetX(XMMatrixDeterminant(m)) < 0.0f)   // keep it a rotation (no mirror)
    {
        rows[ta] = XMVectorNegate(rows[ta]);
        m = XMMATRIX(rows[0], rows[1], rows[2], XMVectorSet(0, 0, 0, 1));
    }
    return m;
}

//--- Where the blade's box center must be so that its tang end sits at the guard (the hand).
//    WeaponWorld maps local p to ((p - c) * fit) * R + a, so a = guard - ((grip - c) * fit) * R.
XMFLOAT3 SceneForge::SwordCenter()
{
    const int sign = SwordTipSign();
    const int la = AimSystem::LongAxis(m_wpMin, m_wpMax);
    const XMFLOAT3 c((m_wpMin.x + m_wpMax.x) * 0.5f, (m_wpMin.y + m_wpMax.y) * 0.5f, (m_wpMin.z + m_wpMax.z) * 0.5f);
    XMFLOAT3 grip = c;
    (&grip.x)[la] = (sign > 0) ? (&m_wpFinMin.x)[la] : (&m_wpFinMax.x)[la];
    const float ex = m_wpMax.x - m_wpMin.x, ey = m_wpMax.y - m_wpMin.y, ez = m_wpMax.z - m_wpMin.z;
    const float MIN_EXTENT = 1e-5f;
    const float fit = (m_barLen / fmaxf(fmaxf(ex, fmaxf(ey, ez)), MIN_EXTENT)) * m_wpScale;
    const XMVECTOR off = XMVector3TransformNormal(XMVectorSet((grip.x - c.x) * fit, (grip.y - c.y) * fit, (grip.z - c.z) * fit, 0), SwordRotation());
    XMFLOAT3 a; XMStoreFloat3(&a, XMVectorSubtract(XMLoadFloat3(&m_swordPose.guard), off));
    return a;
}

//--- Length from the guard to the tip (m): the finished blade along its long axis, at the fit scale.
float SceneForge::SwordLength()
{
    const int la = AimSystem::LongAxis(m_wpMin, m_wpMax);
    const float ex = m_wpMax.x - m_wpMin.x, ey = m_wpMax.y - m_wpMin.y, ez = m_wpMax.z - m_wpMin.z;
    const float MIN_EXTENT = 1e-5f;
    const float fit = (m_barLen / fmaxf(fmaxf(ex, fmaxf(ey, ez)), MIN_EXTENT)) * m_wpScale;
    return ((&m_wpFinMax.x)[la] - (&m_wpFinMin.x)[la]) * fit;
}

//====================================================================
//  poses (built from the view-model camera axes: the sword follows the view like the tongs)
//====================================================================
//--- Held guard (walking, or standing without raising). 2026-10-29 user, after FPS references (Chivalry 2,
//    Valorant melee): the hilt sits just outside the lower-right corner and the blade rises diagonally
//    toward the middle of the screen, close to the eye = big on screen, while the crosshair stays clear.
//    The flat faces the camera (rolled a little) so the blade reads wide, not as a thin stick.
SceneForge::SwordPose SceneForge::LowGuardPose()
{
    SwordPose p = m_swordPose;
    XMVECTOR E, F, R, U;
    if (!CameraBasis(E, F, R, U)) return p;
    // + the weight of the sword in the hand (2026-10-29 user: walking with it felt like nothing was held):
    //   the step bob (the same view bob as carrying the iron, phase from the distance walked) and the
    //   slow drift of breathing (the same organic noise as the station camera's hand-held breath).
    //   The tip lags behind the hand (the blade's inertia), so the blade sways rather than slides.
    const float bt = m_time * HOLD_BREATH_SPEED;
    const XMVECTOR breath = (R * OrganicNoise(bt, HOLD_BREATH_SEED_X) + U * OrganicNoise(bt, HOLD_BREATH_SEED_Y)) * HOLD_BREATH_AMP;
    const XMVECTOR sway = ViewmodelBob(R, U) + breath;
    const XMVECTOR guard = E + F * m_holdHand.x + R * m_holdHand.y + U * m_holdHand.z + sway;
    const XMVECTOR dir = XMVector3Normalize(F * m_holdDir.x + R * m_holdDir.y + U * m_holdDir.z - sway * HOLD_TIP_LAG);
    // edge across the blade, pointing right = the flat faces the camera; then roll it about the blade's axis
    const XMVECTOR edge0 = Orthonormal(R, dir);
    const float roll = XMConvertToRadians(m_holdRollDeg);
    const XMVECTOR edge = edge0 * cosf(roll) + XMVector3Cross(dir, edge0) * sinf(roll);
    XMStoreFloat3(&p.guard, guard);
    XMStoreFloat3(&p.dir, dir);
    XMStoreFloat3(&p.edge, Orthonormal(edge, dir));
    return p;
}

//--- A point of the swing arc. theta in radians, s2 = swing direction on screen (right x / up y).
SceneForge::SwordPose SceneForge::SwingPose(float theta, XMFLOAT2 s2)
{
    SwordPose p = m_swordPose;
    XMVECTOR E, F, R, U;
    if (m_plan.valid)
    {
        // a strike under way: the arc is laid along the line of sight at the release (PlanStrike), so the
        // blade passes through the planned cut and stops exactly where it was judged to stop
        E = XMLoadFloat3(&m_plan.eye);
        F = XMVector3Normalize(XMLoadFloat3(&m_plan.fwd));
        R = XMVector3Normalize(XMVector3Cross(XMVectorSet(0, 1, 0, 0), F));   // left-handed: up x fwd = right
        U = XMVector3Cross(F, R);
    }
    else if (!CameraBasis(E, F, R, U)) return p;
    const XMVECTOR s = XMVector3Normalize(R * s2.x + U * s2.y);   // the swing direction (world)
    const float c = cosf(theta), sn = sinf(theta);
    const XMVECTOR dir = XMVector3Normalize(F * c + s * sn);        // the blade on the arc
    const XMVECTOR tangent = XMVector3Normalize(F * -sn + s * c);   // where the blade is moving = the leading edge
    // The hand's offset (below / right of the eye) is kept only along the swing plane: the arc then lies
    // IN the plane the hit is judged with (the one through the crosshair). 2026-10-22 F5: with the full
    // offset the blade swept a plane ~0.2 m beside the judged one -- it looked like a hit and was not.
    const XMVECTOR n = XMVector3Normalize(XMVector3Cross(F, s));
    XMVECTOR handOff = U * HAND_DROP + R * HAND_SIDE;
    handOff = XMVectorSubtract(handOff, XMVectorScale(n, XMVectorGetX(XMVector3Dot(handOff, n))));
    const XMVECTOR guard = E + F * HAND_FWD + handOff + dir * HAND_RADIUS;
    // roll the blade a little about its own axis so its flat catches the eye
    const XMVECTOR edge = tangent * cosf(BLADE_ROLL) + XMVector3Cross(dir, tangent) * sinf(BLADE_ROLL);
    XMStoreFloat3(&p.guard, guard);
    XMStoreFloat3(&p.dir, dir);
    XMStoreFloat3(&p.edge, Orthonormal(edge, dir));
    return p;
}

//--- The wind-up (holding the press): Zornhut, the "wrath guard". 2026-10-29 user: raising the blade
//    upright (Vom Tag) put the grip across the middle of the first-person view; the strong, natural
//    wind-up (God of War) is hilt forward, blade back: the hands pulled to the front of the right
//    shoulder, the pommel pointing at the target, the blade laid back over the shoulder.
//    The blade's angle is a point of the swing arc (m_windDeg), so the swing starts exactly where the
//    wind-up ends; only the hand is placed by hand (m_windHand) instead of on the arc's circle (that
//    circle would put the hilt right in front of the eye). The swing blends from this hand position
//    onto the arc (SWING_BLEND_FRAC). Search: "Zornhut longsword".
SceneForge::SwordPose SceneForge::WindPose()
{
    // The raised sword always stands in the same guard (Zornhut, over the right shoulder), whatever angle the cut will
    // take: turning the angle only turns the cut line (2026-11-25 F5: the sword spun round with it like a fan blade).
    // At the release the swing blends from this guard into the arc of the chosen angle (SWING_BLEND_FRAC).
    const XMFLOAT2 guardDir(-cosf(m_cutSlashTilt), -sinf(m_cutSlashTilt));
    SwordPose p = SwingPose(XMConvertToRadians(m_windDeg), guardDir);
    XMVECTOR E, F, R, U;
    if (!CameraBasis(E, F, R, U)) return p;
    XMStoreFloat3(&p.guard, E + F * m_windHand.x + R * m_windHand.y + U * m_windHand.z);
    return p;
}

//--- Ready / recovering: if the blade would go into the dummy, lift it toward upright until it is clear
//    (the same idea as lifting a carried iron away from walls, Carry.cpp UpdateCarryAvoid).
void SceneForge::AvoidDummy(SwordPose& p)
{
    XMVECTOR E, F, R, U;
    if (!CameraBasis(E, F, R, U)) return;
    const float len = SwordLength();
    const XMVECTOR start = XMLoadFloat3(&p.dir);
    for (int k = 0; k <= AVOID_STEPS; ++k)
    {
        const XMVECTOR d = XMVector3Normalize(XMVectorLerp(start, U, (float)k / AVOID_STEPS));
        XMFLOAT3 df; XMStoreFloat3(&df, d);
        float t = 0.0f;
        if (CutRowRayHit(p.guard, df, t) < 0 || t > len)
        {
            if (k > 0) { p.dir = df; XMStoreFloat3(&p.edge, Orthonormal(XMLoadFloat3(&p.edge), d)); }
            return;
        }
    }
}

//--- Walking with the sword: if the tip would go into a wall / tool, lift the blade toward upright until it is clear.
//    Same as the carried iron (Carry.cpp UpdateCarryAvoid): one 2D ray along the blade's horizontal direction
//    (Collision2D = the walking collision), then a binary search for the smallest lift whose tip stays short of the hit.
//    Lifting only shortens the reach (monotonic), so the binary search is valid. Smoothed with Damp (no snapping).
void SceneForge::AvoidWalls(SwordPose& p, float tick)
{
    const XMVECTOR start = XMLoadFloat3(&p.dir);
    float target = 0.0f;
    XMVECTOR E, F, R, U;
    const float HORIZONTAL_EPS = 1e-4f;
    const float lenH = sqrtf(p.dir.x * p.dir.x + p.dir.z * p.dir.z);
    if (!SwordAtStation() && CameraBasis(E, F, R, U) && lenH > HORIZONTAL_EPS)
    {
        const XMFLOAT2 dirH(p.dir.x / lenH, p.dir.z / lenH);
        XMFLOAT3 e; XMStoreFloat3(&e, E);
        const XMVECTOR guard = XMLoadFloat3(&p.guard);
        const float bladeLen = SwordLength();
        auto reach = [&](float lift) {   // how far ahead of the eye (along dirH) the tip reaches at this lift
            XMFLOAT3 tip; XMStoreFloat3(&tip, guard + XMVector3Normalize(XMVectorLerp(start, U, lift)) * bladeLen);
            return (tip.x - e.x) * dirH.x + (tip.z - e.z) * dirH.y;
        };
        const float reach0 = reach(0.0f);
        const float free = Collision2D::RayCast(m_collision, XMFLOAT2(e.x, e.z), dirH, reach0 + m_carryAvoidMargin);
        const float limit = free - m_carryAvoidMargin;
        if (reach0 > limit)
        {
            const float FULL_LIFT = 1.0f;   // blade straight up
            float lo = 0.0f, hi = FULL_LIFT;
            if (reach(hi) > limit) lo = hi;   // even upright it touches (pressed against the wall): give up at upright
            else
                for (int i = 0; i < CARRY_AVOID_ITERATIONS; ++i)
                {
                    const float mid = 0.5f * (lo + hi);
                    if (reach(mid) > limit) lo = mid; else hi = mid;
                }
            target = hi;
        }
    }
    m_swordWallLift = Lerp::Damp(m_swordWallLift, target, m_carryAvoidLambda, tick);
    const float NO_LIFT = 1e-4f;
    if (m_swordWallLift < NO_LIFT) return;
    const XMVECTOR d = XMVector3Normalize(XMVectorLerp(start, U, m_swordWallLift));
    XMStoreFloat3(&p.dir, d);
    XMStoreFloat3(&p.edge, Orthonormal(XMLoadFloat3(&p.edge), d));
}

namespace
{
    float Clamp01(float t) { return fminf(fmaxf(t, 0.0f), 1.0f); }
    float Ease(float t) { t = Clamp01(t); return t * t * (3.0f - 2.0f * t); }   // smoothstep
    // ease-out-back: passes 1 by a little and settles back (a snap). k = how far it overshoots.
    float EaseOutBack(float t, float k) { t = Clamp01(t) - 1.0f; return 1.0f + (k + 1.0f) * t * t * t + k * t * t; }
    // The swing's angle over its time: accelerate into the hit, then drag to a stop. wind = the wind-up angle (rad).
    float SwingTheta(float t, float wind)
    {
        t = Clamp01(t);
        if (t < SWING_HIT_FRAC)
        {
            const float u = t / SWING_HIT_FRAC;
            return wind * (1.0f - powf(u, SWING_IN_POW));                  // wind -> 0, fastest at the hit
        }
        const float u = (t - SWING_HIT_FRAC) / (1.0f - SWING_HIT_FRAC);
        return ARC_FWD * (1.0f - powf(1.0f - u, SWING_OUT_POW));          // 0 -> ARC_FWD, slowing down
    }
}

//--- Blend two poses: positions linearly, directions by nlerp (lerp, then length 1).
SceneForge::SwordPose SceneForge::LerpPose(const SwordPose& a, const SwordPose& b, float t)
{
    SwordPose o;
    XMStoreFloat3(&o.guard, XMVectorLerp(XMLoadFloat3(&a.guard), XMLoadFloat3(&b.guard), t));
    const XMVECTOR d = XMVector3Normalize(XMVectorLerp(XMLoadFloat3(&a.dir), XMLoadFloat3(&b.dir), t));
    XMStoreFloat3(&o.dir, d);
    XMStoreFloat3(&o.edge, Orthonormal(XMVectorLerp(XMLoadFloat3(&a.edge), XMLoadFloat3(&b.edge), t), d));
    return o;
}

void SceneForge::BeginSlashPhase(SlashPhase p)
{
    m_swordFrom  = m_swordPose;
    m_slashPhase = p;
    m_slashT     = 0.0f;
}

//====================================================================
//  the guard, the focus and the strike (UpdatePlay, also while walking)
//====================================================================
void SceneForge::UpdateTestCutStation(float tick, bool inputOn)
{
    // Effects that settle in real time, also during the hit stop
    const float kickKeep = expf(-KICK_LAMBDA * tick);
    m_cutKick = XMFLOAT2(m_cutKick.x * kickKeep, m_cutKick.y * kickKeep);
    m_cutFovPunch *= expf(-FOV_LAMBDA * tick);

    if (!SwordInHand()) { m_slashPhase = SlashPhase::Idle; m_plan.valid = false; m_trailAlpha = 0.0f; m_cutLean = 0.0f; return; }
    // the swing slows down with the slow motion too -- except while focusing: the world is slow, the blade is not
    const float dt = FocusSlowsWorld() ? tick : tick * TestCutTimeScale();
    if (m_slashPhase != SlashPhase::Swing && m_trailAlpha > 0.0f)
    {
        m_trailAlpha = fmaxf(m_trailAlpha - dt / TRAIL_FADE_SEC, 0.0f);
        m_trailTail  = Lerp::Linear(m_trailHead, m_trailTail, m_trailAlpha);   // the tail catches up with the head as it fades
    }
    // the body: coils back in the guard, commits along the swing, settles otherwise
    // (stuck: the body stays where it was when the blade stopped)
    const float leanTarget = (m_slashPhase == SlashPhase::Focus) ? -COIL
                           : (m_slashPhase == SlashPhase::Swing) ? sinf(XM_PI * Clamp01(m_slashT))
                           : (m_slashPhase == SlashPhase::Stuck) ? m_cutLean : 0.0f;
    m_cutLean = Lerp::Damp(m_cutLean, leanTarget, LEAN_LAMBDA, dt);

    // one cut, then nothing until the next row stands (practice) / the test is over (2026-11-25 F5: a second cut right after the first slipped in)
    const bool canInput = inputOn && SwordAtStation() && !m_cutSevered && !m_clearDecided && m_cutPracticeResetAt < 0.0f && !m_cutRestoring && !m_fade.IsBusy();
    if (m_slashPhase == SlashPhase::Idle) m_slashDir = XMFLOAT2(cosf(m_cutAngle), sinf(m_cutAngle));   // the edge's angle (turned while focusing)
    // hit stop: everything of the test cut holds still for a moment -- the blade, the dummy, the falling
    // half, the straw bits (TestCutTimeScale is 0) -- while the camera shakes. 2026-11-10 F5: freezing only
    // the blade did not read as a stop at all.
    if (m_slashHitstop > 0.0f) { Haptics::Hold(ScaleRumble(RUMBLE_HITSTOP_HOLD, CutFeelScale())); m_slashHitstop -= tick; return; }   // the pad stays at full while everything stands still

    switch (m_slashPhase)
    {
    case SlashPhase::Idle:
        m_cutSide = Lerp::Damp(m_cutSide, 0.0f, CUT_SIDE_RETURN_LAMBDA, tick);   // not focusing: the body stands in the middle
        // F6 open + "show the wind-up": hold the sword in the wind-up pose so it can be tuned (input is frozen there)
        m_swordPose = (m_swordPanelOpen && m_previewWind) ? WindPose() : LowGuardPose();
        if (!(m_swordPanelOpen && m_previewWind)) { AvoidDummy(m_swordPose); AvoidWalls(m_swordPose, tick); }
        if (canInput && InputActions::Pressed(Action::Use))
        {
            m_raiseTime = 0.0f;
            BeginSlashPhase(SlashPhase::Focus);
        }
        break;

    case SlashPhase::Focus:
    {
        // Holding Use = focus: the sword is raised slowly into Zornhut (a ritual) and the world slows down
        // (TestCutTimeScale); the view still turns at full speed, so the crosshair can be aimed. A/D or the left
        // stick turn the edge's angle (the cut line shows it, DrawCutLine). Let go = the one cut.
        m_raiseTime += tick;
        m_swordPose = LerpPose(m_swordFrom, WindPose(), EaseOutBack(m_raiseTime / RITUAL_RAISE_SEC, RAISE_OVERSHOOT));
        if (!canInput) { BeginSlashPhase(SlashPhase::Recover); break; }   // e.g. the pause menu: lower the sword
        m_cutAngle -= InputActions::MoveX() * CUT_ANGLE_SPEED * tick;    // right (D / stick right) turns it clockwise on the screen
        // optional (2026-11-25 user): Q/E (LB/RB) shift the body a little sideways to line the cut up differently.
        //   Kept small, so using it or not changes the outcome only a little (the row is laid out for the middle).
        const float side = (InputActions::Held(Action::SideRight) ? 1.0f : 0.0f) - (InputActions::Held(Action::SideLeft) ? 1.0f : 0.0f);
        m_cutSide = fminf(fmaxf(m_cutSide + side * CUT_SIDESTEP_SPEED * tick, -CUT_SIDESTEP_MAX), CUT_SIDESTEP_MAX);
        m_cutAngle  = atan2f(sinf(m_cutAngle), cosf(m_cutAngle));         // keep it within -pi..pi
        m_slashDir  = XMFLOAT2(cosf(m_cutAngle), sinf(m_cutAngle));       // the blade travels this way on the screen (right x / up y)
        if (InputActions::Held(Action::Use)) break;
        // release: the one cut
        m_slashStruck  = false;
        ++m_cutStrikes;
        Audio::Play(Audio::SE_CUT_SWING, SWING_VOLUME);
        m_trailDir   = m_slashDir;
        m_trailHead  = m_trailTail = XMConvertToRadians(m_windDeg);
        m_trailAlpha = 1.0f;
        PlanStrike();   // where it will cut and whether it gets through -- decided now, at the release
        BeginSlashPhase(SlashPhase::Swing);
        break;
    }

    case SlashPhase::Swing:
    {
        m_slashT += dt / SWING_SEC;
        // the hit: where the blade stops (not strong enough) or as it passes straight in front (it cuts / a whiff)
        const bool stops = m_plan.reach && m_plan.judged.hit && m_plan.judged.stuck;
        float theta = SwingTheta(m_slashT, XMConvertToRadians(m_windDeg));
        // The blade moves tens of degrees per frame near the hit: never past the stop, or it would sit far
        // beyond the end of the wound (2026-11-01 F5).
        if (stops) theta = fminf(theta, m_plan.thetaStop);
        m_swordPose = LerpPose(m_swordFrom, SwingPose(theta, m_slashDir), Ease(m_slashT / SWING_BLEND_FRAC));
        m_trailHead = theta;
        m_trailTail = fmaxf(XMConvertToRadians(m_windDeg), theta - TRAIL_ARC);
        if (!m_slashStruck && theta >= (stops ? m_plan.thetaStop : 0.0f))
        {
            m_slashStruck = true;
            ApplyStrike();                             // may switch to Stuck

            if (m_slashPhase != SlashPhase::Swing) break;
        }
        if (m_slashT < 1.0f) break;
        AfterCut();   // something was cut = the test cut is over / only air = lower the sword and try again
        break;
    }

    case SlashPhase::Stuck:
    {
        // the blade sits in the straw and quivers across the cut, dying away (the world holds it, not the view)
        m_stuckTime += dt;
        const float q = STUCK_QUIVER_AMP * expf(-STUCK_QUIVER_DECAY * m_stuckTime) * sinf(XM_2PI * STUCK_QUIVER_HZ * m_stuckTime);
        m_swordPose = FollowDummy(m_stuckPose, 1.0f);   // the blade is held by the straw: it moves with the swaying dummy
        const XMFLOAT3& n = m_plan.aim.normal;
        m_swordPose.guard = XMFLOAT3(m_swordPose.guard.x + n.x * q, m_swordPose.guard.y + n.y * q, m_swordPose.guard.z + n.z * q);
        if (m_stuckTime < m_cutStuckSec) break;
        // pull it back out along the way it came in
        Audio::PlayAt(Audio::SE_CUT_PULL, m_plan.judged.entry, PULL_VOLUME);
        m_cutTargets[m_plan.target].Push(XMFLOAT3(-m_plan.fwd.x * PULL_IMPULSE, -m_plan.fwd.y * PULL_IMPULSE, -m_plan.fwd.z * PULL_IMPULSE), m_plan.judged.entry);
        m_particles.SpawnStraw(m_plan.judged.entry, XMFLOAT3(-m_plan.fwd.x, -m_plan.fwd.y, -m_plan.fwd.z), STRAW_SPREAD, STRAW_PULL,
                               STRAW_SPEED_MIN, STRAW_SPEED_MAX, CutGroundY());
        BeginSlashPhase(SlashPhase::PullOut);
        break;
    }

    case SlashPhase::PullOut:
    {
        // Drawn straight out: the blade keeps its angle and slides back the way the cut runs, the hands
        // drawing toward the body. (2026-11-01 F5: rotating back along the swing's arc looked like the
        // swing played in reverse.) Slow while the straw grips, then free.
        m_slashT += dt / m_cutPullSec;
        const float u = powf(Clamp01(m_slashT), PULL_EASE_POW);
        const float along = (m_plan.judged.stopOffset - m_plan.judged.entryOffset + PULL_CLEAR) * u;
        const XMVECTOR back = XMLoadFloat3(&m_plan.aim.swingDir) * -along + XMLoadFloat3(&m_plan.fwd) * (-PULL_BACK * u);
        SwordPose p = m_stuckPose;
        XMStoreFloat3(&p.guard, XMLoadFloat3(&p.guard) + back);
        m_swordPose = FollowDummy(p, 1.0f - u);   // still in the straw at first (moves with the dummy), free of it at the end
        if (m_slashT < 1.0f) break;
        AfterCut();
        break;
    }

    case SlashPhase::Recover:
    {
        // back to the low guard; the next strike needs a new focus (no combo)
        m_slashT += dt / RECOVER_SEC;
        m_cutSide = Lerp::Damp(m_cutSide, 0.0f, CUT_SIDE_RETURN_LAMBDA, tick);   // the body steps back to the middle
        SwordPose low = LowGuardPose();
        AvoidDummy(low);
        m_swordPose = LerpPose(m_swordFrom, low, Ease(m_slashT));
        if (m_slashT >= 1.0f) { m_slashPhase = SlashPhase::Idle; m_plan.valid = false; }   // the strike is over: the sword follows the view again
        break;
    }
    }

    // The blade's recoil (2026-11-10 user: use the hammer's spring here too). The same spring-damper as the
    // forging hammer and the dummy on its post, integrated with semi-implicit (symplectic) Euler:
    //   x'' = -k x - c x'   (x = how far the hands are knocked back, m)
    // The hit gives it a velocity (ApplyStrike); it is held still through the hit stop (we returned above),
    // then springs back past zero and settles. Every phase builds m_swordPose afresh, so the offset is added
    // here once per frame and never piles up.
    const float accel = -RECOIL_STIFFNESS * m_swordRecoil - RECOIL_DAMPING * m_swordRecoilVel;
    m_swordRecoilVel += accel * dt;
    m_swordRecoil    += m_swordRecoilVel * dt;
    XMStoreFloat3(&m_swordPose.guard, XMLoadFloat3(&m_swordPose.guard) + XMLoadFloat3(&m_recoilDir) * m_swordRecoil);
}

//--- The release: plan the strike along the crosshair -- a plane that contains the line of sight and
//    the swing direction (so the cut runs through the crosshair, along the swing), the strength, and
//    what it will do (CutTarget::Judge: cut through, or stop inside at which depth). The swing arc is then
//    laid along THIS line of sight, so the blade really passes where it was aimed (2026-10-29: needed now
//    that the blade must stop exactly in its notch, and a second slash must find the same notch).
void SceneForge::PlanStrike()
{
    m_plan = StrikePlan{};
    for (int i = 0; i < CUT_DUMMY_COUNT; ++i) { m_lastCutWhy[i] = CutWhy::None; m_lastCutShare[i] = 0.0f; }   // F5: what this cut does to each dummy (filled below)
    CameraBase* cam = GetObj<CameraBase>("Camera");
    if (!cam) return;
    const XMFLOAT3 eye = cam->GetPos(), look = cam->GetLook();
    const XMVECTOR F = XMVector3Normalize(XMVectorSubtract(XMLoadFloat3(&look), XMLoadFloat3(&eye)));
    const XMVECTOR R = XMVector3Normalize(XMVector3Cross(XMVectorSet(0, 1, 0, 0), F));   // left-handed: up x fwd = right
    const XMVECTOR U = XMVector3Cross(F, R);
    m_plan.valid = true;
    m_plan.eye = eye;
    XMStoreFloat3(&m_plan.fwd, F);
    // Did the swing reach a dummy? The blade sweeps a long arc, not a thin line: the crosshair ray
    // hitting a dummy counts, and so does a dummy being within reach and roughly in front
    // (inside STRIKE_CONE of the view). 2026-10-22 F5: judging by the thin ray alone, a swing that
    // visibly went through the dummy missed when the crosshair was just beside it.
    // The row (2026-11-22): the nearest dummy the ray hits; else the nearest one in front within the cone.
    float t = 0.0f;
    int target = CutRowRayHit(eye, m_plan.fwd, t);
    if (target < 0 || t > CutRowReach())
    {
        target = -1;
        for (int i = 0; i < CUT_DUMMY_COUNT; ++i)
        {
            XMFLOAT3 mn, mx;
            if (!m_cutTargets[i].WorldBox(mn, mx)) continue;
            const XMVECTOR center = XMVectorSet((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, (mn.z + mx.z) * 0.5f, 0.0f);
            const XMVECTOR toC = XMVectorSubtract(center, XMLoadFloat3(&eye));
            const float along = XMVectorGetX(XMVector3Dot(toC, F));
            const float dist  = XMVectorGetX(XMVector3Length(toC));
            if (along <= 0.0f || dist > CutRowReach() || along < dist * cosf(STRIKE_CONE)) continue;
            if (target < 0 || along < t) { target = i; t = along; }   // the point straight ahead at the dummy's depth (it lies on the cut plane)
        }
        if (target < 0) return;   // a whiff: nothing in reach
    }
    m_plan.reach  = true;

    // The cut plane: through the crosshair's point, along the LEVEL forward direction (not the line of sight) and the
    // chosen angle. 2026-11-25 F5: a plane along the line of sight runs down toward the ground (the eye is above the
    // torsos), so the far dummies were crossed at the post or not at all. A swordsman cuts level-forward through what
    // stands behind: the plane keeps the aimed height all along the row.
    const XMVECTOR up = XMVectorSet(0, 1, 0, 0);
    XMVECTOR Fh = XMVectorSetY(F, 0.0f);
    const float MIN_LEN = 1e-3f;   // looking straight down: no level forward -> the line of sight
    Fh = (XMVectorGetX(XMVector3Length(Fh)) > MIN_LEN) ? XMVector3Normalize(Fh) : F;
    const XMVECTOR s = R * m_slashDir.x + up * m_slashDir.y;   // the angle on the screen, laid on the level basis
    const XMVECTOR P = XMLoadFloat3(&eye) + F * t;             // the crosshair's point on the first dummy
    CutTarget::Aim& aim = m_plan.aim;
    XMStoreFloat3(&aim.point, P);
    XMStoreFloat3(&aim.normal, XMVector3Normalize(XMVector3Cross(Fh, s)));
    XMStoreFloat3(&aim.swingDir, s);
    // the slit is looked for along level rays IN the plane, from a point the same level distance behind the aim point
    const float back = XMVectorGetX(XMVector3Length(XMVectorSetY(XMVectorSubtract(P, XMLoadFloat3(&eye)), 0.0f)));
    XMStoreFloat3(&aim.eye, P - Fh * back);
    XMStoreFloat3(&aim.viewDir, Fh);

    // 6c: what this one cut gets through. The budget (in dummies) comes from the grade; each dummy the plane crosses
    // within reach costs one (+ the armor), nearest first; where it runs out, the blade stops.
    const float budget = CutPractice() ? CUT_BUDGET_TUTORIAL : CutBudgetDummies(GradeLetter());   // in dummies
    int   order[CUT_DUMMY_COUNT]; float dist2[CUT_DUMMY_COUNT]; int n = 0;
    for (int i = 0; i < CUT_DUMMY_COUNT; ++i)
    {
        const XMFLOAT3 foot = CutDummyFoot(i);
        const float fx = foot.x - eye.x, fz = foot.z - eye.z, d2 = fx * fx + fz * fz;
        if (d2 > CutRowReach() * CutRowReach()) { m_lastCutWhy[i] = CutWhy::OutOfReach; continue; }   // out of the blade's reach
        const CutTarget::StrikeResult probe = m_cutTargets[i].Judge(aim, 0.0f, 1.0f);   // only to measure the section
        if (!probe.hit) { m_lastCutWhy[i] = CutWhy::Missed; continue; }   // the plane passes beside this one
        m_lastCutWhy[i] = CutWhy::Crossed;   // the plane crosses it (whether it was cut in two is decided by the cut, ApplyStrike)
        m_plan.cost[i] = 1.0f + (probe.steel ? CUT_STEEL_COST : 0.0f);   // one dummy (+ the armor)
        int k = n++;
        while (k > 0 && dist2[k - 1] > d2) { order[k] = order[k - 1]; dist2[k] = dist2[k - 1]; --k; }   // keep nearest first
        order[k] = i; dist2[k] = d2;
    }
    m_lastCutBudget = budget;
    m_lastCutCost   = 0.0f;
    if (n == 0) { m_plan.judged = CutTarget::StrikeResult{}; return; }   // the plane crosses nothing: cuts only air
    float left = budget;
    for (int k = 0; k < n; ++k)
    {
        const int i = order[k];
        if (left >= m_plan.cost[i]) { m_plan.willCut[i] = true; left -= m_plan.cost[i]; m_lastCutCost += m_plan.cost[i]; continue; }
        m_plan.stuck = i;           // the budget runs out inside this one
        m_lastCutWhy[i] = CutWhy::Stuck;
        for (int r = k + 1; r < n; ++r) m_lastCutWhy[order[r]] = CutWhy::NotReached;   // the blade stopped before these
        m_plan.left  = left;
        m_lastCutCost += left;
        break;
    }
    m_plan.target = (m_plan.stuck >= 0) ? m_plan.stuck : order[0];
    CutTarget& dummy = m_cutTargets[m_plan.target];
    m_plan.judged = (m_plan.stuck >= 0) ? dummy.Judge(aim, m_plan.left, m_plan.cost[m_plan.stuck])
                                        : dummy.Judge(aim, m_plan.cost[m_plan.target], m_plan.cost[m_plan.target]);
    if (!m_plan.judged.hit) return;
    // where on the arc the blade stops (if it is not enough); never inside the part of the swing that
    // still blends out of the wind-up (the blade is not on the arc there yet)
    const float onArc = SwingTheta(SWING_BLEND_FRAC, XMConvertToRadians(m_windDeg));
    m_plan.thetaStop  =fmaxf(ThetaAtOffset(m_plan.judged.stopOffset,  m_plan.judged.depthAlongView), onArc);
}

//--- A pose carried along with the dummy's sway since the blade stopped in it (weight 1 = fully, 0 = not at all).
//    The blade is held by the straw, so it rocks with the dummy instead of hanging still in the air.
SceneForge::SwordPose SceneForge::FollowDummy(const SwordPose& p, float weight)
{
    if (weight <= 0.0f) return p;
    const XMMATRIX delta = XMMatrixInverse(nullptr, XMLoadFloat4x4(&m_stuckDummyWorld)) * m_cutTargets[m_plan.target].World();
    SwordPose moved;
    XMStoreFloat3(&moved.guard, XMVector3TransformCoord(XMLoadFloat3(&p.guard), delta));
    XMStoreFloat3(&moved.dir,   XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&p.dir), delta)));
    XMStoreFloat3(&moved.edge,  XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&p.edge), delta)));
    return (weight >= 1.0f) ? moved : LerpPose(p, moved, weight);
}

//--- The swing angle at which the blade, at 'depth' (m) from the eye along the line of sight, is 'offset'
//    (m) along the swing from it. The arc is monotonic there (the blade sweeps one way), so bisection.
float SceneForge::ThetaAtOffset(float offset, float depth)
{
    const XMVECTOR E = XMLoadFloat3(&m_plan.eye), F = XMLoadFloat3(&m_plan.fwd), s = XMLoadFloat3(&m_plan.aim.swingDir);
    const float SMALL = 1e-4f;
    auto offsetAt = [&](float theta)
    {
        const SwordPose p = SwingPose(theta, m_slashDir);
        const XMVECTOR g = XMLoadFloat3(&p.guard), d = XMLoadFloat3(&p.dir);
        const float dF = fmaxf(XMVectorGetX(XMVector3Dot(d, F)), SMALL);
        const float k  = (depth - XMVectorGetX(XMVector3Dot(XMVectorSubtract(g, E), F))) / dF;   // along the blade to that depth
        return XMVectorGetX(XMVector3Dot(XMVectorSubtract(XMVectorAdd(g, XMVectorScale(d, k)), E), s));
    };
    float lo = -THETA_SEARCH_LIMIT, hi = THETA_SEARCH_LIMIT;
    for (int i = 0; i < THETA_BISECT_STEPS; ++i)
    {
        const float mid = 0.5f * (lo + hi);
        if (offsetAt(mid) < offset) lo = mid; else hi = mid;
    }
    return 0.5f * (lo + hi);
}

//--- The blade arrives (it stops in the notch, or passes straight in front): do what was planned.
void SceneForge::ApplyStrike()
{
    if (!m_plan.reach || m_plan.target < 0 || !m_plan.judged.hit) return;   // nothing crossed: a whiff (cuts only air)
    const XMFLOAT3& sw = m_plan.aim.swingDir;
    const XMFLOAT3 back(-m_plan.fwd.x, -m_plan.fwd.y, -m_plan.fwd.z);   // out of the cut, toward the player
    auto push = [&](CutTarget& t, float impulse, const XMFLOAT3& at) { t.Push(XMFLOAT3(sw.x * impulse, sw.y * impulse, sw.z * impulse), at); };

    // every dummy the budget covers is cut through (6c: PlanStrike decided which)
    bool severedAny = false;
    for (int i = 0; i < CUT_DUMMY_COUNT; ++i)
    {
        if (!m_plan.willCut[i]) continue;
        const CutTarget::StrikeResult ri = m_cutTargets[i].Strike(m_plan.aim, m_plan.cost[i], m_plan.cost[i], PUSH_SCALE, CUT_HOLD_SEC);
        if (!ri.cut) continue;
        m_plan.cutSomething = true;
        m_lastCutWhy[i] = ri.severed ? CutWhy::Severed : CutWhy::Chipped;
        m_lastCutShare[i] = ri.share;
        if (ri.severed) severedAny = true;
        m_particles.SpawnStraw(ri.entry, sw, STRAW_SPREAD, STRAW_CUT, STRAW_SPEED_MIN, STRAW_SPEED_MAX, CutGroundY());
        push(m_cutTargets[i], CUT_IMPULSE, ri.entry);   // the stump rocks
    }
    const float feel = CutFeelScale();   // the sword grade: a better sword cuts with a fuller, crisper punch (2026-12-16 user)
    if (severedAny)   // cut in two: the punch (the count lands as the banner when the cut is over, FinishTestCut)
    {
        m_cutFovPunch = fmaxf(m_cutFovPunch, FOV_PUNCH_SEVER * feel);
        Haptics::Pulse(ScaleRumble(RUMBLE_SEVER, feel), RUMBLE_SEVER_SEC);
        Audio::PlayAt(Audio::SE_CUT_SEVER, m_plan.aim.point, SEVER_VOLUME);
        Audio::PlayAt(Audio::SE_CUT_PIANG, m_plan.aim.point, SEVER_PIANG_VOLUME, SEVER_PIANG_PITCH);
    }

    if (m_plan.stuck < 0)
    {
        // It went through everything it met. S: no hit stop -- the blade follows through and the world drifts in
        // slow motion (2026-11 review: nothing stops a good sword). Otherwise a short hit stop.
        const bool sGrade = (GradeLetter() == 'S') || CutPractice();   // the tutorial cuts like an S sword (practice, the full payoff)
        m_slashHitstop = sGrade ? 0.0f : m_cutHitstopCut;
        if (sGrade) { m_cutSlowmo = S_SLOWMO_SEC; m_cutSlowmoScale = S_SLOWMO_SCALE; }
        XMStoreFloat3(&m_recoilDir, XMVectorNegate(XMLoadFloat3(&sw)));   // knocked back against the swing
        m_swordRecoilVel = sGrade ? 0.0f : RECOIL_KICK_CUT;
        m_shake = fmaxf(m_shake, CUT_SHAKE * feel);
        m_cutKick = XMFLOAT2(m_slashDir.x * KICK_CUT * feel, m_slashDir.y * KICK_CUT * feel);   // the view follows the blade through
        m_cutFovPunch = fmaxf(m_cutFovPunch, FOV_PUNCH_CUT * feel);
        Haptics::Pulse(ScaleRumble(RUMBLE_CUT, feel), RUMBLE_CUT_SEC);
        return;
    }

    // The budget ran out inside this dummy: the blade bites in and stops dead (hit stop), quivers, is pulled out.
    CutTarget& dummy = m_cutTargets[m_plan.stuck];
    const CutTarget::StrikeResult r = dummy.Strike(m_plan.aim, m_plan.left, m_plan.cost[m_plan.stuck], PUSH_SCALE, CUT_HOLD_SEC);
    m_plan.cutSomething = true;   // it hit something: after the pull-out the test cut is over
    m_slashHitstop = m_cutHitstopStuck;
    XMStoreFloat3(&m_recoilDir, XMVectorNegate(XMLoadFloat3(&sw)));
    m_swordRecoilVel = RECOIL_KICK_STUCK;
    m_shake = fmaxf(m_shake, STUCK_SHAKE * feel);
    m_cutKick = XMFLOAT2(m_slashDir.x * KICK_STUCK * feel, m_slashDir.y * KICK_STUCK * feel);
    Haptics::Pulse(ScaleRumble(RUMBLE_STUCK, feel), RUMBLE_STUCK_SEC);
    Audio::PlayAt(Audio::SE_CUT_BITE, r.stop, BITE_VOLUME);
    m_particles.SpawnStraw(r.stop, back, STRAW_SPREAD, STRAW_STUCK, STRAW_SPEED_MIN, STRAW_SPEED_MAX, CutGroundY());
    m_trailHead  = m_plan.thetaStop;             // the streak stops where the blade did
    m_stuckPose  = m_swordPose;
    XMStoreFloat4x4(&m_stuckDummyWorld, dummy.World());   // where the dummy stood when the blade stopped (FollowDummy)
    push(dummy, BITE_IMPULSE, r.stop);
    m_stuckTime  = 0.0f;
    BeginSlashPhase(SlashPhase::Stuck);
    // why it stopped: the armor, or the edge itself. The tempering shows in the edge (decided 2026-10-20):
    //   too hard -> it chips, too soft -> it rolls.
    if (m_resultAtCut) return;   // the free cutting after the result: no verdict, just the feel (2026-11-30 user)
    const float temper = TemperAvg();
    if (r.steel)                        Say((const char*)u8"鎧に止められた…", VOICE_COL);
    else if (temper < TEMPER_IDEAL_MIN) Say((const char*)u8"刃が欠けた…硬すぎて脆い", VOICE_COL);
    else if (temper > TEMPER_IDEAL_MAX) Say((const char*)u8"刃がまくれた…柔らかすぎる", VOICE_COL);
    else                                Say((const char*)u8"斬り切れなかった…", VOICE_COL);
}

//====================================================================
//  camera (feet fixed, free look)
//====================================================================
void SceneForge::UpdateTestCutLook()
{
    float dx, dy;
    if (!ReadMouseDelta(dx, dy)) return;
    float sx, sy; InputActions::LookDelta(sx, sy);   // + right stick (look)
    dx += sx; dy += sy;
    m_cutLookYaw   += dx * m_walkSens;
    m_cutLookPitch -= dy * m_walkSens;
    m_cutLookYaw   = fminf(fmaxf(m_cutLookYaw,   -CUT_LOOK_YAW_LIM),   CUT_LOOK_YAW_LIM);
    m_cutLookPitch = fminf(fmaxf(m_cutLookPitch, -CUT_LOOK_PITCH_LIM), CUT_LOOK_PITCH_LIM);
}

void SceneForge::ApplyTestCutCamera()
{
    CameraBase* cam = GetObj<CameraBase>("Camera");
    if (!cam) return;
    // the view narrows for a moment on impact
    cam->SetFovY(m_camFov * (1.0f - m_cutFovPunch));
    XMFLOAT3 eye, target; StationView(Station::TestCut, eye, target);
    const float dx = target.x - eye.x, dy = target.y - eye.y, dz = target.z - eye.z;
    // + the body leaning into the swing + the kick on impact
    const float lean = m_cutLean * LEAN;
    const float yaw   = atan2f(dx, dz) + m_cutLookYaw + m_cutKick.x + m_slashDir.x * lean;
    float pitch = atan2f(dy, sqrtf(dx * dx + dz * dz)) + m_cutLookPitch + m_cutKick.y + m_slashDir.y * lean;
    pitch = fminf(fmaxf(pitch, -m_walkPitchLim), m_walkPitchLim);
    const float cp = cosf(pitch);
    const XMFLOAT3 f(sinf(yaw) * cp, sinf(pitch), cosf(yaw) * cp);
    // the eye moves into the cut (only forward: the coil does not pull the player back)
    const float lunge = fmaxf(m_cutLean, 0.0f) * LUNGE;
    eye = XMFLOAT3(eye.x + f.x * lunge, eye.y + ShakeOffsetY(), eye.z + f.z * lunge);
    m_camFwd = f;
    cam->SetPos(eye);
    cam->SetLook(XMFLOAT3(eye.x + f.x, eye.y + f.y, eye.z + f.z));
    cam->SetUp(XMFLOAT3(0.0f, 1.0f, 0.0f));
}

//====================================================================
//  drawing
//====================================================================
//--- The weapon trail: a strip along the arc from the tail angle to the head angle, from TRAIL_INNER
//    of the blade out to the tip. Built from the arc formula (not from past frames), so it is smooth
//    even though a swing spans only a few frames. Additive, depth-tested, no depth write.

//    Search: "weapon trail", "sword trail mesh".
void SceneForge::DrawSwordTrail()
{
    if (!SwordInHand()) return;
    CameraBase* cam = GetObj<CameraBase>("Camera");
    VertexShader* vs = GetObj<VertexShader>("VS_Forge");
    PixelShader*  ps = GetObj<PixelShader>("PS_Trail");
    if (!cam || !vs || !ps) return;

    const int N = TRAIL_SEGMENTS;
    if (!m_trailMesh)
    {
        m_trailVtx.resize(N * 6);
        MeshBuffer::Description d = {};
        d.pVtx = m_trailVtx.data(); d.vtxSize = sizeof(Vertex); d.vtxCount = (UINT)m_trailVtx.size();
        d.isWrite = true; d.topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        m_trailMesh = std::make_shared<MeshBuffer>(d);
    }
    XMFLOAT4X4 camM[2] = { cam->GetView(), cam->GetProj() };
    vs->WriteBuffer(0, camM);
    SetBlendMode(BLEND_ADD);
    SetDepthTest(DEPTH_ENABLE_TEST);
    const float len = SwordLength();

    const float VISIBLE = 0.01f;
    if (m_trailAlpha >= VISIBLE && m_trailHead > m_trailTail)
    {
        XMFLOAT4 col = TRAIL_COLOR;
        col.w *= m_trailAlpha;
        // inner (near the guard) and outer (tip) edge points at sample i; uv.x = along (0 tail .. 1 head), uv.y = across
        auto edgePoints = [&](int i, XMFLOAT3& inner, XMFLOAT3& outer) {
            const float th = Lerp::Linear(m_trailTail, m_trailHead, (float)i / N);
            const SwordPose p = SwingPose(th, m_trailDir);
            const XMVECTOR g = XMLoadFloat3(&p.guard), d = XMLoadFloat3(&p.dir);
            XMStoreFloat3(&inner, g + d * (len * TRAIL_INNER));
            XMStoreFloat3(&outer, g + d * len);
        };
        int v = 0;
        XMFLOAT3 in0, out0; edgePoints(0, in0, out0);
        for (int i = 1; i <= N; ++i)
        {
            XMFLOAT3 in1, out1; edgePoints(i, in1, out1);
            const float u0 = (float)(i - 1) / N, u1 = (float)i / N;
            m_trailVtx[v++] = { in0,  XMFLOAT2(u0, 0.0f), col };
            m_trailVtx[v++] = { out0, XMFLOAT2(u0, 1.0f), col };
            m_trailVtx[v++] = { in1,  XMFLOAT2(u1, 0.0f), col };
            m_trailVtx[v++] = { in1,  XMFLOAT2(u1, 0.0f), col };
            m_trailVtx[v++] = { out0, XMFLOAT2(u0, 1.0f), col };
            m_trailVtx[v++] = { out1, XMFLOAT2(u1, 1.0f), col };
            in0 = in1; out0 = out1;
        }
        m_trailMesh->Write(m_trailVtx.data());
        vs->Bind();
        ps->Bind();
        m_trailMesh->Draw(v);
    }

    SetBlendMode(BLEND_ALPHA);
    SetDepthTest(DEPTH_ENABLE_WRITE_TEST);
}

//--- Cut in two: the banner slams onto the screen (scale from big down to normal with a little
//    overshoot), shakes the view as it lands, holds, fades. 1 stroke = the 「一刀両断」 brush image,
//    more = "N太刀で両断". Drawn over everything (also during the finale's letterbox).
void SceneForge::DrawSeverBanner()
{
    if (m_cutBannerAt < 0.0f) return;
    const float age = m_time - m_cutBannerAt;
    if (age < SEVER_FLASH_SEC)   // the impact flash (the banner starts at the moment of the cut)
    {
        const ImVec2 d = ImGui::GetIO().DisplaySize;
        HudDrawList()->AddRectFilled(ImVec2(0, 0), d, IM_COL32(255, 250, 240, (int)(255 * SEVER_FLASH_ALPHA * (1.0f - age / SEVER_FLASH_SEC))));
    }
    if (age > BANNER_SLAM_SEC + BANNER_HOLD_SEC + BANNER_FADE_SEC) return;
    const float slam = Clamp01(age / BANNER_SLAM_SEC);
    if (!m_cutBannerLanded && slam >= 1.0f)
    {
        m_cutBannerLanded = true;
        if (m_cutBannerShake > 0.0f)
        {
            m_shake = fmaxf(m_shake, m_cutBannerShake);
            Audio::Play(Audio::SE_CUT_SLAM, BANNER_SLAM_VOLUME);
        }
    }
    const float scale = Lerp::Linear(m_cutBannerSlam, 1.0f, EaseOutBack(slam, BANNER_SLAM_BACK));
    const float fade  = 1.0f - Clamp01((age - BANNER_SLAM_SEC - BANNER_HOLD_SEC) / BANNER_FADE_SEC);
    const float alpha = fade * Clamp01(slam * 2.0f);   // appears as it slams in
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImDrawList* dl = HudDrawList();
    const ImVec2 c(disp.x * 0.5f, disp.y * BANNER_Y);
    if (m_cutBannerBrush)
    {
        std::shared_ptr<Texture> tex = TextureCache::Get(SEVER_BRUSH);
        if (tex && tex->GetResource())
        {
            const float w = disp.x * BANNER_W * scale;
            const float h = w * (float)tex->GetHeight() / (float)tex->GetWidth();
            dl->AddImage((ImTextureID)tex->GetResource(), ImVec2(c.x - w * 0.5f, c.y - h * 0.5f), ImVec2(c.x + w * 0.5f, c.y + h * 0.5f),
                         ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, (int)(255 * alpha)));
            return;
        }
    }
    char buf[64];
    sprintf_s(buf, sizeof(buf), (const char*)u8"両断 %d/%d", CutSeveredCount(), CUT_DUMMY_COUNT);	// 6a: the text banner is not used (every cut in two shows the brush); 6c decides it from the grade
    const float px = disp.y * BANNER_TEXT_H * scale;
    ImFont* jp = DebugUI::FontJPFor(px);
    const ImVec2 ts = jp->CalcTextSizeA(px, FLT_MAX, 0.0f, buf);
    DrawOutlinedText(dl, jp, px, c.x - ts.x * 0.5f, c.y - ts.y * 0.5f, IM_COL32(255, 240, 215, (int)(255 * alpha)), buf);
}

void SceneForge::DrawTestCut()
{
    CameraBase* cam = GetObj<CameraBase>("Camera");
    const float hi = StationHighlight(StationPropKey(Station::TestCut));
    for (CutTarget& t : m_cutTargets)
    {
        t.Draw(cam, hi);
        if (m_showCutDebug) t.DrawDebug(cam);
    }

    if (!SwordAsViewmodel()) DrawSwordHilt();   // walking with the sword: drawn with the blade in DrawViewmodel (Carry.cpp)
}

//--- The hilt: fitted when the blade reached the dummy (m_workAt == TestCut), wherever the blade is;
//    on the result screen the fitted sword lies on the anvil (m_resultHilt).
void SceneForge::DrawSwordHilt()
{
    CameraBase* cam = GetObj<CameraBase>("Camera");
    const bool fitted = (m_workAt == Station::TestCut) || (m_state == GAME_RESULT && m_resultHilt);
    if (!cam || !m_wpOk || !fitted || m_carrying) return;
    if (!m_hiltMetal) BuildHilt();
    // the hilt's axes from the blade's own world matrix: tang end, toward the tip, along the edge
    const int sign = SwordTipSign();
    const int la = AimSystem::LongAxis(m_wpMin, m_wpMax);
    const int ta = (m_wpThickAxis >= 0) ? m_wpThickAxis : (la + 1) % 3;
    const int wa = 3 - la - ta;
    const XMFLOAT3 c((m_wpMin.x + m_wpMax.x) * 0.5f, (m_wpMin.y + m_wpMax.y) * 0.5f, (m_wpMin.z + m_wpMax.z) * 0.5f);
    XMFLOAT3 grip = c;
    (&grip.x)[la] = (sign > 0) ? (&m_wpFinMin.x)[la] : (&m_wpFinMax.x)[la];
    auto axis = [](int a) { return XMVectorSet(a == 0 ? 1.0f : 0.0f, a == 1 ? 1.0f : 0.0f, a == 2 ? 1.0f : 0.0f, 0.0f); };
    const XMMATRIX W = WeaponWorld();
    const XMVECTOR d = XMVector3Normalize(XMVector3TransformNormal(XMVectorScale(axis(la), (float)sign), W));
    // seated a little up the blade: the guard covers the blade's root (2026-10-29 user: the blade met
    // the guard at a single point; real hilts sit over the tang and the shoulders of the blade)
    const XMVECTOR o = XMVector3TransformCoord(XMLoadFloat3(&grip), W) + d * m_hiltSeat;
    const XMVECTOR e = Orthonormal(XMVector3TransformNormal(axis(wa), W), d);
    const XMVECTOR t = XMVector3Cross(e, d);
    const XMMATRIX hilt(e, d, t, XMVectorSetW(o, 1.0f));
    std::shared_ptr<Texture> iron = TextureCache::Get(HILT_METAL_TEX), wood = TextureCache::Get(HILT_GRIP_TEX);
    const bool front = PushShowcaseDepth();   // the result showcase: in front of the room, like the blade
    LitRender::DrawMesh(m_hiltMetal.get(), iron.get(), hilt, cam, PropMaterials::Find(HILT_METAL_KEY));
    LitRender::DrawMesh(m_hiltGrip.get(),  wood.get(), hilt, cam, PropMaterials::Find(HILT_GRIP_KEY));
    if (front) PopShowcaseDepth();
}

//====================================================================
//  F4 "Place in front of me": move the dummy ahead of the player, facing them
//====================================================================
void SceneForge::PlaceCutTargetInFront()
{
    const XMFLOAT3 foot = m_player.GetPosition();
    const float yaw = m_player.GetYaw();
    m_cutPosXZ[0] = foot.x + sinf(yaw) * PLACE_DISTANCE;
    m_cutPosXZ[1] = foot.z + cosf(yaw) * PLACE_DISTANCE;
    m_cutYaw = yaw + XM_PI;   // facing the player
    ResetTestCut();
}

//--- The sword's feel scale for the test cut (m_cutFeel by grade; the tutorial cuts like an S sword).
float SceneForge::CutFeelScale() const
{
    if (CutPractice()) return m_cutFeel[0];
    switch (GradeLetter())
    {
    case 'S': return m_cutFeel[0];
    case 'A': return m_cutFeel[1];
    case 'B': return m_cutFeel[2];
    default:  return m_cutFeel[3];
    }
}
