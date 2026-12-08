#include "stdafx.h"
#include "PlayTime.h"
#include <Common/IniFile.h>
#include <Project64-core/N64System/Sm64Probe.h>
#include <time.h>

CPlayTime & CPlayTime::Get(void)
{
    static CPlayTime PlayTime;
    return PlayTime;
}

CPlayTime::CPlayTime(void) :
    m_Thread(nullptr),
    m_StopEvent(nullptr),
    m_InSession(false),
    m_SessionSeconds(0),
    m_UnflushedSeconds(0)
{
}

std::string CPlayTime::IniFileName(const char * FileName)
{
    CPath IniFile(CPath(g_Settings->LoadStringVal(SupportFile_Settings).c_str()).GetDriveDirectory().c_str(), FileName);
    return (const std::string &)IniFile;
}

static uint32_t IniGetUInt(CIniFile & Ini, const char * Section, const char * Key)
{
    return strtoul(Ini.GetString(Section, Key, "0").c_str(), nullptr, 10);
}

void CPlayTime::Start(void)
{
    if (m_Thread != nullptr)
    {
        return;
    }

    {
        CGuard Guard(m_CS);
        m_Stats.clear();
        m_CourseTimes.clear();
        CIniFile CourseIni(IniFileName("CourseTime.ini").c_str(), false, true);
        std::vector<std::string> CourseSections = CourseIni.GetVectorOfSectionsSorted();
        for (size_t i = 0; i < CourseSections.size(); i++)
        {
            CIniFileBase::KeyValueData Data;
            CourseIni.GetKeyValueData(CourseSections[i].c_str(), Data);
            CourseTimeMap & Courses = m_CourseTimes[CourseSections[i]];
            for (CIniFileBase::KeyValueData::const_iterator itr = Data.begin(); itr != Data.end(); itr++)
            {
                int Course = 0;
                uint32_t Seconds = 0;
                if (sscanf(itr->first.c_str(), "C%d", &Course) == 1 && Course >= 0 && Course < CSm64Probe::CourseCount &&
                    sscanf(itr->second.c_str(), "%u", &Seconds) == 1 && Seconds != 0)
                {
                    Courses[Course] = Seconds;
                }
            }
        }

        // Older versions kept time per star in StarTime.ini ("C05 S2", "C19 Any", values
        // "seconds" or "seconds,grabs,first"). Games not in CourseTime.ini yet get their
        // star times added up per course; the old file is left as it is.
        CIniFile StarIni(IniFileName("StarTime.ini").c_str(), false, true);
        std::vector<std::string> StarSections = StarIni.GetVectorOfSectionsSorted();
        for (size_t i = 0; i < StarSections.size(); i++)
        {
            if (m_CourseTimes.find(StarSections[i]) != m_CourseTimes.end())
            {
                continue;
            }
            CIniFileBase::KeyValueData Data;
            StarIni.GetKeyValueData(StarSections[i].c_str(), Data);
            CourseTimeMap Courses;
            for (CIniFileBase::KeyValueData::const_iterator itr = Data.begin(); itr != Data.end(); itr++)
            {
                int Course = 0;
                uint32_t Seconds = 0;
                if (sscanf(itr->first.c_str(), "C%d", &Course) == 1 && Course >= 0 && Course < CSm64Probe::CourseCount &&
                    sscanf(itr->second.c_str(), "%u", &Seconds) == 1 && Seconds != 0)
                {
                    Courses[Course] += Seconds;
                }
            }
            if (!Courses.empty())
            {
                m_CourseTimes[StarSections[i]] = Courses;
            }
        }

        m_StarNames.clear();
        CIniFile NamesIni(IniFileName("StarNames.ini").c_str(), false, true);
        std::vector<std::string> NameSections = NamesIni.GetVectorOfSectionsSorted();
        for (size_t i = 0; i < NameSections.size(); i++)
        {
            CSm64Probe::Names & Names = m_StarNames[NameSections[i]];
            const char * Section = NameSections[i].c_str();
            for (int Course = 1; Course < CSm64Probe::CourseCount; Course++)
            {
                Names.Course[Course] = NamesIni.GetString(Section, stdstr_f("C%02d", Course).c_str(), "");
                for (int Act = 0; Course <= 15 && Act < 6; Act++)
                {
                    Names.Act[Course][Act] = NamesIni.GetString(Section, stdstr_f("C%02d S%d", Course, Act + 1).c_str(), "");
                }
            }
        }

        m_Completed.clear();
        CIniFile CompletedIni(IniFileName("Completed.ini").c_str(), false, true);
        std::vector<std::string> CompletedSections = CompletedIni.GetVectorOfSectionsSorted();
        for (size_t i = 0; i < CompletedSections.size(); i++)
        {
            if (CompletedIni.GetString(CompletedSections[i].c_str(), "Completed", "0") == "1")
            {
                m_Completed.insert(CompletedSections[i]);
            }
        }

        m_Daily.clear();
        CIniFile LogIni(IniFileName("PlayLog.ini").c_str(), false, true);
        std::vector<std::string> Days = LogIni.GetVectorOfSectionsSorted();
        for (size_t i = 0; i < Days.size(); i++)
        {
            CIniFileBase::KeyValueData Data;
            LogIni.GetKeyValueData(Days[i].c_str(), Data);
            for (CIniFileBase::KeyValueData::const_iterator itr = Data.begin(); itr != Data.end(); itr++)
            {
                m_Daily[Days[i]][itr->first] = strtoul(itr->second.c_str(), nullptr, 10);
            }
        }

        CIniFile Ini(IniFileName("PlayTime.ini").c_str(), false, true);
        std::vector<std::string> Sections = Ini.GetVectorOfSectionsSorted();
        for (size_t i = 0; i < Sections.size(); i++)
        {
            const char * Section = Sections[i].c_str();
            GameStats & Stats = m_Stats[Sections[i]];
            Stats.Name = Ini.GetString(Section, "Name", "");
            Stats.Seconds = IniGetUInt(Ini, Section, "Play Time");
            Stats.Sessions = IniGetUInt(Ini, Section, "Sessions");
            Stats.LongestSession = IniGetUInt(Ini, Section, "Longest Session");
            Stats.FirstPlayed = IniGetUInt(Ini, Section, "First Played");
            Stats.LastPlayed = IniGetUInt(Ini, Section, "Last Played");
            std::string CannonStars = Ini.GetString(Section, "Cannon Stars", "");
            Stats.CannonStars = CannonStars.empty() ? -1 : atoi(CannonStars.c_str());
            Stats.Decomp = Ini.GetString(Section, "Decomp", "0") == "1";
        }
    }

    m_StopEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    m_Thread = CreateThread(nullptr, 0, stThreadProc, this, 0, nullptr);
}

void CPlayTime::Stop(void)
{
    if (m_Thread == nullptr)
    {
        return;
    }
    SetEvent(m_StopEvent);
    WaitForSingleObject(m_Thread, INFINITE);
    CloseHandle(m_Thread);
    CloseHandle(m_StopEvent);
    m_Thread = nullptr;
    m_StopEvent = nullptr;

    CGuard Guard(m_CS);
    EndSession();
}

bool CPlayTime::GetStats(const std::string & Key, GameStats & Stats)
{
    CGuard Guard(m_CS);
    GameStatsMap::const_iterator itr = m_Stats.find(Key);
    if (itr == m_Stats.end())
    {
        return false;
    }
    Stats = itr->second;
    return true;
}

CPlayTime::GameStatsMap CPlayTime::GetAllStats(void)
{
    CGuard Guard(m_CS);
    return m_Stats;
}

bool CPlayTime::IsCompleted(const std::string & Key)
{
    CGuard Guard(m_CS);
    return m_Completed.find(Key) != m_Completed.end();
}

void CPlayTime::SetCompleted(const std::string & Key, bool Completed)
{
    CGuard Guard(m_CS);
    if (Completed)
    {
        m_Completed.insert(Key);
    }
    else
    {
        m_Completed.erase(Key);
    }
    CIniFile Ini(IniFileName("Completed.ini").c_str());
    Ini.SaveString(Key.c_str(), "Completed", Completed ? "1" : "0");
}

bool CPlayTime::GetStarNames(const std::string & Key, CSm64Probe::Names & Names)
{
    CGuard Guard(m_CS);
    std::map<std::string, CSm64Probe::Names>::const_iterator itr = m_StarNames.find(Key);
    if (itr == m_StarNames.end())
    {
        return false;
    }
    Names = itr->second;
    return true;
}

CPlayTime::DailyStatsMap CPlayTime::GetDailyStats(void)
{
    CGuard Guard(m_CS);
    return m_Daily;
}

std::string CPlayTime::DayKey(uint32_t Time)
{
    time_t t = (time_t)Time;
    struct tm Local;
    if (localtime_s(&Local, &t) != 0)
    {
        return "";
    }
    return stdstr_f("%04d-%02d-%02d", Local.tm_year + 1900, Local.tm_mon + 1, Local.tm_mday);
}

void CPlayTime::SaveStarNames(const CSm64Probe::Names & Names)
{
    // Called with m_CS held
    m_StarNames[m_SessionKey] = Names;
    CIniFile Ini(IniFileName("StarNames.ini").c_str());
    Ini.SetAutoFlush(false);
    const char * Section = m_SessionKey.c_str();
    for (int Course = 1; Course < CSm64Probe::CourseCount; Course++)
    {
        Ini.SaveString(Section, stdstr_f("C%02d", Course).c_str(), Names.Course[Course].c_str());
        for (int Act = 0; Course <= 15 && Act < 6; Act++)
        {
            Ini.SaveString(Section, stdstr_f("C%02d S%d", Course, Act + 1).c_str(), Names.Act[Course][Act].c_str());
        }
    }
    Ini.FlushChanges();
}

CPlayTime::CourseTimeMap CPlayTime::GetCourseTimes(const std::string & Key)
{
    CGuard Guard(m_CS);
    std::map<std::string, CourseTimeMap>::const_iterator itr = m_CourseTimes.find(Key);
    return itr != m_CourseTimes.end() ? itr->second : CourseTimeMap();
}

void CPlayTime::TrackCourse(uint32_t Seconds)
{
    // Called with m_CS held, after Seconds were added to the current session
    if (!CSm64Probe::Supported())
    {
        GameStatsMap::iterator Game = m_Stats.find(m_SessionKey);
        if (Game != m_Stats.end() && CSm64Probe::IsDecomp())
        {
            Game->second.Decomp = true;
        }
        return;
    }
    CSm64Probe::Names Names;
    if (CSm64Probe::GetNames(Names))
    {
        std::map<std::string, CSm64Probe::Names>::const_iterator Saved = m_StarNames.find(m_SessionKey);
        if (Saved == m_StarNames.end() || Saved->second != Names)
        {
            SaveStarNames(Names);
        }
    }
    int CannonStars = CSm64Probe::GetCannonStars();
    GameStatsMap::iterator Game = m_Stats.find(m_SessionKey);
    if (CannonStars >= 0 && Game != m_Stats.end())
    {
        // Remembered so the ROM browser counts this hack's saves the way the game does
        Game->second.CannonStars = CannonStars;
    }
    CSm64Probe::Snapshot Snapshot = CSm64Probe::GetSnapshot();
    if (Snapshot.Valid && GetTickCount64() - Snapshot.TimeMs < 2000 && Snapshot.Course >= 0 && Snapshot.Course < CSm64Probe::CourseCount)
    {
        m_CourseTimes[m_SessionKey][Snapshot.Course] += Seconds;
    }
}

std::string CPlayTime::RomKey(uint32_t CRC1, uint32_t CRC2, uint8_t Country)
{
    return stdstr_f("%08X-%08X-C:%X", CRC1, CRC2, Country);
}

std::wstring CPlayTime::FormatDuration(uint32_t Seconds)
{
    uint32_t Minutes = Seconds / 60;
    if (Minutes == 0)
    {
        return Seconds == 0 ? L"0m" : L"< 1m";
    }
    if (Minutes < 60)
    {
        return stdstr_f("%um", Minutes).ToUTF16();
    }
    return stdstr_f("%uh %02um", Minutes / 60, Minutes % 60).ToUTF16();
}

std::wstring CPlayTime::FormatDate(uint32_t Time)
{
    if (Time == 0)
    {
        return L"";
    }
    time_t t = (time_t)Time;
    struct tm Local;
    if (localtime_s(&Local, &t) != 0)
    {
        return L"";
    }
    wchar_t Buffer[64];
    wcsftime(Buffer, sizeof(Buffer) / sizeof(Buffer[0]), L"%Y-%m-%d %H:%M", &Local);
    return Buffer;
}

DWORD WINAPI CPlayTime::stThreadProc(LPVOID Param)
{
    ((CPlayTime *)Param)->ThreadProc();
    return 0;
}

void CPlayTime::ThreadProc(void)
{
    ULONGLONG LastTick = GetTickCount64();
    ULONGLONG CarryMs = 0;

    while (WaitForSingleObject(m_StopEvent, 1000) == WAIT_TIMEOUT)
    {
        ULONGLONG Now = GetTickCount64();
        ULONGLONG Elapsed = Now - LastTick;
        LastTick = Now;
        if (Elapsed > 5000)
        {
            // The machine was probably asleep, don't count that
            Elapsed = 1000;
        }

        bool Running = g_Settings->LoadBool(GameRunning_CPU_Running) && !g_Settings->LoadBool(GameRunning_LoadingInProgress);
        bool Paused = g_Settings->LoadBool(GameRunning_CPU_Paused);
        std::string Key = Running ? g_Settings->LoadStringVal(Game_IniKey) : "";

        CGuard Guard(m_CS);
        if (m_InSession && (Key.empty() || Key != m_SessionKey))
        {
            EndSession();
        }
        if (Key.empty())
        {
            CarryMs = 0;
            continue;
        }
        if (!m_InSession)
        {
            BeginSession();
        }
        if (Paused)
        {
            continue;
        }

        CarryMs += Elapsed;
        uint32_t Seconds = (uint32_t)(CarryMs / 1000);
        CarryMs %= 1000;
        if (Seconds == 0)
        {
            continue;
        }

        uint32_t TimeNow = (uint32_t)time(nullptr);
        GameStatsMap::iterator itr = m_Stats.find(m_SessionKey);
        if (itr == m_Stats.end())
        {
            GameStats NewStats = { "", 0, 0, 0, TimeNow, TimeNow, -1, false };
            itr = m_Stats.insert(GameStatsMap::value_type(m_SessionKey, NewStats)).first;
        }

        // Refresh the name in case the ROM database or file name changed
        std::string GoodName = g_Settings->LoadStringVal(Rdb_GoodName);
        if (GoodName.empty() || GoodName == g_Settings->LoadStringVal(Game_GameName))
        {
            // Not in the ROM database (most hacks), the file name is more useful than the internal name
            std::string FileName = CPath(g_Settings->LoadStringVal(Game_File)).GetName();
            if (!FileName.empty())
            {
                GoodName = FileName;
            }
        }
        if (!GoodName.empty())
        {
            itr->second.Name = GoodName;
        }
        if (itr->second.FirstPlayed == 0)
        {
            itr->second.FirstPlayed = TimeNow;
        }
        itr->second.Seconds += Seconds;
        itr->second.LastPlayed = TimeNow;
        m_SessionSeconds += Seconds;
        m_UnflushedSeconds += Seconds;
        std::string Day = DayKey(TimeNow);
        if (!Day.empty())
        {
            m_Daily[Day][m_SessionKey] += Seconds;
            m_DirtyDays.insert(Day);
        }
        TrackCourse(Seconds);
        if (m_UnflushedSeconds >= FlushIntervalSeconds)
        {
            Flush();
        }
    }
}

void CPlayTime::BeginSession(void)
{
    m_InSession = true;
    m_SessionKey = g_Settings->LoadStringVal(Game_IniKey);
    m_SessionSeconds = 0;
    m_UnflushedSeconds = 0;
}

void CPlayTime::EndSession(void)
{
    if (!m_InSession)
    {
        return;
    }
    GameStatsMap::iterator itr = m_Stats.find(m_SessionKey);
    if (itr != m_Stats.end() && m_SessionSeconds >= MinSessionSeconds)
    {
        itr->second.Sessions += 1;
        if (m_SessionSeconds > itr->second.LongestSession)
        {
            itr->second.LongestSession = m_SessionSeconds;
        }
    }
    Flush();
    m_InSession = false;
    m_SessionKey.clear();
    m_SessionSeconds = 0;
}

void CPlayTime::Flush(void)
{
    m_UnflushedSeconds = 0;
    if (!m_DirtyDays.empty())
    {
        CIniFile LogIni(IniFileName("PlayLog.ini").c_str());
        LogIni.SetAutoFlush(false);
        for (std::set<std::string>::const_iterator Day = m_DirtyDays.begin(); Day != m_DirtyDays.end(); Day++)
        {
            const DayStats & Games = m_Daily[*Day];
            for (DayStats::const_iterator Game = Games.begin(); Game != Games.end(); Game++)
            {
                LogIni.SaveString(Day->c_str(), Game->first.c_str(), stdstr_f("%u", Game->second).c_str());
            }
        }
        LogIni.FlushChanges();
        m_DirtyDays.clear();
    }

    GameStatsMap::const_iterator itr = m_Stats.find(m_SessionKey);
    if (itr == m_Stats.end())
    {
        return;
    }

    const char * Section = itr->first.c_str();
    const GameStats & Stats = itr->second;
    std::map<std::string, CourseTimeMap>::const_iterator Courses = m_CourseTimes.find(m_SessionKey);
    if (Courses != m_CourseTimes.end() && !Courses->second.empty())
    {
        CIniFile CourseIni(IniFileName("CourseTime.ini").c_str());
        CourseIni.SetAutoFlush(false);
        for (CourseTimeMap::const_iterator Course = Courses->second.begin(); Course != Courses->second.end(); Course++)
        {
            CourseIni.SaveString(Section, stdstr_f("C%02d", Course->first).c_str(), stdstr_f("%u", Course->second).c_str());
        }
        CourseIni.FlushChanges();
    }

    CIniFile Ini(IniFileName("PlayTime.ini").c_str());
    Ini.SetAutoFlush(false);
    Ini.SaveString(Section, "Name", Stats.Name.c_str());
    Ini.SaveString(Section, "Play Time", stdstr_f("%u", Stats.Seconds).c_str());
    Ini.SaveString(Section, "Sessions", stdstr_f("%u", Stats.Sessions).c_str());
    Ini.SaveString(Section, "Longest Session", stdstr_f("%u", Stats.LongestSession).c_str());
    Ini.SaveString(Section, "First Played", stdstr_f("%u", Stats.FirstPlayed).c_str());
    Ini.SaveString(Section, "Last Played", stdstr_f("%u", Stats.LastPlayed).c_str());
    if (Stats.CannonStars >= 0)
    {
        Ini.SaveString(Section, "Cannon Stars", stdstr_f("%d", Stats.CannonStars).c_str());
    }
    if (Stats.Decomp)
    {
        Ini.SaveString(Section, "Decomp", "1");
    }
    Ini.FlushChanges();
}
