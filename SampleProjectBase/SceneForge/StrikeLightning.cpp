// Part of SceneForge: the lightning of a PERFECT strike (2026-12-16 user: lightning flows from the hammer
// into the blade, like the lightning hammer in God of War = it feels great and makes players aim for PERFECT).
//
// Technique: procedural lightning by midpoint displacement. Start with a straight line, then repeatedly
// split every segment at its middle and push the middle point sideways by a random amount; the push halves
// at each level, so the bolt is jagged at every scale. Each bolt is drawn as a camera-facing ribbon
// (additive, no texture; the glow comes from PS_Lightning + the bloom).
// Search: "procedural lightning midpoint displacement", "lightning bolt shader billboard".
//
// The shape is rebuilt every BOLT_FLICKER_SEC with new random numbers = the flicker of real lightning.
// Bolts: a few from the hammer head down to the struck point, and two that crawl from the struck point
// along the blade toward both ends (their length grows over m_boltCrawlSec).
// ASCII comments only: this file is created without a BOM.
#include "SceneForge/SceneForge.h"
#include "SceneForge/SceneForge_Internal.h"
#include "CameraBase.h"
#include "MeshBuffer.h"
#include "Shader.h"
#include "DirectX.h"
#include "Audio.h"
#include <cmath>

using namespace DirectX;

const XMFLOAT3 SceneForge::BOLT_COLOR(0.30f, 0.55f, 1.0f);   // blue (the reference: God of War's lightning hammer). 2026-12-16 user: bluer than 0.55/0.78

namespace
{
    // Two unit vectors perpendicular to dir (and to each other): the directions a midpoint may be pushed.
    void PerpAxes(FXMVECTOR dir, XMVECTOR& u, XMVECTOR& v)
    {
        const float PARALLEL_LIMIT = 0.9f;   // dir almost vertical: build the axes from x instead of y
        const XMVECTOR ref = (fabsf(XMVectorGetY(dir)) > PARALLEL_LIMIT) ? XMVectorSet(1, 0, 0, 0) : XMVectorSet(0, 1, 0, 0);
        u = XMVector3Normalize(XMVector3Cross(dir, ref));
        v = XMVector3Cross(dir, u);
    }

    // Midpoint displacement from a to b: depth levels, the first push = length * jagged, halved each level.
    std::vector<XMFLOAT3> MakeBolt(const XMFLOAT3& a, const XMFLOAT3& b, int depth, float jagged)
    {
        std::vector<XMFLOAT3> pts = { a, b };
        const XMVECTOR va = XMLoadFloat3(&a), vb = XMLoadFloat3(&b);
        const float len = XMVectorGetX(XMVector3Length(vb - va));
        if (len < 1e-5f) return pts;
        XMVECTOR u, v; PerpAxes((vb - va) / len, u, v);
        float push = len * jagged;
        for (int level = 0; level < depth; ++level)
        {
            std::vector<XMFLOAT3> next;
            next.reserve(pts.size() * 2);
            for (size_t i = 0; i + 1 < pts.size(); ++i)
            {
                next.push_back(pts[i]);
                const XMVECTOR m = (XMLoadFloat3(&pts[i]) + XMLoadFloat3(&pts[i + 1])) * 0.5f
                                 + u * frand(-push, push) + v * frand(-push, push);
                XMFLOAT3 mp; XMStoreFloat3(&mp, m); next.push_back(mp);
            }
            next.push_back(pts.back());
            pts.swap(next);
            push *= 0.5f;
        }
        return pts;
    }
}

//--- The hammer head's center in the world (with the recoil = where it is drawn now).
XMFLOAT3 SceneForge::HammerHeadWorld()
{
    Model* hammer = GetObj<Model>("MdlHammer");
    if (!hammer) return m_aimWorld;
    if (!m_hammerHeadReady) { m_hammerHeadLocal = FindHammerHeadLocal(hammer); m_hammerHeadReady = true; }
    XMFLOAT3 head; XMStoreFloat3(&head, XMVector3TransformCoord(XMLoadFloat3(&m_hammerHeadLocal), HammerWorld(hammer)));
    return head;
}

//--- The moment of a PERFECT strike: remember where it hit and how far the blade reaches each way.
void SceneForge::SpawnStrikeLightning()
{
    m_boltAt = m_time;
    m_boltShapedAt = -1000.0f;   // build the shape on the next update
    m_boltStrike = HammerStrikePoint();
    m_boltStrike.y += BOLT_ALONG_LIFT;
    XMVECTOR e0, e1; IronEnds(WeaponWorld(), e0, e1);
    const XMVECTOR axis = XMVector3Normalize(e1 - e0);
    XMStoreFloat3(&m_boltAxis, axis);
    const XMVECTOR s = XMLoadFloat3(&m_boltStrike);
    // distance from the struck point to each end, measured along the blade
    m_boltReach[0] = fmaxf(XMVectorGetX(XMVector3Dot(s - e0, axis)), 0.0f);
    m_boltReach[1] = fmaxf(XMVectorGetX(XMVector3Dot(e1 - s, axis)), 0.0f);
    Audio::PlayAt(Audio::SE_BOLT, m_boltStrike, m_boltVolume);   // the crackle comes from where the bolt lands (2026-12-16: was the anvil ring)
}

//--- Every frame: rebuild the jagged shape every BOLT_FLICKER_SEC; gone after m_boltLife.
void SceneForge::UpdateStrikeLightning()
{
    const float age = m_time - m_boltAt;
    if (age < 0.0f || age > m_boltLife) { m_bolts.clear(); return; }
    if (m_time - m_boltShapedAt < BOLT_FLICKER_SEC) return;
    m_boltShapedAt = m_time;
    m_bolts.clear();

    const float fade = 1.0f - age / m_boltLife;   // 1 -> 0
    const float bright = fade * fade;             // fades fast at the end (a flash, not a slow dim)

    // from the hammer head down to the struck point (the head follows the rebound: the bolt stays attached)
    const XMFLOAT3 head = HammerHeadWorld();
    XMVECTOR hu, hv; PerpAxes(XMVector3Normalize(XMLoadFloat3(&m_boltStrike) - XMLoadFloat3(&head)), hu, hv);
    for (int i = 0; i < BOLT_HAMMER_COUNT; ++i)
    {
        XMFLOAT3 from;
        XMStoreFloat3(&from, XMLoadFloat3(&head) + hu * frand(-BOLT_HAMMER_SPREAD, BOLT_HAMMER_SPREAD) + hv * frand(-BOLT_HAMMER_SPREAD, BOLT_HAMMER_SPREAD));
        m_bolts.push_back({ MakeBolt(from, m_boltStrike, BOLT_DEPTH, BOLT_JAGGED), m_boltWidth, bright });
    }

    // along the blade toward both ends: the reach grows over m_boltCrawlSec (the lightning runs into the steel)
    const float crawl = (m_boltCrawlSec > 0.0f) ? fminf(age / m_boltCrawlSec, 1.0f) : 1.0f;
    const XMVECTOR s = XMLoadFloat3(&m_boltStrike), axis = XMLoadFloat3(&m_boltAxis);
    for (int side = 0; side < 2; ++side)
    {
        const float sign = side ? 1.0f : -1.0f;
        const float reach = m_boltReach[side] * crawl;
        if (reach < 1e-3f) continue;
        XMFLOAT3 to; XMStoreFloat3(&to, s + axis * (sign * reach));
        LightningBolt main = { MakeBolt(m_boltStrike, to, BOLT_DEPTH, BOLT_JAGGED), m_boltWidth, bright };
        // a branch from a random point of the main bolt, off to the side
        if (frand() < BOLT_BRANCH_CHANCE && main.pts.size() > 2)
        {
            const XMFLOAT3 at = main.pts[1 + (size_t)(frand() * (main.pts.size() - 2))];
            XMVECTOR bu, bv; PerpAxes(axis, bu, bv);
            XMFLOAT3 tip;
            XMStoreFloat3(&tip, XMLoadFloat3(&at) + (axis * sign + bu * frand(-1.0f, 1.0f)) * (reach * BOLT_BRANCH_LEN));
            m_bolts.push_back({ MakeBolt(at, tip, BOLT_DEPTH - 1, BOLT_JAGGED), m_boltWidth * BOLT_BRANCH_WIDTH, bright });
        }
        m_bolts.push_back(std::move(main));
    }
}

//--- Each segment = a quad that faces the camera (side = segment x view direction). uv.y = 0..1 across
//    (PS_Lightning: bright core in the middle, soft glow to the edges). Additive, depth-tested, no depth write.
void SceneForge::DrawStrikeLightning()
{
    if (m_bolts.empty()) return;
    CameraBase* cam = GetObj<CameraBase>("Camera");
    VertexShader* vs = GetObj<VertexShader>("VS_Forge");
    PixelShader*  ps = GetObj<PixelShader>("PS_Lightning");
    if (!cam || !vs || !ps) return;

    const int VERTS_PER_SEGMENT = 6;
    if (!m_boltMesh)
    {
        m_boltVtx.resize(BOLT_MAX_SEGMENTS * VERTS_PER_SEGMENT);
        MeshBuffer::Description d = {};
        d.pVtx = m_boltVtx.data(); d.vtxSize = sizeof(Vertex); d.vtxCount = (UINT)m_boltVtx.size();
        d.isWrite = true; d.topology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        m_boltMesh = std::make_shared<MeshBuffer>(d);
    }

    const XMFLOAT3 eyePos = cam->GetPos();
    const XMVECTOR eye = XMLoadFloat3(&eyePos);
    int v = 0;
    for (const LightningBolt& b : m_bolts)
    {
        const XMFLOAT4 col(BOLT_COLOR.x * m_boltIntensity, BOLT_COLOR.y * m_boltIntensity, BOLT_COLOR.z * m_boltIntensity, b.bright);
        for (size_t i = 0; i + 1 < b.pts.size(); ++i)
        {
            if (v + VERTS_PER_SEGMENT > (int)m_boltVtx.size()) break;
            const XMVECTOR p0 = XMLoadFloat3(&b.pts[i]), p1 = XMLoadFloat3(&b.pts[i + 1]);
            const XMVECTOR toEye = XMVector3Normalize(eye - (p0 + p1) * 0.5f);
            const XMVECTOR side = XMVector3Normalize(XMVector3Cross(p1 - p0, toEye)) * (b.width * 0.5f);
            XMFLOAT3 a0, a1, b0, b1;
            XMStoreFloat3(&a0, p0 - side); XMStoreFloat3(&a1, p0 + side);
            XMStoreFloat3(&b0, p1 - side); XMStoreFloat3(&b1, p1 + side);
            m_boltVtx[v++] = { a0, XMFLOAT2(0.0f, 0.0f), col };
            m_boltVtx[v++] = { a1, XMFLOAT2(0.0f, 1.0f), col };
            m_boltVtx[v++] = { b0, XMFLOAT2(1.0f, 0.0f), col };
            m_boltVtx[v++] = { b0, XMFLOAT2(1.0f, 0.0f), col };
            m_boltVtx[v++] = { a1, XMFLOAT2(0.0f, 1.0f), col };
            m_boltVtx[v++] = { b1, XMFLOAT2(1.0f, 1.0f), col };
        }
    }
    if (v == 0) return;

    XMFLOAT4X4 camM[2] = { cam->GetView(), cam->GetProj() };
    vs->WriteBuffer(0, camM);
    SetBlendMode(BLEND_ADD);
    SetDepthTest(DEPTH_ENABLE_TEST);
    m_boltMesh->Write(m_boltVtx.data());
    vs->Bind();
    ps->Bind();
    m_boltMesh->Draw(v);
    SetBlendMode(BLEND_ALPHA);
    SetDepthTest(DEPTH_ENABLE_WRITE_TEST);
}
