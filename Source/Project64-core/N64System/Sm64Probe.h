#pragma once
#include <Common/CriticalSection.h>
#include <stdint.h>
#include <string>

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

    // Course and act names as the hack shows them (UTF-8). Course[0] (castle) is
    // always empty, Act[] holds the 6 star select names of courses 1..15.
    struct Names
    {
        std::string Course[CourseCount];
        std::string Act[16][6];

        bool operator==(const Names & Other) const
        {
            for (int c = 0; c < CourseCount; c++)
            {
                if (Course[c] != Other.Course[c]) { return false; }
            }
            for (int c = 0; c < 16; c++)
            {
                for (int a = 0; a < 6; a++)
                {
                    if (Act[c][a] != Other.Act[c][a]) { return false; }
                }
            }
            return true;
        }
        bool operator!=(const Names & Other) const { return !(*this == Other); }
    };

    // Any thread
    static bool Supported(void);
    // An SM64 ROM (by header game code) whose engine isn't the vanilla US one
    static bool IsDecomp(void);
    static Snapshot GetSnapshot(void);
    static bool GetNames(Names & Out);

    // 1 if this hack counts each course's cannon bit as a star, 0 if not, -1 not known yet
    static int GetCannonStars(void);
    // Stars in a save: Stars[0] = castle star bits, Stars[1..25] = course bytes
    static int CountStars(const uint8_t (&Stars)[CourseCount], uint8_t CourseMask);

    // Exposed for tests: decode SM64 text at Addr in RDRAM
    static std::string DecodeText(const uint8_t * Rdram, uint32_t RdramSize, uint32_t Addr);

private:
    enum
    {
        SampleEveryVi = 30,
    };

    static bool ReadStars(const uint8_t * Rdram, int16_t SaveFile, uint8_t (&Stars)[CourseCount]);
    static bool ReadNames(const uint8_t * Rdram, uint32_t RdramSize, Names & Out);

    static int m_CannonStars;
    static bool m_HaveNames;
    static Names m_Names;
    static Names m_PendingNames;

    static CriticalSection m_CS;
    static bool m_Supported;
    static bool m_IsDecomp;
    static uint32_t m_ViCount;
    static Snapshot m_Snapshot;
};
