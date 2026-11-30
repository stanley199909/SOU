#include "TestCutStep.h"
#include "SceneForge/SceneForge.h"

void TestCutStep::OnEntry()
{
    m_phase = Phase::Wait;
    m_timer = 0.0f;
    m_forge->FitHilt();   // tempered blade in the tongs -> hilt fitted behind a fade, held in the hand
}

void TestCutStep::OnUpdate(float dt)
{
    switch (m_phase)
    {
    case Phase::Wait:
        if (!m_forge->TestCutSevered()) break;
        m_phase = Phase::Watch;
        m_timer = 0.0f;
        break;

    case Phase::Watch:                   // the halves fall; nothing else happens
        m_timer += dt;
        if (m_timer < WATCH_FALL_SEC) break;
        if (!m_forge->IsLastStep()) { m_forge->AdvanceStep(); break; }
        m_forge->BeginCutResult();       // the record is written, then the smithy result plays (free cutting can follow from it)
        m_phase = Phase::Result;
        break;

    case Phase::Result:                  // SceneForge runs the result and the free cutting after it; nothing more here
        break;
    }
}
