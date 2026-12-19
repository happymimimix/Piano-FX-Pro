/*************************************************************************************************
*
* File: GameState.cpp
*
* Description: Implements the game states and objects rendered into the graphics window
*              Contains the core game logic (IntroScreen, SplashScreen, MainScreen objects)
*
* Copyright (c) 2010 Brian Pantano. All rights reserved.
*
*************************************************************************************************/
#include <algorithm>
#include <tchar.h>
#include <dwmapi.h>
#include <d3d9types.h>
#include <numeric>
#include <lzma.h>
#include <Globals.h>
#include <GameState.h>
#include <Config.h>
#include <ConfigProcs.h>

const wstring GameState::Errors[] = { ErrorGameState };

// Sets to a random color
void ChannelSettings::SetColor() {
    SetColor(Util::RandColor(), 0.6, 0.2);
}

// Flips around windows format (ABGR) -> direct x format (ARGB)
void ChannelSettings::SetColor(color_t iColor, double dDark, double dVeryDark) {
    color_t R = (iColor >> 0) & 0xFF, dR, vdR;
    color_t G = (iColor >> 8) & 0xFF, dG, vdG;
    color_t B = (iColor >> 16) & 0xFF, dB, vdB;
    color_t A = (iColor >> 24) & 0xFF;

    color_t H, S, V;
    Util::RGBtoHSV(R, G, B, H, S, V);
    Util::HSVtoRGB(H, S, min(100, static_cast<color_t>(V * dDark)), dR, dG, dB);
    Util::HSVtoRGB(H, S, min(100, static_cast<color_t>(V * dVeryDark)), vdR, vdG, vdB);

    this->iOrigBGR = iColor;
    this->iPrimaryRGB = (A << 24) | (R << 16) | (G << 8) | (B << 0);
    this->iDarkRGB = (A << 24) | (dR << 16) | (dG << 8) | (dB << 0);
    this->iVeryDarkRGB = (A << 24) | (vdR << 16) | (vdG << 8) | (vdB << 0);
}

GameState::GameError GameState::ChangeState(GameState* pNextState, GameState** pDestObj) {
    // Null NextState is valid. Signifies no change in state.
    if (!pNextState)
        return Success;
    if (!pDestObj)
        return BadPointer;

    // Get rid of the old one. Carry over new window/renderer if needed
    if (*pDestObj)
    {
        if (!pNextState->m_hWnd) pNextState->m_hWnd = (*pDestObj)->m_hWnd;
        if (!pNextState->m_pRenderer) pNextState->m_pRenderer = (*pDestObj)->m_pRenderer;
        delete* pDestObj;
    }
    *pDestObj = pNextState;
    GameError iResult = pNextState->Init();
    if (iResult)
    {
        *pDestObj = new IntroScreen(pNextState->m_hWnd, pNextState->m_pRenderer);
        delete pNextState;
        iResult = (*pDestObj)->Init();
        return iResult;
    }


    return Success;
}

//-----------------------------------------------------------------------------
// IntroScreen GameState object
//-----------------------------------------------------------------------------

GameState::GameError IntroScreen::MsgProc(HWND, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg)
    {
    case WM_COMMAND:
    {
        winword_t iId = LOWORD(wParam);
        switch (iId)
        {
        case ID_CHANGESTATE:
            m_pNextState = reinterpret_cast<GameState*>(lParam);
            return Success;
        case ID_VIEW_RESETDEVICE:
            if (FAILED(m_pRenderer->ResetDevice())) return DirectXError;
            return Success;
        }
        break;
    }
    }

    return Success;
}

GameState::GameError IntroScreen::Init() {
    PointersInitialized = false;
    return Success;
}

GameState::GameError IntroScreen::Logic() {
    PointersInitialized = false;
    return Success;
}

GameState::GameError IntroScreen::Render() {
    if (FAILED(m_pRenderer->ResetDeviceIfNeeded())) return DirectXError;

    // Clear the backbuffer to a blue color
    color_t iColor = Config::GetConfig().GetVisualSettings().iBkgColor;
    color_t R = (iColor >> 0) & 0xFF;
    color_t G = (iColor >> 8) & 0xFF;
    color_t B = (iColor >> 16) & 0xFF;
    if (FAILED(m_pRenderer->ClearAndBeginScene(D3DCOLOR_XRGB(R, G, B)))) return DirectXError;
    m_pRenderer->AddText(StatisticsText1 L" v" VersionString, 1 << 5, 16, 6, 0xFF404040, ALIGN_AUTOSWAP RTL_ALIGN);
    m_pRenderer->AddText(StatisticsText1 L" v" VersionString, 1 << 5, 14, 4, 0xFFFFFFFF, ALIGN_AUTOSWAP RTL_ALIGN);

    // Present the backbuffer contents to the display
    if (FAILED(m_pRenderer->EndScene())) return DirectXError;
    if (FAILED(m_pRenderer->Present())) return DirectXError;

    return Success;
}

//-----------------------------------------------------------------------------
// SplashScreen GameState object
//-----------------------------------------------------------------------------

SplashScreen::SplashScreen(HWND hWnd, Renderer11* pRenderer) : GameState(hWnd, pRenderer) {
    m_pState = nullptr;
    HRSRC hResInfo = FindResource(NULL, MAKEINTRESOURCE(IDR_SPLASHMIDI), TEXT("MIDI"));
    HGLOBAL hRes = LoadResource(NULL, hResInfo);
    win32_t iSize = SizeofResource(NULL, hResInfo);
    unsigned char* pData = (unsigned char*)LockResource(hRes);

    Config& config = Config::GetConfig();
    const ControlSettings& cControl = config.GetControlSettings();

    // Parse MIDI
    if (!cControl.sSplashMIDI.empty()) {
        // this is REALLY BAD, but i can't figure out how to make it move ownership of the memory pool vector instead of copying
        m_MIDI.~MIDI();
        new (&m_MIDI) MIDI(cControl.sSplashMIDI);
        if (!m_MIDI.IsValid()) {
            MessageBoxW(hWnd, ErrorOpenSplash, ErrorTitle, MB_OK | MB_ICONERROR);
            m_MIDI.~MIDI();
            new (&m_MIDI) MIDI();
            goto SplashFailed;
        }
    }
    else {
    SplashFailed:
        constexpr uint8_t lzma_magic[] = { 0xFD, 0x37, 0x7A, 0x58, 0x5A, 0x00 };
        while (iSize >= LZMA_STREAM_HEADER_SIZE * 2 && !memcmp(pData, lzma_magic, sizeof(lzma_magic))) {
            unsigned char* compressed = pData;
            uint64_t decompressed_size = 0;
            lzma_stream strm = LZMA_STREAM_INIT;
            lzma_stream_flags stream_flags;
            lzma_index* index = nullptr;
            auto pos = (int64_t)iSize;
            lzma_ret ret;
            do {
                pos -= LZMA_STREAM_HEADER_SIZE;
                uint64_t footer_pos;
                for (;;) {
                    footer_pos = pos;

                    int i = 2;
                    if (*(uint32_t*)&compressed[footer_pos + 8] != 0)
                        break;

                    do {
                        pos -= 4;
                        --i;
                    } while (i >= 0 && *(uint32_t*)&compressed[footer_pos + i * 4] == 0);
                }
                ret = lzma_stream_footer_decode(&stream_flags, &compressed[footer_pos]);
                pos -= stream_flags.backward_size;
                lzma_index_decoder(&strm, &index, UINT64_MAX);
                strm.avail_in = stream_flags.backward_size;
                strm.next_in = &compressed[pos];
                pos += stream_flags.backward_size;
                ret = lzma_code(&strm, LZMA_RUN);
                pos -= stream_flags.backward_size + LZMA_STREAM_HEADER_SIZE;
                pos -= lzma_index_total_size(index);
                decompressed_size += lzma_index_uncompressed_size(index);
            } while (pos > 0);
            pData = new unsigned char[decompressed_size];
            uint8_t* write_ptr = pData;
            lzma_end(&strm);
            strm = LZMA_STREAM_INIT;
            lzma_stream_decoder(&strm, UINT64_MAX, LZMA_CONCATENATED);
            strm.next_in = compressed;
            strm.avail_in = iSize;
            bool done = false;
            lzma_action action = LZMA_RUN;
            while (!done) {
                if (strm.avail_in == 0)
                    action = LZMA_FINISH;
                lzma_ret ret = lzma_code(&strm, action);
                if (strm.avail_out == 0) {
                    auto remaining = min(decompressed_size - (write_ptr - pData), 1 << 20);
                    strm.next_out = write_ptr;
                    strm.avail_out = remaining;
                    write_ptr += remaining;
                }
                switch (ret) {
                case LZMA_STREAM_END:
                    done = true;
                    break;
                case LZMA_OK:
                    break;
                }
            }
            iSize = decompressed_size;
        }
        m_MIDI.ParseMIDI(pData, iSize);
        delete[] pData;
    }
    m_MIDI.ConnectNotes(); // Order's important here
    m_vEvents.reserve(m_MIDI.GetInfo().iEventCount);
    bool IsPostProcessOK = m_MIDI.PostProcess(m_vEvents);
    if (!IsPostProcessOK) {
        MessageBoxW(hWnd, Errors[GameError::OutOfMemory].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
        return;
    }
    // Allocate
    m_vTrackSettings.clear();
    m_vTrackSettings.resize(min(m_MIDI.GetInfo().iNumTracks, MaxTrackColors));
    m_pState = new dynamic_bitset(m_vEvents.size());
    InitState();
}

void SplashScreen::InitNotes(const vector<MIDIEvent*>& vEvents) {
    //Get only the channel events
    m_vEvents.reserve(vEvents.size());
    for (vector<MIDIEvent*>::const_iterator it = vEvents.begin(); it != vEvents.end(); ++it)
        if ((*it)->GetEventType() == MIDIEvent::ChannelEvent)
            m_vEvents.push_back(reinterpret_cast<MIDIChannelEvent*>(*it));
}

void SplashScreen::InitState() {
    static Config& config = Config::GetConfig();
    static const PlaybackSettings& cPlayback = config.GetPlaybackSettings();
    static const VisualSettings& cVisual = config.GetVisualSettings();

    m_iStartPos = NULL;
    m_iEndPos = IDX_MAX;
    m_llStartTime = m_MIDI.GetInfo().llFirstNote - 1000000;
    m_bMute = cPlayback.GetMute();

    SetChannelSettings(vector<bool>(), vector<bool>(), vector<color_t>(cVisual.TrackColors, cVisual.TrackColors + sizeof(cVisual.TrackColors) / sizeof(cVisual.TrackColors[0])));

    m_bUpdateNotePos = true;
}

GameState::GameError SplashScreen::Init() {
    PointersInitialized = false;
    static Config& config = Config::GetConfig();
    static const AudioSettings& cAudio = config.GetAudioSettings();
    if (cAudio.bKDMAPI) {
        m_OutDevice.OpenKDMAPI();
    }
    else {
        if (cAudio.iOutDevice >= 0)
            m_OutDevice.Open(cAudio.iOutDevice);
    }

    m_OutDevice.Reset();
    m_OutDevice.SetVolume(1.0);
    m_Timer.Init(false);

    return Success;
}

void SplashScreen::ColorChannel(track_t iTrack, chan_t iChannel, color_t iColor, bool bRandom) {
    if (bRandom)
        m_vTrackSettings[iTrack].aChannels[iChannel].SetColor();
    else
        m_vTrackSettings[iTrack].aChannels[iChannel].SetColor(iColor);
}

void SplashScreen::SetChannelSettings(const vector<bool>&, const vector<bool>&, const vector<color_t>& vColor) {
    const MIDI::MIDIInfo& mInfo = m_MIDI.GetInfo();
    const vector<MIDITrack*>& vTracks = m_MIDI.GetTracks();

    static Config& config = Config::GetConfig();
    static const VisualSettings& cVisual = config.GetVisualSettings();

#ifdef LIMIT_COLORS
    static bool IsEmpty[MaxTrackColors][16];
    memset(IsEmpty, true, sizeof(IsEmpty));
    for (track_t i = 0; i < mInfo.iNumTracks; i++) {
        const MIDITrack::MIDITrackInfo& info = vTracks[i]->GetInfo();
        for (chan_t j = 0; j < MaxChannelColors; j++) {
            if (info.aNoteCount[j] > 0) {
                IsEmpty[i % MaxTrackColors][j] = false;
            }
        }
    }
#endif

    idx_t iPos = 0;
    for (track_t i = 0; i < min(mInfo.iNumTracks, MaxTrackColors); i++)
    {
        const MIDITrack::MIDITrackInfo& mTrackInfo = vTracks[i]->GetInfo();
        for (chan_t j = 0; j < MaxChannelColors; j++) {
#ifdef LIMIT_COLORS
            if (!IsEmpty[i][j])
#else
            if (mTrackInfo.aNoteCount[j] > 0)
#endif
            {
                if (cVisual.bRandomizeColor) {
                    ColorChannel(i, j, 0, true);
                }
                else {
                    ColorChannel(i, j, vColor[iPos % vColor.size()]);
                }
                iPos++;
            }
        }
    }
    m_bUpdateNotePos = true;
}

GameState::GameError SplashScreen::MsgProc(HWND, UINT msg, WPARAM wParam, LPARAM lParam) {
    static Config& config = Config::GetConfig();
    static const AudioSettings& cAudio = config.GetAudioSettings();

    switch (msg)
    {
    case WM_COMMAND:
    {
        winword_t iId = LOWORD(wParam);
        switch (iId)
        {
        case ID_CHANGESTATE:
            m_pNextState = reinterpret_cast<GameState*>(lParam);
            return Success;
        case ID_VIEW_RESETDEVICE:
            m_bUpdateNotePos = true;
            if (FAILED(m_pRenderer->ResetDevice())) return DirectXError;
            return Success;
        }
        break;
    }
    case WM_DEVICECHANGE:
        if (cAudio.bKDMAPI) {
            m_OutDevice.OpenKDMAPI();
        }
        else {
            m_OutDevice.Open(cAudio.iOutDevice);
        }
        break;
    }

    return Success;
}

GameState::GameError SplashScreen::Logic() {
    static Config& config = Config::GetConfig();
    static PlaybackSettings& cPlayback = config.GetPlaybackSettings();

    // Set the state
    m_bMute = cPlayback.GetMute();
    m_dVolume = cPlayback.GetVolume();

    // Time stuff
    mms_t llElapsed = m_Timer.GetMicroSecs();
    m_Timer.Start();

    // Figure out start and end times for display
    if (m_llStartTime > m_MIDI.GetInfo().llTotalMicroSecs + 300000) {
        m_llStartTime = m_MIDI.GetInfo().llFirstNote - 1000000;
        m_iStartPos = NULL;
        m_iEndPos = IDX_MAX;
    }
    m_llStartTime = m_llStartTime + llElapsed;
    mms_t llEndTime = m_llStartTime + TimeSpan;

    // Needs start time to be set. For creating textparticles.
    RenderGlobals();

    // Advance start position
    while (m_iStartPos < static_cast<idx_t>(m_vEvents.size()) && m_vEvents[m_iStartPos]->GetAbsMicroSec() <= m_llStartTime)
    {
        const MIDIChannelEvent* pEvent = m_vEvents[m_iStartPos];
        if (IsNotNote(pEvent->GetChannelEventType())) {
            m_OutDevice.PlayEvent(pEvent->GetEventCode(), pEvent->GetParam1(), pEvent->GetParam2());
        }
        else if (!m_bMute && pEvent->HasSister()) {
            if (IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2())) {
                m_OutDevice.PlayEvent(pEvent->GetEventCode(), pEvent->GetParam1(), NoteVelFormula(pEvent->GetParam2()));
            }
            else {
                m_OutDevice.PlayEvent(off2on(pEvent->GetEventCode()), pEvent->GetParam1(), 0x00);
            }
        }
        if (IsNote(pEvent->GetChannelEventType()) && pEvent->HasSister()) {
            UpdateState(m_iStartPos, IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2()) ? IDX_MAX : pEvent->GetSisterIdx());
        }
        m_iStartPos++;
    }

    // Advance end position
    while (m_iEndPos + 1 < static_cast<idx_t>(m_vEvents.size()) && m_vEvents[m_iEndPos + 1]->GetAbsMicroSec() < llEndTime) m_iEndPos++;

    return Success;
}

void SplashScreen::UpdateState(idx_t idx, idx_t sister_idx) {
    if (sister_idx == IDX_MAX) {
        if (m_pState->IsActive(idx)) MessageBoxW(g_hWnd, Errors[GameError::BadPointer].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
        m_pState->Activate(idx);
    }
    else {
        if (!m_pState->IsActive(sister_idx)) MessageBoxW(g_hWnd, Errors[GameError::BadPointer].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
        m_pState->Deactivate(sister_idx);
    }
}

const float SplashScreen::SharpRatio = 0.65f;

GameState::GameError SplashScreen::Render() {
    if (FAILED(m_pRenderer->ResetDeviceIfNeeded())) return DirectXError;

    // Clear the backbuffer to a blue color
    color_t iColor = Config::GetConfig().GetVisualSettings().iBkgColor;
    int R = (iColor >> 0) & 0xFF;
    int G = (iColor >> 8) & 0xFF;
    int B = (iColor >> 16) & 0xFF;
    if (FAILED(m_pRenderer->ClearAndBeginScene(D3DCOLOR_XRGB(R, G, B)))) return DirectXError;
    RenderNotes();
    m_pRenderer->AddText(StatisticsText1 L" v" VersionString, 1 << 5, 16, 6, 0xFF404040, ALIGN_AUTOSWAP RTL_ALIGN);
    m_pRenderer->AddText(StatisticsText1 L" v" VersionString, 1 << 5, 14, 4, 0xFFFFFFFF, ALIGN_AUTOSWAP RTL_ALIGN);

    // Present the backbuffer contents to the display
    if (FAILED(m_pRenderer->EndScene())) return DirectXError;
    if (FAILED(m_pRenderer->Present())) return DirectXError;

    return Success;
}

void SplashScreen::RenderGlobals() {
    // Midi info
    const MIDI::MIDIInfo& mInfo = m_MIDI.GetInfo();
    m_iStartNote = mInfo.iMinNote;
    m_iEndNote = mInfo.iMaxNote;

    // Screen info
    m_fNotesX = 0.0f;
    m_fNotesCX = static_cast<float>(m_pRenderer->GetBufferWidth());
    m_fNotesY = 0.0f;
    m_fNotesCY = static_cast<float>(m_pRenderer->GetBufferHeight());

    // Keys info
    m_iAllWhiteKeys = MIDI::WhiteCount(m_iStartNote, m_iEndNote + 1);
    float fBuffer = (MIDI::IsSharp(m_iStartNote) ? SharpRatio / 2.0f : 0.0f) +
        (MIDI::IsSharp(m_iEndNote) ? SharpRatio / 2.0f : 0.0f);
    m_fWhiteCX = m_fNotesCX / (m_iAllWhiteKeys + fBuffer);

    // Round down start time. This is only used for rendering purposes
    mms_t llMicroSecsPP = static_cast<mms_t>(TimeSpan / m_fNotesCY + 0.5f);
    m_llRndStartTime = m_llStartTime - (m_llStartTime < 0 ? llMicroSecsPP : 0);
    m_llRndStartTime = (m_llRndStartTime / llMicroSecsPP) * llMicroSecsPP;

    if (m_bUpdateNotePos) GenNoteXTable();
}

void SplashScreen::RenderNotes() {
    // Do we have any notes to render?
    if (m_iStartPos >= static_cast<idx_t>(m_vEvents.size()) || m_iEndPos >= static_cast<idx_t>(m_vEvents.size())) return;

    // White held notes
    m_pState->ForEach([&](idx_t idx) {
        if (!MIDI::IsSharp(m_vEvents[idx]->GetParam1())) {
            RenderNote(m_vEvents[idx], true);
        }
        });
    // White falling notes
    for (idx_t i = m_iStartPos; i <= m_iEndPos && i != IDX_MAX; i++) {
        MIDIChannelEvent* pEvent = m_vEvents[i];
        if (IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2()) && pEvent->HasSister() &&
            !MIDI::IsSharp(pEvent->GetParam1()) &&
            m_iStartNote <= pEvent->GetParam1() && pEvent->GetParam1() <= m_iEndNote) {
            RenderNote(pEvent, false);
        }
    }
    // Sharp held notes
    m_pState->ForEach([&](idx_t idx) {
        if (MIDI::IsSharp(m_vEvents[idx]->GetParam1())) {
            RenderNote(m_vEvents[idx], true);
        }
        });
    // Sharp falling notes
    for (idx_t i = m_iStartPos; i <= m_iEndPos && i != IDX_MAX; i++) {
        MIDIChannelEvent* pEvent = m_vEvents[i];
        if (IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2()) && pEvent->HasSister() &&
            MIDI::IsSharp(pEvent->GetParam1()) &&
            m_iStartNote <= pEvent->GetParam1() && pEvent->GetParam1() <= m_iEndNote) {
            RenderNote(pEvent, false);
        }
    }
}

void SplashScreen::RenderNote(MIDIChannelEvent* pNote, bool Highlight) {
    key_t iNote = pNote->GetParam1();
    track_t iTrack = pNote->GetTrack() % MaxTrackColors;
    chan_t iChannel = pNote->GetChannel();
    mms_t llNoteStart = pNote->GetAbsMicroSec();
    mms_t llNoteEnd = pNote->GetSister(m_vEvents)->GetAbsMicroSec();

    const ChannelSettings& csTrack = m_vTrackSettings[iTrack].aChannels[iChannel];
    // Compute true positions
    float x = GetNoteX(iNote);
    float y = round(m_fNotesY + m_fNotesCY * (1.0f - static_cast<float>(llNoteStart - m_llRndStartTime) / TimeSpan));
    float cx = MIDI::IsSharp(iNote) ? m_fWhiteCX * SharpRatio : m_fWhiteCX;
    float cy = max(round(m_fNotesCY * static_cast<float>(llNoteEnd - llNoteStart) / TimeSpan), 0.0f) + 1.0f;
    float fDeflate = clamp(round(m_fWhiteCX * 0.15f / 2.0f), 1.0f, 3.0f);
    // Visualize!
    color_t iAlpha1 = (clamp(static_cast<mms_t>(0xFF * ((y - cy) / m_fNotesCY)), mms_t(0x00), mms_t(0xFF)) ^ 0xFF) << 24;
    color_t iAlpha2 = (clamp(static_cast<mms_t>(0xFF * (y / m_fNotesCY)), mms_t(0x00), mms_t(0xFF)) ^ 0xFF) << 24;
    color_t iAlpha3 = (clamp(static_cast<mms_t>(0x7F * ((y - cy) / m_fNotesCY)), mms_t(0x00), mms_t(0xFF)) ^ 0xFF) << 24;
    color_t iAlpha4 = (clamp(static_cast<mms_t>(0x7F * (y / m_fNotesCY)), mms_t(0x00), mms_t(0xFF)) ^ 0xFF) << 24;
    float fMinY = m_fNotesY - fDeflate;
    float fMaxY = m_fNotesY + m_fNotesCY + fDeflate;
    if (y > fMaxY) { cy -= (y - fMaxY); y = fMaxY; }
    if (y - cy < fMinY) { cy -= (fMinY - (y - cy)); y = fMinY + cy; }
    m_pRenderer->DrawRect(x, y - cy, cx, cy, csTrack.iVeryDarkRGB & 0x00FFFFFF | iAlpha3, csTrack.iVeryDarkRGB & 0x00FFFFFF | iAlpha3, csTrack.iVeryDarkRGB & 0x00FFFFFF | iAlpha4, csTrack.iVeryDarkRGB & 0x00FFFFFF | iAlpha4);
    m_pRenderer->DrawRect(x + fDeflate, y - cy + fDeflate, cx - fDeflate * 2.0f, cy - fDeflate * 2.0f, csTrack.iPrimaryRGB & 0x00FFFFFF | iAlpha1, csTrack.iDarkRGB & 0x00FFFFFF | iAlpha1, csTrack.iDarkRGB & 0x00FFFFFF | iAlpha2, csTrack.iPrimaryRGB & 0x00FFFFFF | iAlpha2);
    fMinY += fDeflate;
    fMaxY -= fDeflate;
    if (y > fMaxY) { cy -= (y - fMaxY); y = fMaxY; }
    if (y - cy < fMinY) { cy -= (fMinY - (y - cy)); y = fMinY + cy; }
    if (Highlight) m_pRenderer->DrawRect(x, y - cy, cx, cy, 0xFF7F7F7F, 0xFF7F7F7F, 0x7FFFFFFF, 0x7FFFFFFF);
}

void SplashScreen::GenNoteXTable() {
    m_bUpdateNotePos = false;
    for (key_t i = m_iStartNote; i <= m_iEndNote; i++) {
        key_t iWhiteKeys = MIDI::WhiteCount(m_iStartNote, i);
        float fStartX = (MIDI::IsSharp(m_iStartNote) - MIDI::IsSharp(i)) * SharpRatio / 2.0f;
        if (MIDI::IsSharp(i))
        {
            MIDI::Note eNote = MIDI::NoteVal(i);
            if (eNote == MIDI::CS || eNote == MIDI::FS) fStartX -= SharpRatio / 5.0f;
            else if (eNote == MIDI::AS || eNote == MIDI::DS) fStartX += SharpRatio / 5.0f;
        }
        notex_table[i] = m_fNotesX + m_fWhiteCX * (iWhiteKeys + fStartX);
    }
}

float SplashScreen::GetNoteX(key_t iNote) {
    return notex_table[iNote];
}

//-----------------------------------------------------------------------------
// MainScreen GameState object
//-----------------------------------------------------------------------------

MainScreen::MainScreen(wstring sMIDIFile, HWND hWnd, Renderer11* pRenderer) : GameState(hWnd, pRenderer), m_MIDI(sMIDIFile) {
    // Don't free uninitialized pointers!
    m_pState = nullptr;
    m_pStateReversed = nullptr;
    // Finish off midi processing
    if (!m_MIDI.IsValid()) return;
    m_MIDI.ConnectNotes(); // Order's important here
    m_vEvents.reserve(m_MIDI.GetInfo().iEventCount);
    bool IsPostProcessOK = m_MIDI.PostProcess(m_vEvents, &m_vMetaEvents, &m_vTempo, &m_vSignature, &m_vMarkers, &m_vReplayTable, &m_vColors, &m_vSysExEvents);
    if (!IsPostProcessOK) {
        MessageBoxW(hWnd, Errors[GameError::OutOfMemory].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
        return;
    }
    // Allocate
    m_vTrackSettings.clear();
    m_vTrackSettings.resize(min(m_MIDI.GetInfo().iNumTracks, MaxTrackColors));
    m_pState = new dynamic_bitset(m_vEvents.size());
    m_pStateReversed = nullptr;
    m_itNextTempo = 0;
    m_itNextSignature = 0;
    m_itNextMarker = 0;
    m_itNextColor = 0;
    m_itNextSysEx = 0;
    m_itReplayPosition = 0;
    m_iStartPosSub1Sec = 0;
    m_itReplayPositionSub1Sec = 0;
    ApplyCurrentTempo();
    ApplyCurrentSignature();
    ApplyCurrentMarker();

    // Initialize
    InitColors();
    InitState();
    m_bUpdateNotePos = true;

    g_LoadingProgress.stage = MIDILoadingProgress::Stage::Done;
}

// Display colors
void MainScreen::InitColors() {
    static Config& config = Config::GetConfig();
    static const VisualSettings& cVisual = config.GetVisualSettings();

    m_csBackground.SetColor(cVisual.iBkgColor, 0.7f, 1.3f);
    m_csKBBackground.SetColor(0x00999999 | (cVisual.iBkgColor & 0xFF000000), 0.4f, 0.0f);
    m_csKBRed.SetColor(cVisual.iBarColor, 0.5f);
    m_csKBWhite.SetColor(0x00FFFFFF | (cVisual.iBarColor & 0xFF000000), 0.8f, 0.6f);
    m_csKBSharp.SetColor(0x00404040 | (cVisual.iBarColor & 0xFF000000), 0.5f, 0.0f);
}

// Init state vars. Only those which validate the date.
void MainScreen::InitState() {
    static Config& config = Config::GetConfig();
    static const PlaybackSettings& cPlayback = config.GetPlaybackSettings();
    static const ViewSettings& cView = config.GetViewSettings();
    static const ControlSettings& cControl = config.GetControlSettings();
    static const VideoSettings& cVideo = config.GetVideoSettings();

    m_iStartPos = NULL;
    m_iEndPos = IDX_MAX;
    m_llMinTime = m_MIDI.GetInfo().llFirstNote - 3000000;
    m_llMaxTime = m_MIDI.GetInfo().llTotalMicroSecs + 500000;
    m_llStartTime = m_llMinTime;
    m_iStartTick = -1;
    m_bTrackPos = m_bTrackZoom = false;
    m_fTempZoomX = 1.0f;
    m_fTempOffsetX = m_fTempOffsetY = 0.0f;
    m_dFPS = 0.0;
    m_iFPSCount = 0;
    m_llFPSTime = 0;
    m_llPrevTime = m_llStartTime;
    m_iPrevTick = m_iStartTick;
    m_pMarkerData = nullptr;
    m_iMarkerSize = 0;
    m_iCurEncoding = cVideo.eTextEncoding;

    m_fZoomX = cView.GetZoomX();
    m_fOffsetX = cView.GetOffsetX();
    m_fOffsetY = cView.GetOffsetY();
    m_bPaused = true;
    m_bMute = cPlayback.GetMute();
    m_dSpeed = cPlayback.GetSpeed();
    m_dNSpeed = cPlayback.GetNSpeed();
    m_llTimeSpan = static_cast<mms_t>(3.0 * abs(m_dNSpeed) * 1000000);
    IsLastFrameReversed = m_dSpeed < 0;
    RECT rect = {};
    GetWindowRect(g_hWndGfx, &rect);
    m_iScreenWidth = rect.right - rect.left;
    m_iScreenHeight = rect.bottom - rect.top;
    
         if (m_MIDI.GetInfo().iNoteCount < 100000) { strcpy(Difficulty, "EZ Lv.1"); }
    else if (m_MIDI.GetInfo().iNoteCount < 200000) { strcpy(Difficulty, "EZ Lv.2"); }
    else if (m_MIDI.GetInfo().iNoteCount < 400000) { strcpy(Difficulty, "EZ Lv.3"); }
    else if (m_MIDI.GetInfo().iNoteCount < 600000) { strcpy(Difficulty, "EZ Lv.4"); }
    else if (m_MIDI.GetInfo().iNoteCount < 800000) { strcpy(Difficulty, "EZ Lv.5"); }
    else if (m_MIDI.GetInfo().iNoteCount < 1000000) { strcpy(Difficulty, "HD Lv.6"); }
    else if (m_MIDI.GetInfo().iNoteCount < 2000000) { strcpy(Difficulty, "HD Lv.7"); }
    else if (m_MIDI.GetInfo().iNoteCount < 4000000) { strcpy(Difficulty, "HD Lv.8"); }
    else if (m_MIDI.GetInfo().iNoteCount < 6000000) { strcpy(Difficulty, "HD Lv.9"); }
    else if (m_MIDI.GetInfo().iNoteCount < 8000000) { strcpy(Difficulty, "HD Lv.10"); }
    else if (m_MIDI.GetInfo().iNoteCount < 10000000) { strcpy(Difficulty, "IN Lv.11"); }
    else if (m_MIDI.GetInfo().iNoteCount < 20000000) { strcpy(Difficulty, "IN Lv.12"); }
    else if (m_MIDI.GetInfo().iNoteCount < 40000000) { strcpy(Difficulty, "IN Lv.13"); }
    else if (m_MIDI.GetInfo().iNoteCount < 60000000) { strcpy(Difficulty, "IN Lv.14"); }
    else if (m_MIDI.GetInfo().iNoteCount < 80000000) { strcpy(Difficulty, "IN Lv.15"); }
    else if (m_MIDI.GetInfo().iNoteCount < 100000000) { strcpy(Difficulty, "AT Lv.16"); }
    else if (m_MIDI.GetInfo().iNoteCount < 200000000) { strcpy(Difficulty, "AT Lv.17"); }
    else if (m_MIDI.GetInfo().iNoteCount < 400000000) { strcpy(Difficulty, "AT Lv.18"); }
    else { strcpy(Difficulty, "SP Lv.?"); }
    
    // m_Timer will be initialized *later*
    m_RealTimer.Init(false);
    m_bUpdateTrackColor = true;
    m_bUpdateNotePos = true;

    m_bDumpFrames = cControl.bDumpFrames;
    if (m_bDumpFrames) {
        //Running ffmpeg
        wchar_t buf[LONG_MAX_PATH] = {};
        swprintf(buf, _countof(buf), L"cd /d \"%s\" && md \"%s\\PianoFX_Framedump\" & start cmd /k ffmpeg -r 60 -f rawvideo -s %dx%d -pix_fmt bgra -i async:\\\\.\\pipe\\PFXdump -c:v h264 -qp 19 -pix_fmt yuv420p \"%s\\PianoFX_Framedump\\Output.mp4\"", GetExePath().c_str(), GetExePath().c_str(), m_iScreenWidth, m_iScreenHeight, GetExePath().c_str());
        m_hVideoPipe = CreateNamedPipe(TEXT("\\\\.\\pipe\\PFXdump"), PIPE_ACCESS_OUTBOUND, PIPE_TYPE_BYTE | PIPE_WAIT, PIPE_UNLIMITED_INSTANCES, static_cast<DWORD>(m_iScreenWidth * m_iScreenHeight * 4 * 120), 0, 0, nullptr);
        _wsystem(buf);
        ConnectNamedPipe(m_hVideoPipe, NULL);
    }

    InitKeyColor();
    AdvanceIterators(m_llStartTime, true);

    // Setup pointers
    Ptr_to_m_llStartTime = &m_llStartTime;
    Ptr_to_m_iStartTick = &m_iStartTick;
    Ptr_to_m_llMinTime = &m_llMinTime;
    Ptr_to_m_llMaxTime = &m_llMaxTime;
    Ptr_to_m_iPolyphony = &m_iPolyphony;
    Ptr_to_m_iNPS = &m_iNPS;
    Ptr_to_m_iPassed = &m_iPassed;
    Ptr_to_m_MIDI_iTotalNC = &m_MIDI.GetInfo().iNoteCount;
    Ptr_to_m_iWidth = &m_iScreenWidth;
    Ptr_to_m_iHeight = &m_iScreenHeight;
    Ptr_to_m_MIDI_iResolution = &m_MIDI.GetInfo().iDivision;
    Ptr_to_m_bUpdateNotePos = &m_bUpdateNotePos;
    Ptr_to_m_bUpdateTrackColor = &m_bUpdateTrackColor;
    Ptr_to_CE_VideoOutput = &m_Timer.m_bManualTimer;
    Ptr_to_CE_Connected = &CE_Connected;
    Ptr_to_CE_DoNextTick = &CE_DoNextTick;
    Ptr_to_CE_Responded = &CE_Responded;
    Ptr_to_CE_Disconnect = &CE_Disconnect;
    Ptr_to_CheatEngineCaption = &CheatEngineCaption[0];
    Ptr_to_CaptionContent = &CheatEngineCaption[1];
    Ptr_to_Difficulty = &Difficulty[0];

    CE_Disconnect = false;
}

// Called immediately before changing to this state
GameState::GameError MainScreen::Init() {
    PointersInitialized = false;
    static Config& config = Config::GetConfig();
    static const AudioSettings& cAudio = config.GetAudioSettings();
    if (cAudio.bKDMAPI) {
        m_OutDevice.OpenKDMAPI();
    }
    else {
        if (cAudio.iOutDevice >= 0)
            m_OutDevice.Open(cAudio.iOutDevice);
    }

    m_OutDevice.Reset();
    m_OutDevice.SetVolume(1.0);
    m_Timer.Init(config.m_bManualTimer || m_bDumpFrames);
    if (m_bDumpFrames) {
        m_Timer.SetFrameRate(60);
    }
    else if (m_Timer.m_bManualTimer) {
        // get the screen's refresh rate
        DWM_TIMING_INFO timing_info;
        memset(&timing_info, 0, sizeof(timing_info));
        timing_info.cbSize = sizeof(timing_info);
        if (FAILED(DwmGetCompositionTimingInfo(NULL, &timing_info))) {
            MessageBoxW(NULL, ErrorFPS, ErrorTitle, MB_OK | MB_ICONERROR);
            m_Timer.SetFrameRate(60);
        }
        else {
            m_Timer.SetFrameRate(ceil(static_cast<float>(timing_info.rateRefresh.uiNumerator) / static_cast<float>(timing_info.rateRefresh.uiDenominator)));
        }

    }

    return Success;
}

void MainScreen::ColorChannel(track_t iTrack, chan_t iChannel, color_t iColor, bool bRandom) {
    if (bRandom)
        m_vTrackSettings[iTrack].aChannels[iChannel].SetColor();
    else
        m_vTrackSettings[iTrack].aChannels[iChannel].SetColor(iColor);
}

void MainScreen::SetChannelSettings(const vector<bool>& vMuted, const vector<bool>& vHidden, const vector<color_t>& vColor) {
    const MIDI::MIDIInfo& mInfo = m_MIDI.GetInfo();
    const vector<MIDITrack*>& vTracks = m_MIDI.GetTracks();

    bool bMuted = vMuted.size() > 0;
    bool bHidden = vHidden.size() > 0;
    bool bColor = vColor.size() > 0;

#ifdef LIMIT_COLORS
    static bool IsEmpty[MaxTrackColors][16];
    memset(IsEmpty, true, sizeof(IsEmpty));
    for (track_t i = 0; i < mInfo.iNumTracks; i++) {
        const MIDITrack::MIDITrackInfo& info = vTracks[i]->GetInfo();
        for (chan_t j = 0; j < MaxChannelColors; j++) {
            if (info.aNoteCount[j] > 0) {
                IsEmpty[i % MaxTrackColors][j] = false;
            }
        }
    }
#endif

    idx_t iPos = 0;
    for (track_t i = 0; i < min(mInfo.iNumTracks, MaxTrackColors); i++) {
        const MIDITrack::MIDITrackInfo& mTrackInfo = vTracks[i]->GetInfo();
        for (chan_t j = 0; j < MaxChannelColors; j++) {
#ifdef LIMIT_COLORS
            if (!IsEmpty[i][j]) {
#else
            if (mTrackInfo.aNoteCount[j] > 0) {
#endif
                MuteChannel(i, j, bMuted ? vMuted[min(iPos, vMuted.size() - 1)] : false);
                HideChannel(i, j, bHidden ? vHidden[min(iPos, vHidden.size() - 1)] : false);
                if (bColor) {
                    ColorChannel(i, j, vColor[iPos % vColor.size()]);
                }
                else {
                    ColorChannel(i, j, 0, true);
                }
                iPos++;
            }
        }
    }
    m_bUpdateTrackColor = true;
    m_bUpdateNotePos = true;
}

GameState::GameError MainScreen::MsgProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    // Not thread safe, blah
    static Config& config = Config::GetConfig();
    static PlaybackSettings& cPlayback = config.GetPlaybackSettings();
    static ViewSettings& cView = config.GetViewSettings();
    static const ControlSettings& cControl = config.GetControlSettings();
    static const AudioSettings& cAudio = config.GetAudioSettings();

    switch (msg)
    {
        // Commands that were passed straight through because they're more involved than setting a state variable
    case WM_COMMAND:
    {
        winword_t iId = LOWORD(wParam);
        switch (iId)
        {
        case ID_CHANGESTATE:
            m_pNextState = reinterpret_cast<GameState*>(lParam);
            return Success;
        case ID_PLAY_STOP:
        {
            JumpTarget = m_llMinTime;
            JumpTo(m_llMinTime);
            cPlayback.SetStopped(true);
            JumpTarget = ~0;
            return Success;
        }
        case ID_PLAY_SKIPFWD:
        {
            bool StartTimer = (JumpTarget == ~0);
            JumpTarget = static_cast<mms_t>(m_llStartTime + cControl.dFwdBackSecs * S);
            if (StartTimer) SetTimer(g_hWnd, IDC_POSNDELAY, nxtdelay, NULL); //Async JumpTo process
            return Success;
        }
        case ID_PLAY_SKIPBACK:
        {
            bool StartTimer = (JumpTarget == ~0);
            JumpTarget = static_cast<mms_t>(m_llStartTime - cControl.dFwdBackSecs * S);
            if (StartTimer) SetTimer(g_hWnd, IDC_POSNDELAY, nxtdelay, NULL); //Async JumpTo process
            return Success;
        }
        case ID_VIEW_RESETDEVICE:
            m_bUpdateNotePos = true;
            if (FAILED(m_pRenderer->ResetDevice())) return DirectXError;
            return Success;
        case ID_VIEW_MOVEANDZOOM:
            if (cView.GetZoomMove())
            {
                cView.SetOffsetX(cView.GetOffsetX() + m_fTempOffsetX);
                cView.SetOffsetY(cView.GetOffsetY() + m_fTempOffsetY);
                cView.SetZoomX(cView.GetZoomX() * m_fTempZoomX);
                m_fTempOffsetX = 0.0f;
                m_fTempOffsetY = 0.0f;
                m_fTempZoomX = 1.0f;
                cView.SetZoomMove(false);
                config.SaveConfigValues();
                return Success;
            }
            else
            {
                cView.SetZoomMove(true);
                return Success;
            }
        case ID_VIEW_RESETMOVEANDZOOM:
            if (m_fTempOffsetX == 0.0f && m_fTempOffsetY == 0.0f && m_fTempZoomX == 1.0f) {
                cView.SetOffsetX(0.0f);
                cView.SetOffsetY(0.0f);
                cView.SetZoomX(1.0f);
            }
            m_fTempOffsetX = 0.0f;
            m_fTempOffsetY = 0.0f;
            m_fTempZoomX = 1.0f;
            m_bUpdateNotePos = true;
            config.SaveConfigValues();
            return Success;
        }
        break;
    }
    case WM_MOUSEWHEEL:
    {
        bool StartTimer = (JumpTarget == ~0);
        JumpTarget = static_cast<mms_t>(m_llStartTime + cControl.dFwdBackSecs * S * (static_cast<double>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<double>(WHEEL_DELTA)));
        if (StartTimer) SetTimer(g_hWnd, IDC_POSNDELAY, nxtdelay, NULL); //Async JumpTo process
        return Success;
    }
    // These are doubled from MainProcs.cpp. Allows to get rid of the Ctrl requirement for accellerators
    case WM_DEVICECHANGE:
        if (cAudio.bKDMAPI) {
            m_OutDevice.OpenKDMAPI();
        }
        else {
            m_OutDevice.Open(cAudio.iOutDevice);
        }
        break;
    case TBM_SETPOS:
    {
        bool StartTimer = (JumpTarget == ~0);
        JumpTarget = m_llMinTime + ((m_llMaxTime - m_llMinTime) * LOWORD(lParam)) / INT16_MAX;
        if (StartTimer) SetTimer(g_hWnd, IDC_POSNDELAY, nxtdelay, NULL); //Async JumpTo process
        break;
    }
    case WM_LBUTTONDOWN:
    {
        if (m_bZoomMove)
        {
            m_ptLastPos.x = (winword_t)LOWORD(lParam);
            m_ptLastPos.y = (winword_t)HIWORD(lParam);
            m_bTrackPos = true;
        }
        return Success;
    }
    case WM_RBUTTONDOWN:
    {
        if (!m_bZoomMove) return Success;
        m_ptLastPos.x = (winword_t)LOWORD(lParam);
        m_ptLastPos.y = (winword_t)HIWORD(lParam);
        m_ptStartZoom.x = static_cast<win32_t>((m_ptLastPos.x - m_fOffsetX - m_fTempOffsetX) / (m_fZoomX * m_fTempZoomX));
        m_ptStartZoom.y = static_cast<win32_t>(m_ptLastPos.y - m_fOffsetY - m_fTempOffsetY);
        m_bTrackZoom = true;
        return Success;
    }
    case WM_CAPTURECHANGED:
        m_bTrackPos = m_bTrackZoom = false;
        return Success;
    case WM_LBUTTONUP:
        m_bTrackPos = false;
        return Success;
    case WM_RBUTTONUP:
        m_bTrackZoom = false;
        return Success;
    case WM_MOUSEMOVE:
    {
        if (!m_bTrackPos && !m_bTrackZoom) return Success;
        winword_t x = LOWORD(lParam);
        winword_t y = HIWORD(lParam);
        winword_t dx = static_cast<winword_t>(x - m_ptLastPos.x);
        winword_t dy = static_cast<winword_t>(y - m_ptLastPos.y);

        if (m_bTrackPos)
        {
            m_fTempOffsetX += dx;
            m_fTempOffsetY += dy;
            m_bUpdateNotePos = true; //Update Note Pos! 
        }
        if (m_bTrackZoom)
        {
            float fOldX = m_fOffsetX + m_fTempOffsetX + m_ptStartZoom.x * m_fZoomX * m_fTempZoomX;
            m_fTempZoomX *= pow(2.0f, dx / 200.0f);
            float fNewX = m_fOffsetX + m_fTempOffsetX + m_ptStartZoom.x * m_fZoomX * m_fTempZoomX;
            m_fTempOffsetX = m_fTempOffsetX - (fNewX - fOldX);
            m_bUpdateNotePos = true; //Update Note Pos! 
        }

        m_ptLastPos.x = x;
        m_ptLastPos.y = y;
        return Success;
    }
    case WM_TIMER:
    {
        if (wParam == IDC_POSNDELAY) {
            KillTimer(g_hWnd, IDC_POSNDELAY);
            if (JumpTarget != ~0) {
                LARGE_INTEGER start, end, freq;
                QueryPerformanceFrequency(&freq);
                QueryPerformanceCounter(&start);
                JumpTo(JumpTarget, false);
                JumpTarget = ~0;
                QueryPerformanceCounter(&end);
                nxtdelay = max(1, min((end.QuadPart - start.QuadPart) * MS / freq.QuadPart, 1 << 9));
            }
        }
        return Success;
    }
    }

    return Success;
}

GameState::GameError MainScreen::Logic() {
    static Config& config = Config::GetConfig();
    static PlaybackSettings& cPlayback = config.GetPlaybackSettings();
    static const ViewSettings& cView = config.GetViewSettings();
    static const VisualSettings& cVisual = config.GetVisualSettings();
    static const VideoSettings& cVideo = config.GetVideoSettings();
    static const ControlSettings& cControl = config.GetControlSettings();

    // people are probably going to yell at me if you can't change the bar color during playback
    m_csKBRed.SetColor(cVisual.iBarColor, 0.5f);

    // Detect changes in state
    bool bPaused = cPlayback.GetPaused();
    double dSpeed = cPlayback.GetSpeed();
    double dNSpeed = cPlayback.GetNSpeed();
    bool bMute = cPlayback.GetMute();
    mms_t llTimeSpan = static_cast<mms_t>(3.0 * abs(dNSpeed) * 1000000);
    bool bPausedChanged = (bPaused != m_bPaused);
    bool bMuteChanged = (bMute != m_bMute);
    key_t velthrshld = cControl.iVelocityThreshold % (1 << 7);

    // Set the state
    m_bTickMode = cVideo.bTickBased && !(m_MIDI.GetInfo().iDivision & 0x8000);
    m_bPaused = bPaused;
    m_dSpeed = dSpeed;
    m_dNSpeed = dNSpeed;
    m_bMute = bMute;
    m_llTimeSpan = m_bTickMode ? abs(dNSpeed) * 3000 : llTimeSpan;
    m_dVolume = cPlayback.GetVolume();
    m_bShowKB = cView.GetKeyboard();
    m_bZoomMove = cView.GetZoomMove();
    m_fOffsetX = cView.GetOffsetX();
    m_fOffsetY = cView.GetOffsetY();
    m_fZoomX = cView.GetZoomX();
    if (!m_bZoomMove) m_bTrackPos = m_bTrackZoom = false;
    if (cVisual.eKeysShown == VisualSettings::All)
    {
        m_iStartNote = 0;
        m_iEndNote = 127;
    }
    else if (cVisual.eKeysShown == VisualSettings::Song)
    {
        const MIDI::MIDIInfo& mInfo = m_MIDI.GetInfo();
        m_iStartNote = mInfo.iMinNote;
        m_iEndNote = mInfo.iMaxNote;
    }
    else {
        m_iStartNote = max(0, min(127, min(cVisual.iFirstKey, cVisual.iLastKey)));
        m_iEndNote = max(0, min(127, max(cVisual.iFirstKey, cVisual.iLastKey)));
    }
    m_bFlipKeyboard = cVisual.iFirstKey > cVisual.iLastKey && cVisual.eKeysShown != 0 && cVisual.eKeysShown != 1;
    m_bSameWidth = cVideo.bSameWidth;
    m_bRemoveOverlaps = cVideo.bOR;
    m_bMapVel = cVideo.bMapVel;
    m_pRenderer->SetLimitFPS(cVideo.bLimitFPS);
    if (cVisual.iBkgColor != m_csBackground.iOrigBGR) m_csBackground.SetColor(cVisual.iBkgColor, 0.7f, 1.3f);

    if (cVideo.eTextEncoding != m_iCurEncoding) {
        m_iCurEncoding = cVideo.eTextEncoding;
        ApplyMarker(m_pMarkerData, m_iMarkerSize);
    }

    // Time stuff
    mms_t llElapsed = m_Timer.GetMicroSecs();
    mms_t llRealElapsed = m_RealTimer.GetMicroSecs();
    m_Timer.Start();
    m_RealTimer.Start();

    // Compute FPS
    m_llFPSTime += llRealElapsed;
    m_iFPSCount++;
    if (m_llFPSTime >= 100000)
    {
        m_dFPS = m_iFPSCount / (m_llFPSTime / 1000000.0);
        m_llFPSTime = m_iFPSCount = 0;
    }

    if ((bPausedChanged || bMuteChanged) && (m_bPaused || m_bMute)) m_OutDevice.AllNotesOff();

    // Figure out start and end times for display
    mms_t llOldStartTime = m_llStartTime;
    mms_t iOldStartTick = m_iStartTick;
    mms_t llNextStartTime = m_llStartTime + static_cast<mms_t>(llElapsed * m_dSpeed + 0.5);

    if (!m_bPaused) {
        m_llStartTime = llNextStartTime;
        AdvanceIterators(m_llStartTime, false);
        m_iStartTick = GetCurrentTick(m_llStartTime);
    }
    
    if (llOldStartTime != m_llPrevTime && JumpTarget == ~0) { // Handle time jump from cheat engine
        JumpTarget = m_llStartTime;
        JumpTo(m_llStartTime, true);
        JumpTarget = ~0;
    }
    m_llPrevTime = m_llStartTime;
    
    if (iOldStartTick != m_iPrevTick && JumpTarget == ~0) { // Handle tick jump from cheat engine
        // We need to find the tempo region that this jump lands in first, here we use upper_bound.
        const idx_t itCurTempo = m_itNextTempo;
        m_itNextTempo = static_cast<idx_t>(upper_bound(m_vTempo.begin(), m_vTempo.end(), iOldStartTick, [&](mtk_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsTick(); }) - m_vTempo.begin());
        ExtendFirstMetaEventToFirstNote(m_itNextTempo, m_vTempo);
        if (itCurTempo != m_itNextTempo) ApplyCurrentTempo();
        // Now use GetTickTime to figure out the corrisponding microsecond. 
        m_llStartTime = GetTickTime(iOldStartTick);
        // We can finally make the jump now! 
        JumpTarget = m_llStartTime;
        JumpTo(m_llStartTime, true);
        JumpTarget = ~0;
    }
    m_iPrevTick = m_iStartTick;

    mms_t llEndTime;
    if (m_bTickMode) {
        if (dNSpeed < 0) {
            llEndTime = m_iStartTick - m_llTimeSpan;
        }
        else {
            llEndTime = m_iStartTick + m_llTimeSpan;
        }
    }
    else {
        if (dNSpeed < 0) {
            llEndTime = m_llStartTime - m_llTimeSpan;
        }
        else {
            llEndTime = m_llStartTime + m_llTimeSpan;
        }
    }

    RenderGlobals();
    bool Reverse = m_dSpeed < 0;
    if (Reverse) {
        if (!IsLastFrameReversed) {
            m_iStartPos--;
            const mms_t llSub1Sec = m_llStartTime + S;
            m_iStartPosSub1Sec = static_cast<idx_t>(exponential_lower_bound(m_vEvents.begin(), m_vEvents.end(), llSub1Sec, m_vEvents.begin() + m_iStartPosSub1Sec, [&](MIDIChannelEvent* event, mms_t target) { return event->GetAbsMicroSec() < target; }) - m_vEvents.begin());
            m_itReplayPositionSub1Sec = static_cast<idx_t>(exponential_lower_bound(m_vReplayTable.begin(), m_vReplayTable.end(), llSub1Sec, m_vReplayTable.begin() + m_itReplayPositionSub1Sec, [&](idx_t index, mms_t target) { return m_vEvents[index]->GetAbsMicroSec() < target; }) - m_vReplayTable.begin());
        }
        IsLastFrameReversed = true;
    }
    else {
        if (IsLastFrameReversed) {
            m_iStartPos++;
            const mms_t llSub1Sec = m_llStartTime - S;
            m_iStartPosSub1Sec = static_cast<idx_t>(exponential_upper_bound(m_vEvents.begin(), m_vEvents.end(), llSub1Sec, m_vEvents.begin() + m_iStartPosSub1Sec, [&](mms_t target, MIDIChannelEvent* event) { return target < event->GetAbsMicroSec(); }) - m_vEvents.begin());
            m_itReplayPositionSub1Sec = static_cast<idx_t>(exponential_upper_bound(m_vReplayTable.begin(), m_vReplayTable.end(), llSub1Sec, m_vReplayTable.begin() + m_itReplayPositionSub1Sec, [&](mms_t target, idx_t index) { return target < m_vEvents[index]->GetAbsMicroSec(); }) - m_vReplayTable.begin());
        }
        IsLastFrameReversed = false;
    }

    // Advance the start position! 
    if (!m_bPaused) {
        // We want to use a different loop head in different scenario. 
        if (Reverse) goto ReversedLoopCondition; else goto NormalLoopCondition;
        ReversedLoopCondition:
        if (m_iStartPos < static_cast<idx_t>(m_vEvents.size()) && m_vEvents[m_iStartPos]->GetAbsMicroSec() >= m_llStartTime) goto LoopBody; else goto LoopEnd;
        NormalLoopCondition:
        if (m_iStartPos < static_cast<idx_t>(m_vEvents.size()) && m_vEvents[m_iStartPos]->GetAbsMicroSec() <= m_llStartTime) goto LoopBody; else goto LoopEnd;

        // Here comes the loop body! 
        LoopBody: {
            const MIDIChannelEvent* pEvent = m_vEvents[m_iStartPos];
            key_t key = pEvent->GetParam1();
            key_t vel = pEvent->GetParam2();
            idx_t ogsistidx = pEvent->GetSisterIdx();
            if (IsNote(pEvent->GetChannelEventType()) && pEvent->HasSister() && Reverse) {
                pEvent = m_vEvents[ogsistidx];
                vel = pEvent->GetParam2();
            }
            if (IsOff(pEvent->GetChannelEventType(), vel) && pEvent->HasSister()) {
                vel = pEvent->GetSister(m_vEvents)->GetParam2();
            }

            if (IsNotNote(pEvent->GetChannelEventType())) {
                if (pEvent->GetChannelEventType() == MIDIChannelEvent::ProgramChange && config.m_bPianoOverride) {
                    key = NULL;
                    vel = NULL;
                }
                if (pEvent->GetChannelEventType() == MIDIChannelEvent::PitchBend) {
                    m_pBendsValue[pEvent->GetChannel()] = ((vel << 7) | key) - (1<<13);
                    goto PitchBendUpdate; // Update PB display. 
                }
                if (pEvent->GetChannelEventType() == MIDIChannelEvent::Controller) {
                    if (key == MIDIChannelEvent::RPNType) {
                        Next_is_PBS[pEvent->GetChannel()] = (vel == MIDIChannelEvent::PBSRPNID);
                    }
                    if (key == MIDIChannelEvent::RPNData && Next_is_PBS[pEvent->GetChannel()]) {
                        m_pBendsRange[pEvent->GetChannel()] = vel;
                        PitchBendUpdate: // Update PB display. 
                        float NoteWidth = m_fNotesCX / static_cast<float>(m_iEndNote - m_iStartNote);
                        float ShiftAmount = m_pBendsRange[pEvent->GetChannel()] == 0 ? 0.0f : static_cast<float>(m_pBendsValue[pEvent->GetChannel()]) * (static_cast<float>(m_pBendsRange[pEvent->GetChannel()]) / static_cast<float>(1<<13));
                        if (m_bFlipKeyboard) ShiftAmount *= -1;
                        m_pBends[pEvent->GetChannel()] = NoteWidth * ShiftAmount;
                        m_bUpdateNotePos = true;
                    }
                }
                m_OutDevice.PlayEvent(pEvent->GetEventCode(), key, vel);
            }
            else if (!m_bMute && !m_vTrackSettings[pEvent->GetTrack() % MaxTrackColors].aChannels[pEvent->GetChannel()].bMuted && vel > velthrshld && pEvent->HasSister()) {
                // We're playing a note! 
                if (IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2())) {
                    m_OutDevice.PlayEvent(pEvent->GetEventCode(), key, NoteVelFormula(vel));
                }
                else {
                    m_OutDevice.PlayEvent(off2on(pEvent->GetEventCode()), key, 0x00);
                }
            }
            if (IsNote(pEvent->GetChannelEventType()) && pEvent->HasSister()) {
                idx_t idx = Reverse ? ogsistidx : static_cast<idx_t>(m_iStartPos);
                idx_t sister = IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2()) ? IDX_MAX : (Reverse ? static_cast<idx_t>(m_iStartPos) : ogsistidx);
                UpdateState(idx, sister);
            }

            // Advance loop counter and start the next itteration. 
            if (Reverse) {
                m_iStartPos--;
                goto ReversedLoopCondition;
            }
            else {
                m_iStartPos++;
                goto NormalLoopCondition;
            }
        }
        LoopEnd:;
    }

    // Advance the end position! 
    if (dNSpeed < 0) {
        if (!m_pStateReversed) {
            // Entering reversed drawing state
            m_pStateReversed = new dynamic_bitset(static_cast<idx_t>(m_vEvents.size()));
            auto itBegin = m_vEvents.begin();
            auto itEnd = m_vEvents.end();
            auto itMiddle = m_iEndPos + 1 + m_vEvents.begin();
            auto pState = m_pStateReversed;
            if (itMiddle != itEnd && itMiddle != itBegin)
            {
                // Find the previous note on...
                for (;;) {
                    itMiddle--;
                    if (IsOn((*itMiddle)->GetChannelEventType(), (*itMiddle)->GetParam2())) {
                        goto NoteOnFound;
                    }
                    else if (itMiddle == itBegin) {
                        // We already reached the start and it has still not been found?
                        goto SkipSearch;
                    }
                }
                NoteOnFound:
                // Found it!
                auto TargetNote = itMiddle;
                if ((*TargetNote)->HasSister() && (*TargetNote)->GetSisterIdx() >= m_iEndPos + 1) {
                    pState->Activate(TargetNote - m_vEvents.begin());
                }
                // Search for more held notes...
                idx_t iFound = 0;
                idx_t iSimultaneous = (*TargetNote)->GetSimultaneous();
                if (iSimultaneous > 0 && itMiddle != itBegin) {
                    for (;;) {
                        itMiddle--;
                        if (IsOn((*itMiddle)->GetChannelEventType(), (*itMiddle)->GetParam2())) {
                            if ((*itMiddle)->HasSister() && (*itMiddle)->GetSisterIdx() >= static_cast<idx_t>(TargetNote - itBegin)) {
                                iFound++;
                            }
                            if ((*itMiddle)->HasSister() && (*itMiddle)->GetSisterIdx() >= m_iEndPos + 1) {
                                pState->Activate(itMiddle - m_vEvents.begin());
                            }
                        }
                        if (itMiddle == itBegin || iFound >= iSimultaneous) {
                            // Either we've found enough or we've reached the start of the array
                            goto EndSearch;
                        }
                    }
                    EndSearch:
                    if (iFound != iSimultaneous) {
                        MessageBoxW(g_hWnd, Errors[GameError::JumpToFailure].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
                    }
                }
            }
            SkipSearch:;
        }
    } else {
        if (m_pStateReversed) {
            // Leaving reversed drawing state
            delete m_pStateReversed;
            m_pStateReversed = nullptr;
        }
    }
    unsigned char StateUpdateReturn = 0;
    if (m_bTickMode) {
        while (m_iEndPos != IDX_MAX && (m_iEndPos >= static_cast<idx_t>(m_vEvents.size()) || m_vEvents[m_iEndPos]->GetAbsTick() >= llEndTime)) {
            if (m_pStateReversed) {
                StateUpdateReturn = 0;
                Reverse = true;
                ReversedStateUpdate:
                const MIDIChannelEvent* pEvent = m_vEvents[m_iEndPos];
                idx_t ogsistidx = pEvent->GetSisterIdx();
                if (IsNote(pEvent->GetChannelEventType()) && pEvent->HasSister() && Reverse) {
                    pEvent = m_vEvents[ogsistidx];
                }
                if (IsNote(pEvent->GetChannelEventType()) && pEvent->HasSister()) {
                    idx_t idx = Reverse ? ogsistidx : static_cast<idx_t>(m_iEndPos);
                    idx_t sister = IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2()) ? IDX_MAX : (Reverse ? static_cast<idx_t>(m_iEndPos) : ogsistidx);
                    UpdateReversedState(idx, sister);
                }
                if (StateUpdateReturn) {
                    switch (StateUpdateReturn) {
                    case 1: goto StateUpdateReturnLocation_01;
                    case 2: goto StateUpdateReturnLocation_02;
                    case 3: goto StateUpdateReturnLocation_03;
                    default: MessageBoxW(g_hWnd, Errors[GameError::BadPointer].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
                    }
                }
            }
            m_iEndPos--; //Make sure we're 10000% not drawing any unnecessary notes! 
        }
        while (m_iEndPos + 1 < static_cast<idx_t>(m_vEvents.size()) && m_vEvents[m_iEndPos + 1]->GetAbsTick() < llEndTime) {
            if (m_pStateReversed) {
                StateUpdateReturn = 1;
                Reverse = false;
                m_iEndPos++;
                goto ReversedStateUpdate;
                StateUpdateReturnLocation_01:
                m_iEndPos--;
            }
            m_iEndPos++;
        }
    }
    else {
        while (m_iEndPos != IDX_MAX && (m_iEndPos >= static_cast<idx_t>(m_vEvents.size()) || m_vEvents[m_iEndPos]->GetAbsMicroSec() >= llEndTime)) {
            if (m_pStateReversed) {
                StateUpdateReturn = 2;
                Reverse = true;
                goto ReversedStateUpdate;
                StateUpdateReturnLocation_02:;
            }
            m_iEndPos--; //Make sure we're 10000% not drawing any unnecessary notes! 
        }
        while (m_iEndPos + 1 < static_cast<idx_t>(m_vEvents.size()) && m_vEvents[m_iEndPos + 1]->GetAbsMicroSec() < llEndTime) {
            if (m_pStateReversed) {
                StateUpdateReturn = 3;
                Reverse = false;
                m_iEndPos++;
                goto ReversedStateUpdate;
                StateUpdateReturnLocation_03:
                m_iEndPos--;
            }
            m_iEndPos++;
        }
    }

    // Update the position slider
    mms_t llOldPos = ((llOldStartTime - m_llMinTime) * INT16_MAX) / (m_llMaxTime - m_llMinTime);
    mms_t llNewPos = ((m_llStartTime - m_llMinTime) * INT16_MAX) / (m_llMaxTime - m_llMinTime);
    if (llOldPos != llNewPos && JumpTarget == ~0) cPlayback.SetPosition(LOWORD(llNewPos));

    // Song's over
    if ((m_dSpeed < 0) ? (m_llStartTime < m_llMinTime) : (m_llStartTime > m_llMaxTime)) {
        CE_Disconnect = true;
        if (m_bDumpFrames) {
            wchar_t buf[LONG_MAX_PATH] = {};
            swprintf(buf, LONG_MAX_PATH, L"start \"Result\" \"C:\\Windows\\Explorer.exe\" \"%s\\PianoFX_Framedump\\\"", GetExePath().c_str());
            _wsystem(buf);
            CloseHandle(m_hVideoPipe);
            m_bDumpFrames = false;
        }
        cPlayback.SetPaused(true, true);
    } else CE_Disconnect = false;

    if (m_Timer.m_bManualTimer) m_Timer.IncrementFrame();

    // Update root constants
    auto& root_consts = m_pRenderer->GetRootConstants();
    root_consts.deflate = clamp(round(m_fWhiteCX * 0.15f / 2.0f), 1.0f, 3.0f);
    root_consts.notes_y = m_fNotesY;
    root_consts.notes_cy = m_fNotesCY;
    root_consts.white_cx = m_fWhiteCX;
    root_consts.timespan = static_cast<float>(m_llTimeSpan);

    // Update fixed size constants
    if (m_bUpdateNotePos) {
        auto& fixed_consts = m_pRenderer->GetFixedSizeConstants();
        memcpy(&fixed_consts.note_x, &notex_table, sizeof(float) * 128);
        if (cVideo.bVisualizePitchBends)
            memcpy(&fixed_consts.bends, &m_pBends, sizeof(float) * 16);
        else
            memset(&fixed_consts.bends, 0, sizeof(float) * 16);
    }

    // Update track colors
    if (m_bUpdateTrackColor) {
        // We don't set value to false immediately here, we need to wait for the renderer. 
        auto* track_colors = m_pRenderer->GetTrackColors();
        for (track_t i = 0; i < min(m_vTrackSettings.size(), MaxTrackColors); i++) {
            for (chan_t j = 0; j < MaxChannelColors; j++) {
                auto& src = m_vTrackSettings[i].aChannels[j];
                auto& dst = track_colors[TnC_t(i) * TnC_t(16u) + TnC_t(j)];
                dst.primary = src.iPrimaryRGB;
                dst.dark = src.iDarkRGB;
                dst.darker = src.iVeryDarkRGB;
            }
        }
    }

    PointersInitialized = true;

    return Success;
}

void MainScreen::UpdateState(idx_t idx, idx_t sister_idx) {
    if (sister_idx == IDX_MAX) {
        if (m_pState->IsActive(idx) && JumpTarget == ~0) MessageBoxW(g_hWnd, Errors[GameError::BadPointer].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
        m_pState->Activate(idx);
    }
    else {
        if (!m_pState->IsActive(sister_idx) && JumpTarget == ~0) MessageBoxW(g_hWnd, Errors[GameError::BadPointer].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
        m_pState->Deactivate(sister_idx);
    }
}

void MainScreen::UpdateReversedState(idx_t idx, idx_t sister_idx) {
    if (sister_idx == IDX_MAX) {
        if (m_pStateReversed->IsActive(idx) && JumpTarget == ~0) MessageBoxW(g_hWnd, Errors[GameError::BadPointer].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
        m_pStateReversed->Activate(idx);
    }
    else {
        if (!m_pStateReversed->IsActive(sister_idx) && JumpTarget == ~0) MessageBoxW(g_hWnd, Errors[GameError::BadPointer].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
        m_pStateReversed->Deactivate(sister_idx);
    }
}

void MainScreen::JumpTo(mms_t llStartTime, bool loadingMode) {
    // Kill the music!
    if (!loadingMode) m_OutDevice.AllNotesOff();

    // Start time. Piece of cake!
    if (!loadingMode) m_llStartTime = min(max(llStartTime, m_llMinTime), m_llMaxTime);

    // Cache the old iterators.
    auto prev_itNextColor = m_itNextColor;
    auto prev_itNextSysEx = m_itNextSysEx;
    auto prev_itReplayPosition = m_itReplayPosition;
    // Advance them to the new position.
    AdvanceIterators(m_llStartTime, true);
    m_iStartTick = GetCurrentTick(m_llStartTime);

    // End time. Also piece of cake!
    mms_t llEndTime;
    if (m_dNSpeed < 0) {
        if (m_bTickMode) {
            llEndTime = m_iStartTick - m_llTimeSpan;
        }
        else {
            llEndTime = m_llStartTime - m_llTimeSpan;
        }
    }
    else {
        if (m_bTickMode) {
            llEndTime = m_iStartTick + m_llTimeSpan;
        }
        else {
            llEndTime = m_llStartTime + m_llTimeSpan;
        }
    }

    // Find start position...
    auto itBegin = m_vEvents.begin();
    auto itEnd = m_vEvents.end();
    auto itMiddle = lower_bound(itBegin, itEnd, m_llStartTime, [&](MIDIChannelEvent* lhs, const mms_t rhs) { return lhs->GetAbsMicroSec() < rhs; });
    m_iEndPos = m_iStartPos = itMiddle - m_vEvents.begin();

    // Find the notes that occur simultaneously with the previous note on...
    m_pState->Clear();
    auto pState = m_pState;
    SearchProcedure:
    if (itMiddle != itEnd && itMiddle != itBegin)
    {
        // Find the previous note on...
        for (;;) {
            itMiddle--;
            if (IsOn((*itMiddle)->GetChannelEventType(), (*itMiddle)->GetParam2())) {
                goto NoteOnFound;
            }
            else if (itMiddle == itBegin) {
                // We already reached the start and it has still not been found?
                goto SkipSearch;
            }
        }
        NoteOnFound:
        // Found it!
        auto TargetNote = itMiddle;
        if ((*TargetNote)->HasSister() && (*TargetNote)->GetSisterIdx() >= m_iEndPos) {
            pState->Activate(TargetNote - m_vEvents.begin());
        }
        // Search for more held notes...
        idx_t iFound = 0;
        idx_t iSimultaneous = (*TargetNote)->GetSimultaneous();
        if (iSimultaneous > 0 && itMiddle != itBegin) {
            for (;;) {
                itMiddle--;
                if (IsOn((*itMiddle)->GetChannelEventType(), (*itMiddle)->GetParam2())) {
                    if ((*itMiddle)->HasSister() && (*itMiddle)->GetSisterIdx() >= static_cast<idx_t>(TargetNote - itBegin)) {
                        iFound++;
                    }
                    if ((*itMiddle)->HasSister() && (*itMiddle)->GetSisterIdx() >= m_iEndPos) {
                        pState->Activate(itMiddle - m_vEvents.begin());
                    }
                }
                if (itMiddle == itBegin || iFound >= iSimultaneous) {
                    // Either we've found enough or we've reached the start of the array
                    goto EndSearch;
                }
            }
            EndSearch:
            if (iFound != iSimultaneous) {
                MessageBoxW(g_hWnd, Errors[GameError::JumpToFailure].c_str(), ErrorTitle, MB_OK | MB_ICONERROR);
            }
        }
    }
    SkipSearch:
    if (pState == m_pStateReversed) goto ReversedSearchReturn;

    // End position: a little tricky. Same as logic code. Only needed for paused jumping.
    // SearchProcedure walks itMiddle backwards, so restore it to the start position first.
    itMiddle = itBegin + m_iStartPos;
    if (m_bTickMode) {
        itMiddle = exponential_lower_bound(itBegin, itEnd, llEndTime, itMiddle, [&](MIDIChannelEvent* event, mms_t target) { return event->GetAbsTick() < target; });
    }
    else {
        itMiddle = exponential_lower_bound(itBegin, itEnd, llEndTime, itMiddle, [&](MIDIChannelEvent* event, mms_t target) { return event->GetAbsMicroSec() < target; });
    }
    m_iEndPos = itMiddle == itBegin ? IDX_MAX : static_cast<idx_t>(itMiddle - itBegin - 1);

    if (m_dNSpeed < 0) {
        if (!m_pStateReversed) {
            // Entering reversed drawing state
            m_pStateReversed = new dynamic_bitset(static_cast<idx_t>(m_vEvents.size()));
        }
        else {
            m_pStateReversed->Clear();
        }
        itMiddle = m_iEndPos + 1 + m_vEvents.begin();
        pState = m_pStateReversed;
        m_iEndPos++;
        goto SearchProcedure;
        ReversedSearchReturn:
        m_iEndPos--;
    }

    if (!loadingMode)
    {
        static PlaybackSettings& cPlayback = Config::GetConfig().GetPlaybackSettings();
        mms_t llNewPos = ((m_llStartTime - m_llMinTime) * INT16_MAX) / (m_llMaxTime - m_llMinTime);
        cPlayback.SetPosition(LOWORD(llNewPos));
    }

    IsLastFrameReversed = false;
    m_llPrevTime = m_llStartTime;
    m_iPrevTick = m_iStartTick;

    // Play skipped control change and program change: 
    if (!loadingMode) {
        if (m_itNextColor < prev_itNextColor) prev_itNextColor = 0;
        for (; prev_itNextColor < static_cast<idx_t>(m_vColors.size()) && prev_itNextColor != m_itNextColor; ++prev_itNextColor) ApplyColor(m_vMetaEvents[m_vColors[prev_itNextColor]]);
        if (m_itNextSysEx < prev_itNextSysEx) prev_itNextSysEx = 0;
        for (; prev_itNextSysEx < static_cast<idx_t>(m_vSysExEvents.size()) && prev_itNextSysEx != m_itNextSysEx; ++prev_itNextSysEx) SendSysEx(m_vSysExEvents[prev_itNextSysEx]);
        // I know there are more efficient ways to implement this, but this should be fast enough to be acceptable in practice.
        if (m_itReplayPosition < prev_itReplayPosition) prev_itReplayPosition = 0;
        for (; prev_itReplayPosition < static_cast<idx_t>(m_vReplayTable.size()) && prev_itReplayPosition != m_itReplayPosition; ++prev_itReplayPosition) {
            MIDIChannelEvent* const pEvent = m_vEvents[m_vReplayTable[prev_itReplayPosition]];
            key_t key = pEvent->GetParam1();
            key_t vel = pEvent->GetParam2();
            if (IsNotNote(pEvent->GetChannelEventType())) {
                if (pEvent->GetChannelEventType() == MIDIChannelEvent::ProgramChange && Config::GetConfig().m_bPianoOverride) {
                    key = NULL;
                    vel = NULL;
                }
                if (pEvent->GetChannelEventType() == MIDIChannelEvent::PitchBend) {
                    m_pBendsValue[pEvent->GetChannel()] = ((vel << 7) | key) - (1<<13);
                    goto PitchBendUpdate; // Update PB display. 
                }
                if (pEvent->GetChannelEventType() == MIDIChannelEvent::Controller) {
                    if (key == MIDIChannelEvent::RPNType) {
                        Next_is_PBS[pEvent->GetChannel()] = (vel == MIDIChannelEvent::PBSRPNID);
                    }
                    if (key == MIDIChannelEvent::RPNData && Next_is_PBS[pEvent->GetChannel()]) {
                        m_pBendsRange[pEvent->GetChannel()] = vel;
                        PitchBendUpdate: // Update PB display. 
                        float NoteWidth = m_fNotesCX / static_cast<float>(m_iEndNote - m_iStartNote);
                        float ShiftAmount = m_pBendsRange[pEvent->GetChannel()] == 0 ? 0.0f : static_cast<float>(m_pBendsValue[pEvent->GetChannel()]) * (static_cast<float>(m_pBendsRange[pEvent->GetChannel()]) / static_cast<float>(1 << 13));
                        if (m_bFlipKeyboard) ShiftAmount *= -1;
                        m_pBends[pEvent->GetChannel()] = NoteWidth * ShiftAmount;
                        m_bUpdateNotePos = true;
                    }
                }
                m_OutDevice.PlayEvent(pEvent->GetEventCode(), key, vel);
            }
        }
    }
}

void MainScreen::ApplyColor(MIDIMetaEvent * event) {
    const auto data = event->GetData();
    if ((event->GetMetaEventType() == MIDIMetaEvent::ColorEvent || event->GetMetaEventType() == MIDIMetaEvent::Proprietary) &&
        event->GetDataLen() >= 8 && data[0] == 0x00 && data[1] == 0x0F &&
        (data[2] <= 0x0F || data[2] == 0x7F) && data[3] == 0x00) {
        color_t color = ((0xFF - data[7]) << 24) | (data[6] << 16) | (data[5] << 8) | data[4];
        if (data[2] == 0x7F) {
            // All channels
            for (chan_t i = 0; i < MaxChannelColors; i++) {
                auto& chan_settings = m_vTrackSettings[event->GetTrack() % MaxTrackColors].aChannels[i];
                chan_settings.SetColor(color);
                chan_settings.bHidden = data[7] == 0;
            }
        }
        else {
            auto& chan_settings = m_vTrackSettings[event->GetTrack() % MaxTrackColors].aChannels[data[2]];
            chan_settings.SetColor(color);
            chan_settings.bHidden = data[7] == 0;
        }
        m_bUpdateTrackColor = true;
    }
}

void MainScreen::ApplyCamera(MIDIMetaEvent * event) {
    const auto data = event->GetData();
    if ((event->GetMetaEventType() == MIDIMetaEvent::CameraEvent || event->GetMetaEventType() == MIDIMetaEvent::Proprietary) &&
        event->GetDataLen() >= 8 && data[0] == 0x00 && data[1] == 0xF0) {
        winword_t command = (data[2] << 8) | data[3];
        win32_t parameter = (data[7] << 24) | (data[6] << 16) | (data[5] << 8) | data[4];
        switch (command) {

        }
    }
}

void MainScreen::ApplyMarker(unsigned char* data, msgln_t size) {
    m_pMarkerData = data;
    m_iMarkerSize = size;
    if (data) {
        static Config& config = Config::GetConfig();
        static const VideoSettings& cVideo = config.GetVideoSettings();

        auto temp_str = new char[size + 1];
        memcpy(temp_str, data, size);
        temp_str[size] = '\0';

        auto wide_len = MultiByteToWideChar(cVideo.eTextEncoding, 0, temp_str, size + 1, NULL, 0);
        auto wide_temp_str = new WCHAR[wide_len];
        MultiByteToWideChar(cVideo.eTextEncoding, 0, temp_str, size + 1, wide_temp_str, wide_len);

        m_sMarker = wstring(wide_temp_str);

        delete[] wide_temp_str;
        delete[] temp_str;
    }
    else {
        m_sMarker = wstring();
    }
}

// Advance program change, tempo, and signature
void MainScreen::SendSysEx(MIDISysExEvent * pSysEx) {
    if (!pSysEx || pSysEx->GetDataLen() == 0) return;
    unsigned char* pcMsg = new unsigned char[pSysEx->GetDataLen() + 1];
    pcMsg[0] = pSysEx->GetEventCode();
    memcpy(pcMsg + 1, pSysEx->GetData(), pSysEx->GetDataLen());
    m_OutDevice.PlaySysEx(pcMsg, pSysEx->GetDataLen() + 1);
    delete[] pcMsg;
}

void MainScreen::AdvanceIterators(mms_t llTime, bool bIsJump) {
    if (bIsJump) {
        const idx_t itCurTempo = m_itNextTempo;
        m_itNextTempo = static_cast<idx_t>(upper_bound(m_vTempo.begin(), m_vTempo.end(), llTime, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vTempo.begin());
        ExtendFirstMetaEventToFirstNote(m_itNextTempo, m_vTempo);
        if (itCurTempo != m_itNextTempo) ApplyCurrentTempo();
        
        const idx_t itCurSignature = m_itNextSignature;
        m_itNextSignature = static_cast<idx_t>(upper_bound(m_vSignature.begin(), m_vSignature.end(), llTime, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vSignature.begin());
        ExtendFirstMetaEventToFirstNote(m_itNextSignature, m_vSignature);
        if (itCurSignature != m_itNextSignature) ApplyCurrentSignature();
        
        const idx_t itCurMarker = m_itNextMarker;
        m_itNextMarker = static_cast<idx_t>(upper_bound(m_vMarkers.begin(), m_vMarkers.end(), llTime, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vMarkers.begin());
        ExtendFirstMetaEventToFirstNote(m_itNextMarker, m_vMarkers);
        if (itCurMarker != m_itNextMarker) ApplyCurrentMarker();
        
        m_itNextColor = static_cast<idx_t>(lower_bound(m_vColors.begin(), m_vColors.end(), llTime, [&](idx_t index, mms_t target) { return m_vMetaEvents[index]->GetAbsMicroSec() < target; }) - m_vColors.begin());
        
        m_itNextSysEx = static_cast<idx_t>(lower_bound(m_vSysExEvents.begin(), m_vSysExEvents.end(), llTime, [&](const MIDISysExEvent* message, mms_t target) { return message->GetAbsMicroSec() < target; }) - m_vSysExEvents.begin());
        
        m_itReplayPosition = static_cast<idx_t>(lower_bound(m_vReplayTable.begin(), m_vReplayTable.end(), llTime, [&](idx_t index, mms_t target) { return m_vEvents[index]->GetAbsMicroSec() < target; }) - m_vReplayTable.begin());
        
        const mms_t llSub1Sec = llTime - S;
        m_iStartPosSub1Sec = static_cast<idx_t>(lower_bound(m_vEvents.begin(), m_vEvents.end(), llSub1Sec, [&](MIDIChannelEvent* event, mms_t target) { return event->GetAbsMicroSec() < target; }) - m_vEvents.begin());
        m_itReplayPositionSub1Sec = static_cast<idx_t>(lower_bound(m_vReplayTable.begin(), m_vReplayTable.end(), llSub1Sec, [&](idx_t index, mms_t target) { return m_vEvents[index]->GetAbsMicroSec() < target; }) - m_vReplayTable.begin());
    }
    else {
        if (m_dSpeed < 0) {
            const idx_t itCurTempo = m_itNextTempo;
            m_itNextTempo = static_cast<idx_t>(exponential_upper_bound_left(m_vTempo.begin(), m_vTempo.end(), llTime, m_vTempo.begin() + m_itNextTempo, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vTempo.begin());
            ExtendFirstMetaEventToFirstNote(m_itNextTempo, m_vTempo);
            if (itCurTempo != m_itNextTempo) ApplyCurrentTempo();
            
            const idx_t itCurSignature = m_itNextSignature;
            m_itNextSignature = static_cast<idx_t>(exponential_upper_bound_left(m_vSignature.begin(), m_vSignature.end(), llTime, m_vSignature.begin() + m_itNextSignature, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vSignature.begin());
            ExtendFirstMetaEventToFirstNote(m_itNextSignature, m_vSignature);
            if (itCurSignature != m_itNextSignature) ApplyCurrentSignature();
            
            const idx_t itCurMarker = m_itNextMarker;
            m_itNextMarker = static_cast<idx_t>(exponential_upper_bound_left(m_vMarkers.begin(), m_vMarkers.end(), llTime, m_vMarkers.begin() + m_itNextMarker, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vMarkers.begin());
            ExtendFirstMetaEventToFirstNote(m_itNextMarker, m_vMarkers);
            if (itCurMarker != m_itNextMarker) ApplyCurrentMarker();
            
            for (; m_itNextColor != 0 && m_vMetaEvents[m_vColors[m_itNextColor - 1]]->GetAbsMicroSec() >= llTime; --m_itNextColor) ApplyColor(m_vMetaEvents[m_vColors[m_itNextColor - 1]]);
            
            for (; m_itNextSysEx != 0 && m_vSysExEvents[m_itNextSysEx - 1]->GetAbsMicroSec() >= llTime; --m_itNextSysEx) SendSysEx(m_vSysExEvents[m_itNextSysEx - 1]);
            
            m_itReplayPosition = static_cast<idx_t>(exponential_lower_bound_left(m_vReplayTable.begin(), m_vReplayTable.end(), llTime, m_vReplayTable.begin() + m_itReplayPosition, [&](idx_t index, mms_t target) { return m_vEvents[index]->GetAbsMicroSec() < target; }) - m_vReplayTable.begin());
            
            const mms_t llSub1Sec = llTime + S;
            m_iStartPosSub1Sec = static_cast<idx_t>(exponential_lower_bound_left(m_vEvents.begin(), m_vEvents.end(), llSub1Sec, m_vEvents.begin() + m_iStartPosSub1Sec, [&](MIDIChannelEvent* event, mms_t target) { return event->GetAbsMicroSec() < target; }) - m_vEvents.begin());
            m_itReplayPositionSub1Sec = static_cast<idx_t>(exponential_lower_bound_left(m_vReplayTable.begin(), m_vReplayTable.end(), llSub1Sec, m_vReplayTable.begin() + m_itReplayPositionSub1Sec, [&](idx_t index, mms_t target) { return m_vEvents[index]->GetAbsMicroSec() < target; }) - m_vReplayTable.begin());
        }
        else {
            const idx_t itCurTempo = m_itNextTempo;
            m_itNextTempo = static_cast<idx_t>(exponential_upper_bound_right(m_vTempo.begin(), m_vTempo.end(), llTime, m_vTempo.begin() + m_itNextTempo, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vTempo.begin());
            ExtendFirstMetaEventToFirstNote(m_itNextTempo, m_vTempo);
            if (itCurTempo != m_itNextTempo) ApplyCurrentTempo();
            
            const idx_t itCurSignature = m_itNextSignature;
            m_itNextSignature = static_cast<idx_t>(exponential_upper_bound_right(m_vSignature.begin(), m_vSignature.end(), llTime, m_vSignature.begin() + m_itNextSignature, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vSignature.begin());
            ExtendFirstMetaEventToFirstNote(m_itNextSignature, m_vSignature);
            if (itCurSignature != m_itNextSignature) ApplyCurrentSignature();
            
            const idx_t itCurMarker = m_itNextMarker;
            m_itNextMarker = static_cast<idx_t>(exponential_upper_bound_right(m_vMarkers.begin(), m_vMarkers.end(), llTime, m_vMarkers.begin() + m_itNextMarker, [&](mms_t target, idx_t index) { return target < m_vMetaEvents[index]->GetAbsMicroSec(); }) - m_vMarkers.begin());
            ExtendFirstMetaEventToFirstNote(m_itNextMarker, m_vMarkers);
            if (itCurMarker != m_itNextMarker) ApplyCurrentMarker();
            
            for (; m_itNextColor < static_cast<idx_t>(m_vColors.size()) && m_vMetaEvents[m_vColors[m_itNextColor]]->GetAbsMicroSec() <= llTime; ++m_itNextColor) ApplyColor(m_vMetaEvents[m_vColors[m_itNextColor]]);
            
            for (; m_itNextSysEx < static_cast<idx_t>(m_vSysExEvents.size()) && m_vSysExEvents[m_itNextSysEx]->GetAbsMicroSec() <= llTime; ++m_itNextSysEx) SendSysEx(m_vSysExEvents[m_itNextSysEx]);
            
            m_itReplayPosition = static_cast<idx_t>(exponential_upper_bound_right(m_vReplayTable.begin(), m_vReplayTable.end(), llTime, m_vReplayTable.begin() + m_itReplayPosition, [&](mms_t target, idx_t index) { return target < m_vEvents[index]->GetAbsMicroSec(); }) - m_vReplayTable.begin());
            
            const mms_t llSub1Sec = llTime - S;
            m_iStartPosSub1Sec = static_cast<idx_t>(exponential_upper_bound_right(m_vEvents.begin(), m_vEvents.end(), llSub1Sec, m_vEvents.begin() + m_iStartPosSub1Sec, [&](mms_t target, MIDIChannelEvent* event) { return target < event->GetAbsMicroSec(); }) - m_vEvents.begin());
            m_itReplayPositionSub1Sec = static_cast<idx_t>(exponential_upper_bound_right(m_vReplayTable.begin(), m_vReplayTable.end(), llSub1Sec, m_vReplayTable.begin() + m_itReplayPositionSub1Sec, [&](mms_t target, idx_t index) { return target < m_vEvents[index]->GetAbsMicroSec(); }) - m_vReplayTable.begin());
        }
    }
}

// Apply state represented by one-past meta-event cursors.
void MainScreen::ApplyCurrentTempo() {
    if (m_itNextTempo != 0) {
        MIDIMetaEvent* const pEvent = m_vMetaEvents[m_vTempo[m_itNextTempo - 1]];
        MIDI::Parse24Bit(pEvent->GetData(), 3, reinterpret_cast<uint32_t*>(&m_iMicroSecsPerBeat));
        m_iMicroSecsPerBeat |= !m_iMicroSecsPerBeat; //Clamp to > 0
        m_iLastTempoTick = pEvent->GetAbsTick();
        m_llLastTempoTime = pEvent->GetAbsMicroSec();
    }
    else {
        m_iMicroSecsPerBeat = 500000;
        m_llLastTempoTime = m_iLastTempoTick = 0;
    }
}

void MainScreen::ApplyCurrentSignature() {
    if (m_itNextSignature != 0) {
        MIDIMetaEvent* const pEvent = m_vMetaEvents[m_vSignature[m_itNextSignature - 1]];
        m_iBeatsPerMeasure = pEvent->GetData()[0];
        m_iBeatType = 1 << pEvent->GetData()[1];
        m_iClocksPerMet = pEvent->GetData()[2];
        m_iLastSignatureTick = pEvent->GetAbsTick();
    }
    else {
        m_iBeatsPerMeasure = 4;
        m_iBeatType = 4;
        m_iClocksPerMet = 24;
        m_iLastSignatureTick = 0;
    }
}

void MainScreen::ApplyCurrentMarker() {
    if (m_itNextMarker != 0) {
        MIDIMetaEvent* const pEvent = m_vMetaEvents[m_vMarkers[m_itNextMarker - 1]];
        ApplyMarker(pEvent->GetData(), pEvent->GetDataLen());
    }
    else {
        ApplyMarker(nullptr, 0);
    }
}

void MainScreen::ExtendFirstMetaEventToFirstNote(idx_t& itCurrent, const vector<idx_t>& vEventMap) {
    if (itCurrent == 0 && !vEventMap.empty() && m_vMetaEvents[vEventMap.front()]->GetAbsMicroSec() <= m_MIDI.GetInfo().llFirstNote) itCurrent = 1;
}

// Gets the tick corresponding to llStartTime using current tempo
mtk_t MainScreen::GetCurrentTick(mms_t llStartTime) {
    return GetCurrentTick(llStartTime, m_iLastTempoTick, m_llLastTempoTime, m_iMicroSecsPerBeat);
}

mtk_t MainScreen::GetCurrentTick(mms_t llStartTime, mtk_t iLastTempoTick, mms_t llLastTempoTime, bpm_t iMicroSecsPerBeat) {
    uint16_t iDivision = m_MIDI.GetInfo().iDivision;
    if (!(iDivision & 0x8000))
    {
        if (llStartTime >= llLastTempoTime)
            return iLastTempoTick + static_cast<mtk_t>((iDivision * (llStartTime - llLastTempoTime)) / iMicroSecsPerBeat);
        else
            return iLastTempoTick - static_cast<mtk_t>((iDivision * (llLastTempoTime - llStartTime) + 1) / iMicroSecsPerBeat) - 1;
    }
    else {
        unsigned char iFramesPerSec = static_cast<unsigned char>(-static_cast<signed char>(m_MIDI.GetInfo().iDivision >> 8));
        unsigned char iTicksPerFrame = m_MIDI.GetInfo().iDivision & 0xFF;
        iFramesPerSec |= !iFramesPerSec; // Clamp to > 0
        iTicksPerFrame |= !iTicksPerFrame; // Clamp to > 0
        double dTicksPerMicrosecond = static_cast<double>(iTicksPerFrame * iFramesPerSec) / static_cast<double>(S);
        return static_cast<mtk_t>(static_cast<double>(llStartTime) * dTicksPerMicrosecond);
    }
}

// Gets the time corresponding to the tick
mms_t MainScreen::GetTickTime(mtk_t iTick) {
    return GetTickTime(iTick, m_iLastTempoTick, m_llLastTempoTime, m_iMicroSecsPerBeat);
}

mms_t MainScreen::GetTickTime(mtk_t iTick, mtk_t iLastTempoTick, mms_t llLastTempoTime, bpm_t iMicroSecsPerBeat) {
    uint16_t iDivision = m_MIDI.GetInfo().iDivision;
    if (!(iDivision & 0x8000)) {
        return llLastTempoTime + (static_cast<mms_t>(iMicroSecsPerBeat) * (iTick - iLastTempoTick)) / iDivision;
    }
    else {
        unsigned char iFramesPerSec = static_cast<unsigned char>(-static_cast<signed char>(m_MIDI.GetInfo().iDivision >> 8));
        unsigned char iTicksPerFrame = m_MIDI.GetInfo().iDivision & 0xFF;
        iFramesPerSec |= !iFramesPerSec; // Clamp to > 0
        iTicksPerFrame |= !iTicksPerFrame; // Clamp to > 0
        double dTicksPerMicrosecond = static_cast<double>(iTicksPerFrame * iFramesPerSec) / static_cast<double>(S);
        return static_cast<mms_t>(static_cast<double>(iTick) / dTicksPerMicrosecond);
    }
}

// Rounds up to the nearest beat
bpm_t MainScreen::GetBeat(mtk_t iTick, bpm_t iBeatType, mtk_t iLastSignatureTick) {
    uint16_t iDivision = m_MIDI.GetInfo().iDivision;
    mtk_t iTickOffset = iTick - iLastSignatureTick;
    if (iDivision & 0x8000) { return -1; }
    else {
        m_CurBeat = (iTickOffset * iBeatType) / (iDivision * 4);

        if (iTickOffset > 0) {
            return (iTickOffset * iBeatType - 1) / (iDivision * 4) + 1;
        }
        else {
            return (iTickOffset * iBeatType) / (iDivision * 4);
        }
    }

}

// Rounds up to the nearest beat
mtk_t MainScreen::GetBeatTick(mtk_t iTick, bpm_t iBeatType, mtk_t iLastSignatureTick) {
    uint16_t iDivision = m_MIDI.GetInfo().iDivision;
    if (iDivision & 0x8000) { return -1; }
    else {
        return iLastSignatureTick + (GetBeat(iTick, iBeatType, iLastSignatureTick) * iDivision * 4) / iBeatType;
    }
}

const float MainScreen::SharpRatio = 0.65f;
const float MainScreen::KBPercent = 0.25f;
const float MainScreen::KeyRatio = 0.1775f;

GameState::GameError MainScreen::Render()
{
    if (FAILED(m_pRenderer->ResetDeviceIfNeeded())) return DirectXError;

    // Update background if it changed
    static Config& config = Config::GetConfig();
    static const VisualSettings& cVisual = config.GetVisualSettings();
    const PlaybackSettings& cPlayback = config.GetPlaybackSettings();
    if (cVisual.sBackground != m_sCurBackground || cVisual.sBackground.empty()) {
        m_bBackgroundLoaded = cVisual.sBackground.empty() ? false : m_pRenderer->LoadBackgroundBitmap(cVisual.sBackground);
        m_sCurBackground = cVisual.sBackground;
    }

    if (FAILED(m_pRenderer->ClearAndBeginScene(m_csBackground.iPrimaryRGB))) return DirectXError;

    if (m_fZoomX * m_fTempZoomX != 0.0f) {
        RenderLines();
        RenderNotes();
        if (m_bShowKB) RenderKeys();
    }
    RenderText();

    // Present the backbuffer contents to the display
    if (FAILED(m_pRenderer->EndScene(m_bBackgroundLoaded))) return DirectXError;

    // Frame dump!
    if (config.m_bManualTimer && CE_Connected) {
        // Send a signal to CE and wait for CE to do its job...
        CE_DoNextTick = true;
        while (!CE_Responded) { _mm_pause(); }
        // CE has responded! 
        CE_Responded = false;
    }
    // Dump frame!!!!
    if (m_bDumpFrames && !cPlayback.GetPaused()) {
        // Write to pipe
        HWND hGDI = FindWindowW(L"PFXGDI", NULL);
        if (CE_Connected && IsWindow(hGDI)) {
            char* Frame = new char[m_pRenderer->GetBufferWidth() * m_pRenderer->GetBufferHeight() * 4];
            HRESULT res = GetGDI(hGDI, m_pRenderer->GetBufferWidth(), m_pRenderer->GetBufferHeight(), Frame);
            if (res == S_OK) {
                DWORD bytesWritten;
                WriteFile(m_hVideoPipe, Frame, static_cast<DWORD>(m_pRenderer->GetBufferWidth() * m_pRenderer->GetBufferHeight() * 4), &bytesWritten, nullptr);
                delete[] Frame;
            }
            else if (res == E_NOTIMPL) {
                delete[] Frame;
            }
            else {
                delete[] Frame;
                return DirectXError;
            }
        }
        else {
            char* Frame = new char[m_pRenderer->GetBufferWidth() * m_pRenderer->GetBufferHeight() * 4];
            HRESULT res = m_pRenderer->Screenshot(Frame);
            if (res == S_OK) {
                DWORD bytesWritten;
                WriteFile(m_hVideoPipe, Frame, static_cast<DWORD>(m_pRenderer->GetBufferWidth() * m_pRenderer->GetBufferHeight() * 4), &bytesWritten, nullptr);
                delete[] Frame;
            }
            else if (res == E_NOTIMPL) {
                delete[] Frame;
            }
            else {
                delete[] Frame;
                return DirectXError;
            }
        }
    }
    if (FAILED(m_pRenderer->Present())) return DirectXError;

    return Success;
}

// These used to be created as local variables inside each Render* function, but too much copying of code :/
// Depends on m_llStartTime, m_llTimeSpan, m_eKeysShown, m_iStartNote, m_iEndNote
void MainScreen::RenderGlobals() {
    m_iScreenWidth = m_pRenderer->GetBufferWidth();
    m_iScreenHeight = m_pRenderer->GetBufferHeight();

    // Screen X info
    m_fNotesX = m_fOffsetX + m_fTempOffsetX;
    m_fNotesCX = m_pRenderer->GetBufferWidth() * abs(m_fZoomX) * abs(m_fTempZoomX);

    // Keys info
    m_iAllWhiteKeys = MIDI::WhiteCount(m_iStartNote, m_iEndNote + 1);
    float fBuffer = (MIDI::IsSharp(m_iStartNote) ? SharpRatio / 2.0f : 0.0f) +
        (MIDI::IsSharp(m_iEndNote) ? SharpRatio / 2.0f : 0.0f);
    m_fWhiteCX = m_fNotesCX / (m_iAllWhiteKeys + fBuffer);

    // Screen Y info
    m_fNotesY = m_fOffsetY + m_fTempOffsetY;
    if (!m_bShowKB)
        m_fNotesCY = static_cast<float>(m_pRenderer->GetBufferHeight());
    else
    {
        float fMaxKeyCY = m_pRenderer->GetBufferHeight() * KBPercent;
        float fIdealKeyCY = m_fWhiteCX / KeyRatio;
        // .95 for the top vs near. 2.0 for the spacer. .93 for the transition and the red. ESTIMATE.
        fIdealKeyCY = (fIdealKeyCY / 0.95f + 2.0f) / 0.93f;
        m_fNotesCY = floor(m_pRenderer->GetBufferHeight() - min(fIdealKeyCY, fMaxKeyCY) + 0.5f);
    }
    if (m_fZoomX * m_fTempZoomX < 0) {
        m_fNotesY += m_pRenderer->GetBufferHeight() - m_fNotesCY;
    }

    // Round down start time. This is only used for rendering purposes
    if (m_bTickMode) {
        m_llRndStartTime = m_iStartTick;
    }
    else {
        mms_t llMicroSecsPP = static_cast<mms_t>(m_llTimeSpan / m_fNotesCY + 0.5f);
        if (llMicroSecsPP != 0) {
            m_llRndStartTime = m_llStartTime - (m_llStartTime < 0 ? llMicroSecsPP : 0);
            m_llRndStartTime = (m_llRndStartTime / llMicroSecsPP) * llMicroSecsPP;
        }
    }

    if (m_bUpdateNotePos) GenNoteXTable();
}

void MainScreen::RenderLines() {
    // Vertical lines
    for (key_t i = m_iStartNote + 1; i <= m_iEndNote; i++)
        if (!MIDI::IsSharp(i - 1) && !MIDI::IsSharp(i))
        {
            key_t iWhiteKeys = MIDI::WhiteCount(m_iStartNote, i);
            float fStartX = MIDI::IsSharp(m_iStartNote) * SharpRatio / 2.0f;
            float x = m_fNotesX + m_fWhiteCX * (iWhiteKeys + fStartX);
            x = floor(x + 0.5f); // Needs to be rounded because of the gradient
            m_pRenderer->DrawRect(x - 1.0f, m_fNotesY, 3.0f, m_fNotesCY,
                m_csBackground.iDarkRGB, m_csBackground.iVeryDarkRGB, m_csBackground.iVeryDarkRGB, m_csBackground.iDarkRGB);
        }

    // Horizontal (Hard!)
    uint16_t iDivision = m_MIDI.GetInfo().iDivision;
    // fuck this lmao
    if (!(iDivision & 0x8000))
    {
        // Copy time state vars
        mtk_t iCurrTick = m_iStartTick - 1;
        mms_t llEndTime = (m_bTickMode ? m_iStartTick : m_llStartTime) + m_llTimeSpan;

        // Copy tempo state vars
        mtk_t iLastTempoTick = m_iLastTempoTick;
        bpm_t iMicroSecsPerBeat = m_iMicroSecsPerBeat;
        mms_t llLastTempoTime = m_llLastTempoTime;
        idx_t itNextTempo = m_itNextTempo;

        // Copy signature state vars
        mtk_t iLastSignatureTick = m_iLastSignatureTick;
        bpm_t iBeatsPerMeasure = m_iBeatsPerMeasure;
        bpm_t iBeatType = m_iBeatType;
        idx_t itNextSignature = m_itNextSignature;

        // Compute initial next beat tick and next beat time
        mms_t llNextBeatTime = 0;
        mtk_t iNextBeatTick = 0;
        do
        {
            iNextBeatTick = GetBeatTick(iCurrTick + 1, iBeatType, iLastSignatureTick);

            // Next beat crosses the next tempo event. handle the event and recalculate next beat time
            while (itNextTempo < static_cast<idx_t>(m_vTempo.size()) && iNextBeatTick > m_vMetaEvents[m_vTempo[itNextTempo]]->GetAbsTick())
            {
                MIDIMetaEvent* const pEvent = m_vMetaEvents[m_vTempo[itNextTempo]];
                MIDI::Parse24Bit(pEvent->GetData(), 3, reinterpret_cast<uint32_t*>(&iMicroSecsPerBeat));
                iMicroSecsPerBeat |= !iMicroSecsPerBeat;// Clamp to > 0
                iLastTempoTick = pEvent->GetAbsTick();
                llLastTempoTime = pEvent->GetAbsMicroSec();
                ++itNextTempo;
            }
            while (itNextSignature < static_cast<idx_t>(m_vSignature.size()) && iNextBeatTick > m_vMetaEvents[m_vSignature[itNextSignature]]->GetAbsTick())
            {
                MIDIMetaEvent* const pEvent = m_vMetaEvents[m_vSignature[itNextSignature]];
                iBeatsPerMeasure = pEvent->GetData()[0];
                iBeatType = 1 << pEvent->GetData()[1];
                iLastSignatureTick = pEvent->GetAbsTick();
                iNextBeatTick = GetBeatTick(iLastSignatureTick + 1, iBeatType, iLastSignatureTick);
                ++itNextSignature;
            }

            // Finally render the beat or measure
            bpm_t iNextBeat = GetBeat(iNextBeatTick, iBeatType, iLastSignatureTick);
            bool bIsMeasure = !((iNextBeat < 0 ? -iNextBeat : iNextBeat) % iBeatsPerMeasure);
            llNextBeatTime = GetTickTime(iNextBeatTick, iLastTempoTick, llLastTempoTime, iMicroSecsPerBeat);
            float y = m_fNotesY + m_fNotesCY * (1.0f - ((float)(m_bTickMode ? iNextBeatTick : llNextBeatTime) - m_llRndStartTime) / m_llTimeSpan);
            y = floor(y + 0.5f);
            if (bIsMeasure && y + 1.0f > m_fNotesY)
                m_pRenderer->DrawRect(m_fNotesX, y - 1.0f, m_fNotesCX, 3.0f,
                    m_csBackground.iDarkRGB, m_csBackground.iDarkRGB, m_csBackground.iVeryDarkRGB, m_csBackground.iVeryDarkRGB);

            iCurrTick = iNextBeatTick;
        } while ((m_bTickMode ? iNextBeatTick : llNextBeatTime) <= llEndTime);
        // hopefully no race condition?
    }
}

void MainScreen::RenderNotes() {
    // Even when there are no notes on screen we still gotta do this!
    InitKeyColor();
    if (m_pStateReversed && !IsLastFrameReversed) m_iStartPos--;
    if (!m_pStateReversed && IsLastFrameReversed) m_iStartPos++;
    if (m_pStateReversed) m_iEndPos++;

    // Do we have any notes to render?
    if (m_iStartPos >= static_cast<idx_t>(m_vEvents.size()) || m_iEndPos >= static_cast<idx_t>(m_vEvents.size())) goto ret;

    // Ensure that any rects rendered after this point render over the notes
    m_pRenderer->SplitRect();

    auto PressAndBlend = [&](const MIDIChannelEvent* pEvent) __attribute__((always_inline)) {
        const ChannelSettings& CS = m_vTrackSettings[pEvent->GetTrack() % MaxTrackColors].aChannels[pEvent->GetChannel()];
        if (!CS.bHidden) {
            if (m_bMapVel) {
                CS.iPrimaryRGB = CS.iPrimaryRGB & 0x00FFFFFF | ((pEvent->GetParam2() ^ 0x7F) << 24);
                CS.iDarkRGB = CS.iDarkRGB & 0x00FFFFFF | ((pEvent->GetParam2() ^ 0x7F) << 24);
                CS.iVeryDarkRGB = CS.iVeryDarkRGB & 0x00FFFFFF | ((pEvent->GetParam2() ^ 0x7F) << 24);
            }
            NoteColor NC = { CS.iPrimaryRGB, CS.iDarkRGB, CS.iVeryDarkRGB };
            BlendNoteColor(&m_pKeyColors[pEvent->GetParam1()], &NC);
            PushKey(pEvent->GetParam1()); // Mark key as pressed. 
        }
    };

    if (Config::GetConfig().GetVideoSettings().bOR) {
        for (idx_t i = (m_pStateReversed ? m_iStartPos : m_iEndPos); i >= (m_pStateReversed ? m_iEndPos: m_iStartPos) && i != IDX_MAX; i--) {
            MIDIChannelEvent* pEvent = m_vEvents[i];
            if (IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2()) && pEvent->HasSister() &&
                m_iStartNote <= pEvent->GetParam1() && pEvent->GetParam1() <= m_iEndNote) {
                RenderNote(pEvent);
            }
        }
        if (m_pStateReversed) {
            m_pStateReversed->ForEachReversed([&](idx_t idx) {
                MIDIChannelEvent* pEvent = m_vEvents[idx];
                if (m_iStartNote <= pEvent->GetParam1() && pEvent->GetParam1() <= m_iEndNote) {
                    RenderNote(pEvent);
                }
            });
        }
        m_pState->ForEachReversed([&](idx_t idx) {
            MIDIChannelEvent* pEvent = m_vEvents[idx];
            if (m_iStartNote <= pEvent->GetParam1() && pEvent->GetParam1() <= m_iEndNote) {
                if (!m_pStateReversed) RenderNote(pEvent);
                if (!IsPressed(pEvent->GetParam1())) PressAndBlend(pEvent);
            }
        });
    }
    else {
        m_pState->ForEach([&](idx_t idx) {
            MIDIChannelEvent* pEvent = m_vEvents[idx];
            if (m_iStartNote <= pEvent->GetParam1() && pEvent->GetParam1() <= m_iEndNote) {
                if (!m_pStateReversed) RenderNote(pEvent);
                PressAndBlend(pEvent);
            }
        });
        if (m_pStateReversed) {
            m_pStateReversed->ForEach([&](idx_t idx) {
                MIDIChannelEvent* pEvent = m_vEvents[idx];
                if (m_iStartNote <= pEvent->GetParam1() && pEvent->GetParam1() <= m_iEndNote) {
                    RenderNote(pEvent);
                }
            });
        }
        for (idx_t i = (m_pStateReversed ? m_iEndPos : m_iStartPos); i <= (m_pStateReversed ? m_iStartPos : m_iEndPos) && i != IDX_MAX; i++) {
            MIDIChannelEvent* pEvent = m_vEvents[i];
            if (IsOn(pEvent->GetChannelEventType(), pEvent->GetParam2()) && pEvent->HasSister() &&
                m_iStartNote <= pEvent->GetParam1() && pEvent->GetParam1() <= m_iEndNote) {
                RenderNote(pEvent);
            }
        }
    }
    ret:
    if (m_pStateReversed && !IsLastFrameReversed) m_iStartPos++;
    if (!m_pStateReversed && IsLastFrameReversed) m_iStartPos--;
    if (m_pStateReversed) m_iEndPos--;
}

void MainScreen::RenderNote(const MIDIChannelEvent * pNote) {
    const ChannelSettings& CS = m_vTrackSettings[pNote->GetTrack() % MaxTrackColors].aChannels[pNote->GetChannel()];
    if (!CS.bHidden) { // Don't even upload this thing to the GPU if it's not visible. 
        key_t iNote = pNote->GetParam1();
        chan_t iChannel = pNote->GetChannel();
        track_t iTrack = pNote->GetTrack();
        mms_t llNoteStart = pNote->GetAbsMicroSec();
        mms_t llNoteEnd = pNote->GetSister(m_vEvents)->GetAbsMicroSec();
        key_t iVel = m_bMapVel ? pNote->GetParam2() ^ 0x7F : 0x7F;
        if (m_bTickMode) {
            llNoteStart = pNote->GetAbsTick();
            llNoteEnd = pNote->GetSister(m_vEvents)->GetAbsTick();
        }
        float fPos = static_cast<float>(
            (m_dNSpeed < 0) != (m_fZoomX * m_fTempZoomX < 0)
            ? -(llNoteStart - m_llRndStartTime) - (llNoteEnd - llNoteStart) + (m_fZoomX * m_fTempZoomX < 0 ? m_llTimeSpan : 0)
            : llNoteStart - m_llRndStartTime + (m_fZoomX * m_fTempZoomX < 0 ? m_llTimeSpan : 0)
            );
        // Watch the magic happen! 
        float fLength = static_cast<float>(llNoteEnd - llNoteStart);
        iNote |= ((iVel & 0x01) << 7);
        iChannel |= ((iVel & 0x1E) << 3);
        *reinterpret_cast<unsigned int*>(&fLength) &= 0x7FFFFFFE;
        *reinterpret_cast<unsigned int*>(&fLength) |= (iVel & 0x20) << 26;
        *reinterpret_cast<unsigned int*>(&fLength) |= (iVel >> 6) & 0x01;
        // Push it to the GPU. 
        m_pRenderer->PushNoteData(
            NoteData{
                .key = iNote,
                .channel = iChannel,
                .track = iTrack,
                .pos = fPos,
                .length = fLength,
            }
        );
    }
}

void MainScreen::GenNoteXTable() {
    float NoteWidth = m_fNotesCX / static_cast<float>(m_iEndNote - m_iStartNote);
    for (chan_t ch = 0; ch < MaxChannelColors; ch++) {
        float ShiftAmount = m_pBendsRange[ch] == 0 ? 0.0f : static_cast<float>(m_pBendsValue[ch]) * (static_cast<float>(m_pBendsRange[ch]) / static_cast<float>(1<<13));
        if (m_bFlipKeyboard) ShiftAmount *= -1;
        m_pBends[ch] = NoteWidth * ShiftAmount;
    }
    bool Direction = !m_bFlipKeyboard;
    for (key_t i = m_iStartNote; i <= m_iEndNote; i++) {
        if (m_bSameWidth) {
            float fStartNote = m_iStartNote;
            float fEndNote = m_iEndNote;
            float KeyCount = i - (m_iStartNote - !Direction);
            if (MIDI::IsSharp(m_iStartNote - 1)) {
                fStartNote -= 0.5f;
                KeyCount += 0.5f;
            }
            if (MIDI::IsSharp(m_iEndNote + 1)) {
                fEndNote += 0.5f;
            }
            if (Direction) {
                notex_table[i] = m_fNotesX + (m_fNotesCX / ((fEndNote - fStartNote) + 1)) * KeyCount;
            }
            else {
                notex_table[i] = m_fNotesX + (m_fNotesCX - ((m_fNotesCX / ((fEndNote - fStartNote) + 1)) * KeyCount));
            }

        }
        else {
            key_t iWhiteKeys = MIDI::WhiteCount(m_iStartNote, i);
            float fStartX = (MIDI::IsSharp(m_iStartNote) - MIDI::IsSharp(i)) * SharpRatio / 2.0f;
            if (MIDI::IsSharp(i))
            {
                MIDI::Note eNote = MIDI::NoteVal(i);
                if (eNote == MIDI::CS || eNote == MIDI::FS) fStartX -= SharpRatio / 5.0f;
                else if (eNote == MIDI::AS || eNote == MIDI::DS) fStartX += SharpRatio / 5.0f;
            }
            if (Direction) {
                notex_table[i] = m_fNotesX + m_fWhiteCX * (iWhiteKeys + fStartX);
            }
            else {
                notex_table[i] = m_fNotesX + (m_fNotesCX - (m_fWhiteCX * (iWhiteKeys + fStartX)) - (MIDI::IsSharp(i) ? m_fWhiteCX * SharpRatio : m_fWhiteCX));
            }
        }
    }
}

float MainScreen::GetNoteX(key_t iNote) {
    return notex_table[iNote];
}

void MainScreen::RenderKeys() {
    // Screen info
    float fKeysY = m_fZoomX * m_fTempZoomX < 0 ? m_fNotesY - (m_pRenderer->GetBufferHeight() - m_fNotesCY) : m_fNotesY + m_fNotesCY;
    float fKeysCY = m_pRenderer->GetBufferHeight() - m_fNotesCY;

    float fTransitionPct = .02f;
    float fTransitionCY = max(3.0f, floor(fKeysCY * fTransitionPct + 0.5f));
    float fRedPct = .05f;
    float fRedCY = floor(fKeysCY * fRedPct + 0.5f);
    float fSpacerCY = 2.0f;
    float fTopCY = floor((fKeysCY - fSpacerCY - fRedCY - fTransitionCY) * 0.95f + 0.5f);
    float fNearCY = fKeysCY - fSpacerCY - fRedCY - fTransitionCY - fTopCY;

    // Draw the background
    m_pRenderer->DrawRect(m_fNotesX, fKeysY, m_fNotesCX, fKeysCY, m_csKBBackground.iPrimaryRGB);
    if (m_fZoomX * m_fTempZoomX < 0) {
        m_pRenderer->DrawRect(m_fNotesX, fKeysY + fKeysCY - fTransitionCY, m_fNotesCX, fTransitionCY,
            m_csKBBackground.iVeryDarkRGB, m_csKBBackground.iVeryDarkRGB, m_csBackground.iPrimaryRGB, m_csBackground.iPrimaryRGB);
        m_pRenderer->DrawRect(m_fNotesX, fKeysY + fKeysCY - fTransitionCY - fRedCY, m_fNotesCX, fRedCY,
            m_csKBRed.iPrimaryRGB, m_csKBRed.iPrimaryRGB, m_csKBRed.iDarkRGB, m_csKBRed.iDarkRGB);
        m_pRenderer->DrawRect(m_fNotesX, fKeysY + fKeysCY - fTransitionCY - fRedCY - fSpacerCY, m_fNotesCX, fSpacerCY,
            m_csKBBackground.iDarkRGB, m_csKBBackground.iDarkRGB, m_csKBBackground.iDarkRGB, m_csKBBackground.iDarkRGB);
    }
    else {
        m_pRenderer->DrawRect(m_fNotesX, fKeysY, m_fNotesCX, fTransitionCY,
            m_csBackground.iPrimaryRGB, m_csBackground.iPrimaryRGB, m_csKBBackground.iVeryDarkRGB, m_csKBBackground.iVeryDarkRGB);
        m_pRenderer->DrawRect(m_fNotesX, fKeysY + fTransitionCY, m_fNotesCX, fRedCY,
            m_csKBRed.iDarkRGB, m_csKBRed.iDarkRGB, m_csKBRed.iPrimaryRGB, m_csKBRed.iPrimaryRGB);
        m_pRenderer->DrawRect(m_fNotesX, fKeysY + fTransitionCY + fRedCY, m_fNotesCX, fSpacerCY,
            m_csKBBackground.iDarkRGB, m_csKBBackground.iDarkRGB, m_csKBBackground.iDarkRGB, m_csKBBackground.iDarkRGB);
    }

    // Keys info
    float fKeyGap = max(1.0f, floor(m_fWhiteCX * 0.05f + 0.5f));
    float fKeyGap1 = fKeyGap - floor(fKeyGap / 2.0f + 0.5f);
    float fSharpCY = fTopCY * 0.67f;
#define FLIP_FORMULA fKeysY + (fKeysCY - fTransitionCY - fRedCY - fSpacerCY) / 2, m_fZoomX * m_fTempZoomX < 0

    // Draw the white keys
    float fCurX = m_fNotesX + (MIDI::IsSharp(m_bFlipKeyboard ? m_iEndNote : m_iStartNote) ? m_fWhiteCX * (SharpRatio / 2.0f - 1.0f) : 0.0f);
    float fCurY = m_fZoomX * m_fTempZoomX < 0 ? fKeysY : fKeysY + fTransitionCY + fRedCY + fSpacerCY;
    for (key_t i = (m_bFlipKeyboard ? m_iEndNote : m_iStartNote); m_bFlipKeyboard ? (i >= m_iStartNote && !(i & 0x80)) : (i <= m_iEndNote); i += (m_bFlipKeyboard ? -1 : 1))
        if (!MIDI::IsSharp(i))
        {
            NoteColor KeyColor = m_pKeyColors[i];
            if (!IsPressed(i))
            {
                m_pRenderer->DrawRect(fCurX + fKeyGap1, fCurY, m_fWhiteCX - fKeyGap, fTopCY + fNearCY,
                    m_csKBWhite.iDarkRGB, m_csKBWhite.iDarkRGB, m_csKBWhite.iPrimaryRGB, m_csKBWhite.iPrimaryRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawRect(fCurX + fKeyGap1, fCurY + fTopCY, m_fWhiteCX - fKeyGap, fNearCY,
                    m_csKBWhite.iDarkRGB, m_csKBWhite.iDarkRGB, m_csKBWhite.iVeryDarkRGB, m_csKBWhite.iVeryDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawRect(fCurX + fKeyGap1, fCurY + fTopCY, m_fWhiteCX - fKeyGap, 2.0f,
                    m_csKBBackground.iDarkRGB, m_csKBBackground.iDarkRGB, m_csKBWhite.iVeryDarkRGB, m_csKBWhite.iVeryDarkRGB,
                    FLIP_FORMULA);
            }
            else {
                m_pRenderer->DrawRect(fCurX + fKeyGap1, fCurY, m_fWhiteCX - fKeyGap, fTopCY + fNearCY - 2.0f,
                    KeyColor.iDarkRGB, KeyColor.iDarkRGB, KeyColor.iPrimaryRGB, KeyColor.iPrimaryRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawRect(fCurX + fKeyGap1, fCurY + fTopCY + fNearCY - 2.0f, m_fWhiteCX - fKeyGap, 2.0f, KeyColor.iDarkRGB,
                    FLIP_FORMULA);
            }
            m_pRenderer->DrawRect(floor(fCurX + fKeyGap1 + m_fWhiteCX - fKeyGap + 0.5f), fCurY, fKeyGap, fTopCY + fNearCY,
                m_csKBBackground.iVeryDarkRGB, m_csKBBackground.iPrimaryRGB, m_csKBBackground.iPrimaryRGB, m_csKBBackground.iVeryDarkRGB,
                FLIP_FORMULA);

            fCurX += m_fWhiteCX;
        }

    // Draw the sharps
    float fSharpTop = SharpRatio * 0.7f;
    fCurX = m_fNotesX + (MIDI::IsSharp(m_bFlipKeyboard ? m_iEndNote : m_iStartNote) ? m_fWhiteCX * SharpRatio / 2.0f : 0.0f);
    fCurY = m_fZoomX * m_fTempZoomX < 0 ? fKeysY : fKeysY + fTransitionCY + fRedCY + fSpacerCY;
    for (key_t i = (m_bFlipKeyboard ? m_iEndNote : m_iStartNote); m_bFlipKeyboard ? (i >= m_iStartNote && !(i & 0x80)) : (i <= m_iEndNote); i += (m_bFlipKeyboard ? -1 : 1))
        if (!MIDI::IsSharp(i)) { fCurX += m_fWhiteCX; }
        else
        {
            float fNudgeX = 0.0;
            MIDI::Note eNote = MIDI::NoteVal(i);
            if (eNote == MIDI::CS || eNote == MIDI::FS) fNudgeX = -SharpRatio / 5.0f;
            else if (eNote == MIDI::AS || eNote == MIDI::DS) fNudgeX = SharpRatio / 5.0f;

            const float cx = m_fWhiteCX * SharpRatio;
            const float x = fCurX - m_fWhiteCX * (SharpRatio / 2.0f - (m_bFlipKeyboard ? -fNudgeX : fNudgeX));
            const float fSharpTopX1 = x + m_fWhiteCX * (SharpRatio - fSharpTop) / 2.0f;
            const float fSharpTopX2 = fSharpTopX1 + m_fWhiteCX * fSharpTop;

            NoteColor KeyColor = m_pKeyColors[i];
            if (!IsPressed(i)) {
                m_pRenderer->DrawSkew(fSharpTopX1, fCurY + fSharpCY - fNearCY,
                    fSharpTopX2, fCurY + fSharpCY - fNearCY,
                    x + cx, fCurY + fSharpCY, x, fCurY + fSharpCY,
                    m_csKBSharp.iPrimaryRGB, m_csKBSharp.iPrimaryRGB, m_csKBSharp.iVeryDarkRGB, m_csKBSharp.iVeryDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawSkew(fSharpTopX1, fCurY - fNearCY,
                    fSharpTopX1, fCurY + fSharpCY - fNearCY,
                    x, fCurY + fSharpCY, x, fCurY,
                    m_csKBSharp.iPrimaryRGB, m_csKBSharp.iPrimaryRGB, m_csKBSharp.iVeryDarkRGB, m_csKBSharp.iVeryDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawSkew(fSharpTopX2, fCurY + fSharpCY - fNearCY,
                    fSharpTopX2, fCurY - fNearCY,
                    x + cx, fCurY, x + cx, fCurY + fSharpCY,
                    m_csKBSharp.iPrimaryRGB, m_csKBSharp.iPrimaryRGB, m_csKBSharp.iVeryDarkRGB, m_csKBSharp.iVeryDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawRect(fSharpTopX1, fCurY - fNearCY, fSharpTopX2 - fSharpTopX1, fSharpCY, m_csKBSharp.iVeryDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawSkew(fSharpTopX1, fCurY - fNearCY,
                    fSharpTopX2, fCurY - fNearCY,
                    fSharpTopX2, fCurY - fNearCY + fSharpCY * 0.45f,
                    fSharpTopX1, fCurY - fNearCY + fSharpCY * 0.35f,
                    m_csKBSharp.iDarkRGB, m_csKBSharp.iDarkRGB, m_csKBSharp.iPrimaryRGB, m_csKBSharp.iPrimaryRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawSkew(fSharpTopX1, fCurY - fNearCY + fSharpCY * 0.35f,
                    fSharpTopX2, fCurY - fNearCY + fSharpCY * 0.45f,
                    fSharpTopX2, fCurY - fNearCY + fSharpCY * 0.65f,
                    fSharpTopX1, fCurY - fNearCY + fSharpCY * 0.55f,
                    m_csKBSharp.iPrimaryRGB, m_csKBSharp.iPrimaryRGB, m_csKBSharp.iVeryDarkRGB, m_csKBSharp.iVeryDarkRGB,
                    FLIP_FORMULA);
            }
            else {
                const float fNewNear = fNearCY * 0.25f;

                m_pRenderer->DrawSkew(fSharpTopX1, fCurY + fSharpCY - fNewNear,
                    fSharpTopX2, fCurY + fSharpCY - fNewNear,
                    x + cx, fCurY + fSharpCY, x, fCurY + fSharpCY,
                    KeyColor.iPrimaryRGB, KeyColor.iPrimaryRGB, KeyColor.iDarkRGB, KeyColor.iDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawSkew(fSharpTopX1, fCurY - fNewNear,
                    fSharpTopX1, fCurY + fSharpCY - fNewNear,
                    x, fCurY + fSharpCY, x, fCurY,
                    KeyColor.iPrimaryRGB, KeyColor.iPrimaryRGB, KeyColor.iDarkRGB, KeyColor.iDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawSkew(fSharpTopX2, fCurY + fSharpCY - fNewNear,
                    fSharpTopX2, fCurY - fNewNear,
                    x + cx, fCurY, x + cx, fCurY + fSharpCY,
                    KeyColor.iPrimaryRGB, KeyColor.iPrimaryRGB, KeyColor.iDarkRGB, KeyColor.iDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawRect(fSharpTopX1, fCurY - fNewNear, fSharpTopX2 - fSharpTopX1, fSharpCY, KeyColor.iDarkRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawSkew(fSharpTopX1, fCurY - fNewNear,
                    fSharpTopX2, fCurY - fNewNear,
                    fSharpTopX2, fCurY - fNewNear + fSharpCY * 0.35f,
                    fSharpTopX1, fCurY - fNewNear + fSharpCY * 0.25f,
                    KeyColor.iPrimaryRGB, KeyColor.iPrimaryRGB, KeyColor.iPrimaryRGB, KeyColor.iPrimaryRGB,
                    FLIP_FORMULA);
                m_pRenderer->DrawSkew(fSharpTopX1, fCurY - fNewNear + fSharpCY * 0.25f,
                    fSharpTopX2, fCurY - fNewNear + fSharpCY * 0.35f,
                    fSharpTopX2, fCurY - fNewNear + fSharpCY * 0.75f,
                    fSharpTopX1, fCurY - fNewNear + fSharpCY * 0.65f,
                    KeyColor.iPrimaryRGB, KeyColor.iPrimaryRGB, KeyColor.iDarkRGB, KeyColor.iDarkRGB,
                    FLIP_FORMULA);
            }
        }
}

#ifndef StatisticsWidth
#define StatisticsWidth 260
#endif

void MainScreen::RenderText() {
    static Config& config = Config::GetConfig();
    static const VideoSettings& cVideo = config.GetVideoSettings();
    static const ControlSettings& cControl = config.GetControlSettings();

    unsigned char Lines = 10; //Basic info
    if (cVideo.bDebug) {
        Lines += 10; //Debug info
    }
    if (cControl.bPhigros) {
        Lines += 4; //Score and level
    }
    if (cControl.bDumpFrames) {
        if (cVideo.bDebug) {
            Lines += 1; //Playback speed
        }
    }
    else {
        if (cVideo.bDebug) {
            Lines += 1; //Playback speed
        }
        else if (m_Timer.m_bManualTimer) {
            Lines += 1; //Playback speed
        }
    }
    if (cControl.bDumpFrames) {
        Lines -= 1; //Don't show FPS when exporting videos
    }
    if (cVideo.bDisableStats) {
        Lines = 2; //Still gotta keep the version number
    }

    // Screen info
    RECT rcStatus = { m_pRenderer->GetBufferWidth() - StatisticsWidth, 0, m_pRenderer->GetBufferWidth(), 16 * Lines + 8 };
    RECT rcMsg = { max(0,min(m_pRenderer->GetBufferWidth(),static_cast<LONG>(m_fNotesX))), max(0,min(m_pRenderer->GetBufferHeight(),static_cast<LONG>(m_fNotesY))), max(0,min(m_pRenderer->GetBufferWidth(),static_cast<LONG>(m_fNotesCX + m_fNotesX))), max(0,min(m_pRenderer->GetBufferHeight(),static_cast<LONG>(m_fNotesCY + m_fNotesY))) };
    RECT rcScr = { 0, 0, m_pRenderer->GetBufferWidth(), m_pRenderer->GetBufferHeight() };

    // Draw the text
#ifdef USE_RTL_LAYOUT
    rcStatus.left = m_pRenderer->GetBufferWidth() - rcStatus.left;
    rcStatus.right = m_pRenderer->GetBufferWidth() - rcStatus.right;
    rcStatus.left ^= rcStatus.right;
    rcStatus.right ^= rcStatus.left;
    rcStatus.left ^= rcStatus.right;
#endif
    RenderStatus(&rcStatus);
    if (!m_sMarker.empty() && cVideo.bShowMarkers) {
        RenderMarker(m_sMarker.c_str());
    }
    if (m_bZoomMove) {
        RenderMessage(&rcMsg, &rcScr, ZoomMoveMsg,
#ifdef USE_RTL_LAYOUT
            'R'
#else
            'L'
#endif
        );
    }
    if (CheatEngineCaption[0] != 'C' && CheatEngineCaption[0] != 'L' && CheatEngineCaption[0] != 'R') {
        CheatEngineCaption[0] = 'C';
    }
    if (strnlen(CheatEngineCaption, sizeof(CheatEngineCaption) / sizeof(CheatEngineCaption[0])) > 1) {
        if (strnlen(CheatEngineCaption, sizeof(CheatEngineCaption) / sizeof(CheatEngineCaption[0])) < sizeof(CheatEngineCaption) / sizeof(CheatEngineCaption[0])) {
            RenderMessage(&rcMsg, &rcScr, Util::Utf8ToWstring(Ptr_to_CaptionContent), CheatEngineCaption[0]);
        }
        else {
            RenderMessage(&rcMsg, &rcScr, LengthExceededPartA + to_wstring(sizeof(CheatEngineCaption) / sizeof(CheatEngineCaption[0]) - 2) + LengthExceededPartB,
#ifdef USE_RTL_LAYOUT
                'R'
#else
                'L'
#endif
            );
        }
    }
}

void MainScreen::RenderStatusLine(unsigned char line, const wchar_t* left, const wchar_t* format, ...) {
    wchar_t buf[LONG_MAX_PATH] = {};
    va_list varargs;
    va_start(varargs, format);
    vswprintf_s(buf, LONG_MAX_PATH, format, varargs);
    va_end(varargs);

    win32_t TextY = 2 + line * 16;
    win32_t LeftTextX = m_pRenderer->GetBufferWidth() - (StatisticsWidth - 6);
    win32_t RightTextX = m_pRenderer->GetBufferWidth() - 6;
    m_pRenderer->AddText(left, 1 << 4, LeftTextX + 2, TextY, 0x404040, ALIGN_AUTOSWAP | ALIGN_LEFT | ALIGN_TOP RTL_ALIGN);
    m_pRenderer->AddText(left, 1 << 4, LeftTextX, TextY - 2, 0xFFFFFF, ALIGN_AUTOSWAP | ALIGN_LEFT | ALIGN_TOP RTL_ALIGN);
    m_pRenderer->AddText(buf, 1 << 4, RightTextX + 2, TextY, 0x404040, ALIGN_AUTOSWAP | ALIGN_RIGHT | ALIGN_TOP RTL_ALIGN);
    m_pRenderer->AddText(buf, 1 << 4, RightTextX, TextY - 2, 0xFFFFFF, ALIGN_AUTOSWAP | ALIGN_RIGHT | ALIGN_TOP RTL_ALIGN);
}

void MainScreen::RenderStatus(LPRECT prcStatus) {
    Config& config = Config::GetConfig();
    const VisualSettings& cVisual = config.GetVisualSettings();
    const ViewSettings& cView = config.GetViewSettings();
    const VideoSettings& cVideo = config.GetVideoSettings();
    const ControlSettings& cControl = config.GetControlSettings();
    const PlaybackSettings& cPlayback = config.GetPlaybackSettings();

    mms_t min = abs(m_llStartTime) / 60000000;
    mms_t sec = (abs(m_llStartTime) % 60000000) / 1000000;
    mms_t cs = (abs(m_llStartTime) % 1000000) / 100000;
    mms_t tmin = abs(m_llMaxTime) / 60000000;
    mms_t tsec = (abs(m_llMaxTime) % 60000000) / 1000000;
    mms_t tcs = (abs(m_llMaxTime) % 1000000) / 100000;
    double tempo = 60000000.0 / m_iMicroSecsPerBeat;
    uint8_t cur_line = 0;
    m_pRenderer->AddGDIRect(prcStatus->left, prcStatus->top, prcStatus->right - prcStatus->left, prcStatus->bottom - prcStatus->top, 0x80000000);

    wstring TotalTimeFormatted = to_wstring(abs(m_llMaxTime));
    uint8_t Splits = 0;
    for (signed short i = TotalTimeFormatted.length() - 3; Splits < 2 && i > 0; i -= 3, Splits++)
        TotalTimeFormatted.insert(i, L" ");
    if (m_llMaxTime < 0)
        TotalTimeFormatted.insert(0, L"-");
    
    wstring BeginTimeFormatted = to_wstring(abs(m_llMinTime));
    Splits = 0;
    for (signed short i = BeginTimeFormatted.length() - 3; Splits < 2 && i > 0; i -= 3, Splits++)
        BeginTimeFormatted.insert(i, L" ");
    if (m_llMinTime < 0)
        BeginTimeFormatted.insert(0, L"-");

    wstring llStartTimeFormatted = to_wstring(abs(m_llStartTime));
    Splits = 0;
    for (signed short i = llStartTimeFormatted.length() - 3; Splits < 2 && i > 0; i -= 3, Splits++)
        llStartTimeFormatted.insert(i, L" ");
    if (m_llStartTime < 0)
        llStartTimeFormatted.insert(0, L"-");

    idx_t iPos = m_iStartPos + (IsLastFrameReversed ? 1 : 0);
    m_iPolyphony = iPos < m_vEvents.size() ? m_vEvents[iPos]->GetSimultaneous() : 0;
    wstring polyFormatted = to_wstring(m_iPolyphony);
    for (signed short i = polyFormatted.length() - DigitSeparate; i > 0; i -= DigitSeparate)
        polyFormatted.insert(i, L",");

    // Passed note count = current position in event stream minus all encountered non-note events plus all currently held notes divide by two.
    // We must plus all currently held notes before dividing by two because the "off" part is not included between the start of the event stream and the current position in event stream!
    m_iPassed = (iPos - m_itReplayPosition + m_iPolyphony) / 2;
    wstring passedFormatted = to_wstring(m_iPassed);
    for (signed short i = passedFormatted.length() - DigitSeparate; i > 0; i -= DigitSeparate)
        passedFormatted.insert(i, L",");

    const idx_t iPolyphonySub1Sec = m_iStartPosSub1Sec < m_vEvents.size() ? m_vEvents[m_iStartPosSub1Sec]->GetSimultaneous() : 0;
    const idx_t iPassedSub1Sec = (m_iStartPosSub1Sec - m_itReplayPositionSub1Sec + iPolyphonySub1Sec) / 2;
    m_iNPS = IsLastFrameReversed ? iPassedSub1Sec - m_iPassed : m_iPassed - iPassedSub1Sec;
    wstring npsFormatted = to_wstring(m_iNPS);
    for (signed short i = npsFormatted.length() - DigitSeparate; i > 0; i -= DigitSeparate)
        npsFormatted.insert(i, L",");

    RenderStatusLine(cur_line++, StatisticsText1, L"%s", L"v" VersionString);
    RenderStatusLine(cur_line++, StatisticsText2, L"");
    if (Config::GetConfig().GetVideoSettings().bDisableStats) goto NoStats;
    RenderStatusLine(cur_line++, L"", L"");
    RenderStatusLine(cur_line++, StatisticsText3, L"%s%lld:%02lld.%lld / %s%lld:%02lld.%lld",
        m_llStartTime < 0 ? L"-" : L"",
        min, sec, cs,
        m_llMaxTime < 0 ? L"-" : L"",
        tmin, tsec, tcs);
    RenderStatusLine(cur_line++, StatisticsText4, L"%lld/%hu", m_iStartTick, m_MIDI.GetInfo().iDivision);
    if (cVideo.bDebug) {
        RenderStatusLine(cur_line++, StatisticsText5, L"%lld", m_llStartTime);
    }
    if (!cControl.bDumpFrames) {
        RenderStatusLine(cur_line++, StatisticsText6, L"%.2lf", m_dFPS);
    }
    if (m_MIDI.GetInfo().iDivision & 0x8000) {
        unsigned char iFramesPerSec = static_cast<unsigned char>(-static_cast<signed char>(m_MIDI.GetInfo().iDivision >> 8));
        unsigned char iTicksPerFrame = m_MIDI.GetInfo().iDivision & 0xFF;
        iFramesPerSec |= !iFramesPerSec; // Clamp to > 0
        iTicksPerFrame |= !iTicksPerFrame; // Clamp to > 0
        RenderStatusLine(cur_line++, StatisticsText7, L"%hhu TPF @%hhu FPS", iTicksPerFrame, iFramesPerSec);
    }
    else {
        RenderStatusLine(cur_line++, StatisticsText7, L"%.3lf BPM", tempo);
    }
    if (cControl.bPhigros) {
        RenderStatusLine(cur_line++, StatisticsText8, L"%s", passedFormatted.c_str());
        RenderStatusLine(cur_line++, StatisticsText9, L"%s", npsFormatted.c_str());
        RenderStatusLine(cur_line++, StatisticsText10, L"%s", polyFormatted.c_str());
    }
    else {
        RenderStatusLine(cur_line++, StatisticsText11, L"%s", passedFormatted.c_str());
        RenderStatusLine(cur_line++, StatisticsText12, L"%s", npsFormatted.c_str());
        RenderStatusLine(cur_line++, StatisticsText13, L"%s", polyFormatted.c_str());
    }
    if (cVideo.bDebug) {
        RenderStatusLine(cur_line++, StatisticsText14, L"%zu", m_pRenderer->GetRenderedNotesCount());
        if (m_bMute) {
            RenderStatusLine(cur_line++, StatisticsText15, L"%s", StatisticsText16);
        }
        else {
            RenderStatusLine(cur_line++, StatisticsText15, L"%.0lf%%", cPlayback.GetVolume() * 100);
        }
    }
    if (cControl.bDumpFrames) {
        if (cVideo.bDebug) {
            RenderStatusLine(cur_line++, StatisticsText17, L"%.0lf%%", cPlayback.GetSpeed() * 100);
        }
    }
    else {
        if (cVideo.bDebug) {
            if (m_Timer.m_bManualTimer) {
                RenderStatusLine(cur_line++, StatisticsText17, L"%.0lf%%", cPlayback.GetSpeed() * (m_dFPS / m_Timer.m_dFramerate) * 100);
            }
            else {
                RenderStatusLine(cur_line++, StatisticsText17, L"%.0lf%%", cPlayback.GetSpeed() * 100);
            }
        }
        else {
            if (m_Timer.m_bManualTimer) {
                RenderStatusLine(cur_line++, StatisticsText17, L"%.0lf%%", (m_dFPS / m_Timer.m_dFramerate) * 100);
            }
        }
    }
    if (cVideo.bDebug) {
        RenderStatusLine(cur_line++, StatisticsText18, L"%lg", cPlayback.GetNSpeed());
        RenderStatusLine(cur_line++, StatisticsText19, L"%g", cView.GetOffsetX() + m_fTempOffsetX);
        RenderStatusLine(cur_line++, StatisticsText20, L"%g", cView.GetOffsetY() + m_fTempOffsetY);
        RenderStatusLine(cur_line++, StatisticsText21, L"%g", cView.GetZoomX() * m_fTempZoomX);
        RenderStatusLine(cur_line++, StatisticsText22, L"%d*%d", m_iScreenWidth, m_iScreenHeight);
        RenderStatusLine(cur_line++, StatisticsText23, L"%hhu~%hhu", m_bFlipKeyboard ? m_iEndNote : m_iStartNote, m_bFlipKeyboard ? m_iStartNote : m_iEndNote);
        RenderStatusLine(cur_line++, StatisticsText24, L"%hhu", cControl.iVelocityThreshold);
    }
    if (cControl.bPhigros) {
        RenderStatusLine(cur_line++, StatisticsText25, L"%07.0f", (m_iPassed == m_MIDI.GetInfo().iNoteCount ? 1000000 : floor(static_cast<float>(m_iPassed) / static_cast<float>(m_MIDI.GetInfo().iNoteCount) * 1000000)));
        if (strnlen(Difficulty, sizeof(Difficulty) / sizeof(Difficulty[0])) >= sizeof(Difficulty) / sizeof(Difficulty[0])) {
                 if (m_MIDI.GetInfo().iNoteCount < 100000) { strcpy(Difficulty, "EZ Lv.1"); }
            else if (m_MIDI.GetInfo().iNoteCount < 200000) { strcpy(Difficulty, "EZ Lv.2"); }
            else if (m_MIDI.GetInfo().iNoteCount < 400000) { strcpy(Difficulty, "EZ Lv.3"); }
            else if (m_MIDI.GetInfo().iNoteCount < 600000) { strcpy(Difficulty, "EZ Lv.4"); }
            else if (m_MIDI.GetInfo().iNoteCount < 800000) { strcpy(Difficulty, "EZ Lv.5"); }
            else if (m_MIDI.GetInfo().iNoteCount < 1000000) { strcpy(Difficulty, "HD Lv.6"); }
            else if (m_MIDI.GetInfo().iNoteCount < 2000000) { strcpy(Difficulty, "HD Lv.7"); }
            else if (m_MIDI.GetInfo().iNoteCount < 4000000) { strcpy(Difficulty, "HD Lv.8"); }
            else if (m_MIDI.GetInfo().iNoteCount < 6000000) { strcpy(Difficulty, "HD Lv.9"); }
            else if (m_MIDI.GetInfo().iNoteCount < 8000000) { strcpy(Difficulty, "HD Lv.10"); }
            else if (m_MIDI.GetInfo().iNoteCount < 10000000) { strcpy(Difficulty, "IN Lv.11"); }
            else if (m_MIDI.GetInfo().iNoteCount < 20000000) { strcpy(Difficulty, "IN Lv.12"); }
            else if (m_MIDI.GetInfo().iNoteCount < 40000000) { strcpy(Difficulty, "IN Lv.13"); }
            else if (m_MIDI.GetInfo().iNoteCount < 60000000) { strcpy(Difficulty, "IN Lv.14"); }
            else if (m_MIDI.GetInfo().iNoteCount < 80000000) { strcpy(Difficulty, "IN Lv.15"); }
            else if (m_MIDI.GetInfo().iNoteCount < 100000000) { strcpy(Difficulty, "AT Lv.16"); }
            else if (m_MIDI.GetInfo().iNoteCount < 200000000) { strcpy(Difficulty, "AT Lv.17"); }
            else if (m_MIDI.GetInfo().iNoteCount < 400000000) { strcpy(Difficulty, "AT Lv.18"); }
            else { strcpy(Difficulty, "SP Lv.?"); }
        }
        RenderStatusLine(cur_line++, StatisticsText26, L"%s", Util::Utf8ToWstring(Difficulty).c_str());
        RenderStatusLine(cur_line++, StatisticsText27, L"%s", StatisticsText28 L" ");
        if (m_iPassed == m_MIDI.GetInfo().iNoteCount) {
            RenderStatusLine(cur_line++, StatisticsText29, L"");
        }
        else if (m_iPassed < m_MIDI.GetInfo().iNoteCount) {
            if (!cPlayback.GetPaused()) {
                RenderStatusLine(cur_line++, StatisticsText30, L"");
            }
            else {
                RenderStatusLine(cur_line++, StatisticsText31, L"");
            }
        }
        else {
            RenderStatusLine(cur_line++, StatisticsText32, L"");
        }
    }
    NoStats:

    HWND CMD = GetConsoleWindow();
    if (IsWindowVisible(CMD) && !IsIconic(CMD) && (FrameCount & 0x0F) == 0) {
        HANDLE hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
        COORD pos;
        CONSOLE_SCREEN_BUFFER_INFO csbi;
        uint8_t line;
        GetConsoleScreenBufferInfo(hConsole, &csbi);
        line = 0;
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"  "; for (uint8_t i = 0; i < (csbi.dwSize.X - (1 << 4)) / 2; i++) wcout << L"="; wcout << L" Debug Info "; for (uint8_t i = 0; i < (csbi.dwSize.X - (1 << 4)) / 2; i++) wcout << L"="; wcout << L"  ";
        pos.X = csbi.dwSize.X - 1;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"\n";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    SongLength: " + TotalTimeFormatted + L" (" + CEPtr() + IntSizeToCE(sizeof(m_llMaxTime)) + L" +" + GetAddress(Ptr_to_m_llMaxTime) + L") [Read Only]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    InitialSilence: " + BeginTimeFormatted + L" (" + CEPtr() + IntSizeToCE(sizeof(m_llMinTime)) + L" +" + GetAddress(Ptr_to_m_llMinTime) + L") [Read Only]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Microseconds: " + llStartTimeFormatted + L" (" + CEPtr() + IntSizeToCE(sizeof(m_llStartTime)) + L" +" + GetAddress(Ptr_to_m_llStartTime) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Ticks: " + to_wstring(m_iStartTick) + L" (" + CEPtr() + IntSizeToCE(sizeof(m_iStartTick)) + L" +" + GetAddress(Ptr_to_m_iStartTick) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Resolution: " + to_wstring(m_MIDI.GetInfo().iDivision) + L" (" + CEPtr() + IntSizeToCE(sizeof(m_MIDI.GetInfo().iDivision)) + L" +" + GetAddress(Ptr_to_m_MIDI_iResolution) + L") [Read Only]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    NoteCount: " + to_wstring(m_MIDI.GetInfo().iNoteCount) + L" (" + CEPtr() + IntSizeToCE(sizeof(m_MIDI.GetInfo().iNoteCount)) + L" +" + GetAddress(Ptr_to_m_MIDI_iTotalNC) + L") [Read Only]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    NotesPerSecond: " + to_wstring(m_iNPS) + L" (" + CEPtr() + IntSizeToCE(sizeof(m_iNPS)) + L" +" + GetAddress(Ptr_to_m_iNPS) + L") [Read Only]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Polyphony: " + to_wstring(m_iPolyphony) + L" (" + CEPtr() + IntSizeToCE(sizeof(m_iPolyphony)) + L" +" + GetAddress(Ptr_to_m_iPolyphony) + L") [Read Only]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Passed: " + to_wstring(m_iPassed) + L" (" + CEPtr() + IntSizeToCE(sizeof(m_iPassed)) + L" +" + GetAddress(Ptr_to_m_iPassed) + L") [Read Only]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Volume: " + to_wstring(cPlayback.GetVolume()) + L" (" + FloatSizeToCE(cPlayback.GetVolumeSize()) + L" +" + cPlayback.GetVolumeAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Mute: " + to_wstring(cPlayback.GetMute()) + L" (" + IntSizeToCE(cPlayback.GetMuteSize()) + L" +" + cPlayback.GetMuteAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    PlaybackSpeed: " + to_wstring(cPlayback.GetSpeed()) + L" (" + FloatSizeToCE(cPlayback.GetSpeedSize()) + L" +" + cPlayback.GetSpeedAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    NoteSpeed: " + to_wstring(cPlayback.GetNSpeed()) + L" (" + FloatSizeToCE(cPlayback.GetNSpeedSize()) + L" +" + cPlayback.GetNSpeedAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    OffsetX: " + to_wstring(cView.GetOffsetX()) + L" (" + FloatSizeToCE(cView.GetOffsetXSize()) + L" +" + cView.GetOffsetXAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    OffsetY: " + to_wstring(cView.GetOffsetY()) + L" (" + FloatSizeToCE(cView.GetOffsetYSize()) + L" +" + cView.GetOffsetYAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Zoom: " + to_wstring(cView.GetZoomX()) + L" (" + FloatSizeToCE(cView.GetZoomXSize()) + L" +" + cView.GetZoomXAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    SameWidthNotes: " + to_wstring(cVideo.bSameWidth) + L" (" + IntSizeToCE(sizeof(cVideo.bSameWidth)) + L" +" + GetAddress(cVideo.bSameWidth) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    NoteVelocityMapping: " + to_wstring(cVideo.bMapVel) + L" (" + IntSizeToCE(sizeof(cVideo.bMapVel)) + L" +" + GetAddress(cVideo.bMapVel) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    KeyRange: " + to_wstring(cVisual.iFirstKey) + L"~" + to_wstring(cVisual.iLastKey) + L" (" + IntSizeToCE(sizeof(cVisual.iFirstKey)) + L" +" + GetAddress(cVisual.iFirstKey) + L" ~ " + IntSizeToCE(sizeof(cVisual.iLastKey)) + L" +" + GetAddress(cVisual.iLastKey) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    KeyMode: " + to_wstring(cVisual.eKeysShown) + L" (" + IntSizeToCE(sizeof(cVisual.eKeysShown)) + L" +" + GetAddress(cVisual.eKeysShown) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    WindowSize: " + to_wstring(m_iScreenWidth) + L"*" + to_wstring(m_iScreenHeight) + L" (" + CEPtr() + IntSizeToCE(sizeof(m_iScreenWidth)) + L" +" + GetAddress(Ptr_to_m_iWidth) + L" * " + CEPtr() + IntSizeToCE(sizeof(m_iScreenHeight)) + L" +" + GetAddress(Ptr_to_m_iHeight) + L") [Read Only]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Paused: " + to_wstring(cPlayback.GetPaused()) + L" (" + IntSizeToCE(cPlayback.GetPausedSize()) + L" +" + cPlayback.GetPausedAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Keyboard: " + to_wstring(cView.GetKeyboard()) + L" (" + IntSizeToCE(cView.GetKeyboardVarSize()) + L" +" + cView.GetKeyboardAddress() + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    VisualizePitchBends: " + to_wstring(cVideo.bVisualizePitchBends) + L" (" + IntSizeToCE(sizeof(cVideo.bVisualizePitchBends)) + L" +" + GetAddress(cVideo.bVisualizePitchBends) + L")[Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    PhigrosMode: " + to_wstring(cControl.bPhigros) + L" (" + IntSizeToCE(sizeof(cControl.bPhigros)) + L" +" + GetAddress(cControl.bPhigros) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    ShowMarkers: " + to_wstring(cVideo.bShowMarkers) + L" (" + IntSizeToCE(sizeof(cVideo.bShowMarkers)) + L" +" + GetAddress(cVideo.bShowMarkers) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    TickBased: " + to_wstring(cVideo.bTickBased) + L" (" + IntSizeToCE(sizeof(cVideo.bTickBased)) + L" +" + GetAddress(cVideo.bTickBased) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    HideStatistics: " + to_wstring(cVideo.bDisableStats) + L" (" + IntSizeToCE(sizeof(cVideo.bDisableStats)) + L" +" + GetAddress(cVideo.bDisableStats) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    RemoveOverlaps: " + to_wstring(cVideo.bOR) + L" (" + IntSizeToCE(sizeof(cVideo.bOR)) + L" +" + GetAddress(cVideo.bOR) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    LimitFPS: " + to_wstring(m_pRenderer->GetLimitFPS()) + L" (" + IntSizeToCE(sizeof(cVideo.bLimitFPS)) + L" +" + GetAddress(cVideo.bLimitFPS) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    VelocityThreshold: " + to_wstring(cControl.iVelocityThreshold & 0x7F) + L" (" + IntSizeToCE(sizeof(cControl.iVelocityThreshold)) + L" +" + GetAddress(cControl.iVelocityThreshold) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    Caption: \"" + wstring(strlen(CheatEngineCaption) < sizeof(CheatEngineCaption) / sizeof(CheatEngineCaption[0]) ? Util::Utf8ToWstring(Ptr_to_CaptionContent) : L"MAXIMUM LENGTH EXCEEDED! ") + L"\" (" + CEPtr() + L"String[" + to_wstring(sizeof(CheatEngineCaption) / sizeof(CheatEngineCaption[0]) - 1) + L"] +" + GetAddress(Ptr_to_CaptionContent) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    CaptionAlignment: '" + wstring(1, CheatEngineCaption[0]) + L"' (" + CEPtr() + L"String[1] +" + GetAddress(Ptr_to_CheatEngineCaption) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ') << L"\n";
        SetConsoleCursorPosition(hConsole, pos);
        wcout << L"    DifficultyText: \"" + wstring(strlen(Difficulty) < sizeof(Difficulty) / sizeof(Difficulty[0]) ? Util::Utf8ToWstring(Difficulty) : L"MAXIMUM LENGTH EXCEEDED! ") + L"\" (" + CEPtr() + L"String[" + to_wstring(sizeof(Difficulty) / sizeof(Difficulty[0])) + L"] +" + GetAddress(Ptr_to_Difficulty) + L") [Read / Write]";
        pos.X = 0;
        pos.Y = line; line++;
        SetConsoleCursorPosition(hConsole, pos);
        wcout << wstring(csbi.dwSize.X - 1, ' ');
        pos.X = 0;
        pos.Y = 0;
        SetConsoleCursorPosition(hConsole, pos);
        GetConsoleScreenBufferInfo(hConsole, &csbi);
        SMALL_RECT windowSize;
        windowSize.Left = 0;
        windowSize.Top = 0;
        windowSize.Right = csbi.dwSize.X - 1;
        windowSize.Bottom = line - 1;
        COORD bufferSize;
        bufferSize.X = csbi.dwSize.X;
        bufferSize.Y = line;
        SetConsoleWindowInfo(GetStdHandle(STD_OUTPUT_HANDLE), TRUE, &windowSize);
        SetConsoleScreenBufferSize(GetStdHandle(STD_OUTPUT_HANDLE), bufferSize);
    }
    FrameCount++;
}

void MainScreen::RenderMarker(const wstring & str) {
    m_pRenderer->AddText(str, (1 << 4) + (1 << 2), 5, 1, 0xFF404040, ALIGN_AUTOSWAP | ALIGN_LEFT | ALIGN_TOP RTL_ALIGN, -1, -1, 4, 0, 0x80000000);
    m_pRenderer->AddText(str, (1 << 4) + (1 << 2), 3, -1, 0xFFFFFFFF, ALIGN_AUTOSWAP | ALIGN_LEFT | ALIGN_TOP RTL_ALIGN);
}

void MainScreen::RenderMessage(LPRECT prcMsg, LPRECT prcScr, const wstring & sMsg, char lnAlign) {
    vector<wstring> Lines;
    {
        size_t s = 0;
        while (s <= sMsg.size()) {
            size_t e = sMsg.find(L'\n', s);
            if (e == wstring::npos) e = sMsg.size();
            Lines.push_back(sMsg.substr(s, e - s));
            s = e + 1;
        }
    }
    const win32_t RectW = (prcMsg->right - prcMsg->left + 3 * (prcScr->right - prcScr->left)) / 4;
    const win32_t RectH = (prcMsg->bottom - prcMsg->top + 3 * (prcScr->bottom - prcScr->top)) / 4;
    const win32_t CenterX = (prcMsg->left + prcMsg->right + 3 * (prcScr->left + prcScr->right)) / 8;
    const win32_t CenterY = (prcMsg->top + prcMsg->bottom + 3 * (prcScr->top + prcScr->bottom)) / 8;
    const win32_t PadX = 6, PadY = 3;
    auto MeasureBlock = [&](uint16_t Size, win32_t& W, win32_t& H) {
        W = 0; H = 0;
        for (auto& Line : Lines) {
            SIZE LineSize = m_pRenderer->CalcTextSize(Line.empty() ? L" " : Line, Size);
            W = max(W, LineSize.cx);
            H += LineSize.cy;
        }
    };
    uint16_t fontsize = (1 << 5) - (1 << 2);
    win32_t BlockW, BlockH;
    MeasureBlock(fontsize, BlockW, BlockH);
    while ((BlockW >= RectW || BlockH >= RectH) && fontsize > (1 << 3)) {
        fontsize--;
        MeasureBlock(fontsize, BlockW, BlockH);
    }
    m_pRenderer->AddGDIRect(CenterX - BlockW / 2 - PadX, CenterY - BlockH / 2 - PadY, BlockW + 2 * PadX, BlockH + 2 * PadY, 0x80000000);
    win32_t CurX = CenterX;
    win32_t CurY = CenterY - BlockH / 2;
    DWORD Alignment = ALIGN_CENTER | ALIGN_TOP;
    if (lnAlign == 'C') {
        CurX = CenterX;
        Alignment = ALIGN_CENTER | ALIGN_TOP;
    }
    if (lnAlign == 'L') {
        CurX = CenterX - BlockW / 2;
        Alignment = ALIGN_LEFT | ALIGN_TOP;
    }
    if (lnAlign == 'R') {
        CurX = CenterX + BlockW / 2;
        Alignment = ALIGN_RIGHT | ALIGN_TOP;
    }
    for (auto& Line : Lines) {
        SIZE LineSize = m_pRenderer->CalcTextSize(Line.empty() ? L" " : Line, fontsize);
        if (!Line.empty()) {
            m_pRenderer->AddText(Line, fontsize, CurX + 2, CurY + 1, 0xFF404040, Alignment RTL_ALIGN);
            m_pRenderer->AddText(Line, fontsize, CurX, CurY, 0xFFFFFFFF, Alignment RTL_ALIGN);
        }
        CurY += LineSize.cy;
    }
}