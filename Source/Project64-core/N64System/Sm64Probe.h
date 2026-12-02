#pragma once
#include <Common/CriticalSection.h>
#include <stdint.h>

// Reads a few Super Mario 64 globals from RDRAM so the UI can attribute play
// time to individual stars. Only hacks built on the vanilla US engine are
// supported (ROM Manager / Toad's Tool style hacks); decomp hacks move these
// variables around, so they are detected and ignored.

class CSm64Probe
{
public:
    enum
    {
        CourseCount = 26, // COURSE_NONE (castle) .. COURSE_CAKE_END
    };

    struct Snapshot
    {
        bool Valid;
        int16_t Course;
        int16_t Act;
        uint64_t TimeMs;
    };

    // Emulation thread
    static void RomOpened(const uint8_t * Rom, uint32_t RomSize);
    static void OnViRefresh(const uint8_t * Rdram, uint32_t RdramSize);

    // Any thread
    static bool Supported(void);
    static Snapshot GetSnapshot(void);

private:
    enum
    {
        SampleEveryVi = 30,
    };

    static CriticalSection m_CS;
    static bool m_Supported;
    static uint32_t m_ViCount;
    static Snapshot m_Snapshot;
};
