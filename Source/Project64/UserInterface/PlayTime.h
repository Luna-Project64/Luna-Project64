#pragma once
#include <Common/CriticalSection.h>
#include <Project64-core/N64System/Sm64Probe.h>
#include <map>
#include <set>
#include <string>
#include <vector>

// Tracks how long each game has been played. Time only counts while the CPU is
// running and not paused. Games are identified the same way as the ROM database
// does it (CRC1-CRC2-C:Country), so renaming or moving a ROM keeps its stats.
// Stats are stored in PlayTime.ini next to Project64.cfg.

class CPlayTime
{
public:
    struct GameStats
    {
        std::string Name;
        uint32_t Seconds;
        uint32_t Sessions;
        uint32_t LongestSession;
        uint32_t FirstPlayed;
        uint32_t LastPlayed;
        int CannonStars; // SM64 hacks: 1 = cannon bits are stars, 0 = they aren't, -1 = unknown
        bool Decomp; // SM64 decomp hack: no per-course times
    };
    typedef std::map<std::string, GameStats> GameStatsMap;

    // SM64 hacks only: seconds spent in each course (practice and savestate loads
    // included). Which star the player is going for can't be known, so time isn't
    // split per star.
    typedef std::map<int, uint32_t> CourseTimeMap; // Key: course number (0 = castle)

    CourseTimeMap GetCourseTimes(const std::string & Key);
    bool GetStarNames(const std::string & Key, CSm64Probe::Names & Names);

    // Seconds played per day ("YYYY-MM-DD", local time) and game
    typedef std::map<std::string, uint32_t> DayStats;
    typedef std::map<std::string, DayStats> DailyStatsMap;
    DailyStatsMap GetDailyStats(void);
    static std::string DayKey(uint32_t Time);

    static CPlayTime & Get(void);

    void Start(void);
    void Stop(void);

    bool GetStats(const std::string & Key, GameStats & Stats);
    GameStatsMap GetAllStats(void);

    // Games the player marked as 100% complete, stored in Completed.ini
    bool IsCompleted(const std::string & Key);
    void SetCompleted(const std::string & Key, bool Completed);

    static std::string RomKey(uint32_t CRC1, uint32_t CRC2, uint8_t Country);
    static std::wstring FormatDuration(uint32_t Seconds);
    static std::wstring FormatDate(uint32_t Time);

private:
    enum
    {
        MinSessionSeconds = 10,
        FlushIntervalSeconds = 60,
    };

    CPlayTime(void);
    CPlayTime(const CPlayTime &);
    CPlayTime & operator=(const CPlayTime &);

    static DWORD WINAPI stThreadProc(LPVOID Param);
    void ThreadProc(void);
    void BeginSession(void);
    void EndSession(void);
    void Flush(void);
    void TrackCourse(uint32_t Seconds);
    void SaveStarNames(const CSm64Probe::Names & Names);
    std::string IniFileName(const char * FileName);

    CriticalSection m_CS;
    GameStatsMap m_Stats;
    std::map<std::string, CourseTimeMap> m_CourseTimes;
    std::map<std::string, CSm64Probe::Names> m_StarNames;
    std::set<std::string> m_Completed;
    DailyStatsMap m_Daily;
    std::set<std::string> m_DirtyDays;
    HANDLE m_Thread;
    HANDLE m_StopEvent;

    // Current session, only touched while holding m_CS
    bool m_InSession;
    std::string m_SessionKey;
    uint32_t m_SessionSeconds;
    uint32_t m_UnflushedSeconds;
};
