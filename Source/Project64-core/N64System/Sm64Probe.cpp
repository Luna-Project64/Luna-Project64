#include "stdafx.h"
#include "Sm64Probe.h"
#ifdef _WIN32
#include <windows.h>
#endif

// Vanilla SM64 (US) addresses
static const uint32_t SM64_gCurrCourseNum = 0x0033BAC6;   // s16
static const uint32_t SM64_gCurrActNum = 0x0033BAC8;      // s16

CriticalSection CSm64Probe::m_CS;
bool CSm64Probe::m_Supported = false;
uint32_t CSm64Probe::m_ViCount = 0;
CSm64Probe::Snapshot CSm64Probe::m_Snapshot = { false, 0, 0, 0 };

// RDRAM is stored as native 32 bit words
static inline int16_t ReadS16(const uint8_t * Rdram, uint32_t Addr) { return *(const int16_t *)(Rdram + (Addr ^ 2)); }

static uint64_t NowMs(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    return 0;
#endif
}

static uint32_t CountReferences(const uint32_t * Words, uint32_t WordCount, uint16_t Hi, uint16_t Lo)
{
    // lui rX, Hi followed shortly by an instruction using the Lo offset
    uint32_t Count = 0;
    for (uint32_t i = 0; i + 4 < WordCount; i++)
    {
        if ((Words[i] >> 26) != 0x0F || (Words[i] & 0xFFFF) != Hi)
        {
            continue;
        }
        for (uint32_t j = i + 1; j <= i + 4; j++)
        {
            if ((Words[j] & 0xFFFF) == Lo)
            {
                Count++;
            }
        }
    }
    return Count;
}

void CSm64Probe::RomOpened(const uint8_t * Rom, uint32_t RomSize)
{
    bool Supported = false;
    if (Rom != nullptr && RomSize >= 0x200000)
    {
        // The engine code lives in the first 2MB, the ROM image is word swapped to native order
        const uint32_t * Words = (const uint32_t *)Rom;
        uint32_t WordCount = 0x200000 / sizeof(uint32_t);
        Supported = CountReferences(Words, WordCount, 0x8034, 0xBAC6) >= 20 &&
            CountReferences(Words, WordCount, 0x8034, 0xBAC8) >= 5 &&
            CountReferences(Words, WordCount, 0x8020, 0x7700) >= 10 &&
            CountReferences(Words, WordCount, 0x8033, 0xDDF4) >= 20;
    }

    CGuard Guard(m_CS);
    m_Supported = Supported;
    m_ViCount = 0;
    m_Snapshot.Valid = false;
}

void CSm64Probe::OnViRefresh(const uint8_t * Rdram, uint32_t RdramSize)
{
    if (!m_Supported || Rdram == nullptr || RdramSize < 0x400000)
    {
        return;
    }
    if (++m_ViCount < SampleEveryVi)
    {
        return;
    }
    m_ViCount = 0;

    int16_t Course = ReadS16(Rdram, SM64_gCurrCourseNum);
    int16_t Act = ReadS16(Rdram, SM64_gCurrActNum);
    bool Valid = Course >= 0 && Course < CourseCount;

    CGuard Guard(m_CS);
    m_Snapshot.Valid = Valid;
    m_Snapshot.Course = Course;
    m_Snapshot.Act = Act;
    m_Snapshot.TimeMs = NowMs();
}

bool CSm64Probe::Supported(void)
{
    CGuard Guard(m_CS);
    return m_Supported;
}

CSm64Probe::Snapshot CSm64Probe::GetSnapshot(void)
{
    CGuard Guard(m_CS);
    return m_Snapshot;
}
