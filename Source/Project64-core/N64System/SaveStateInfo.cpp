#include "stdafx.h"
#include "SaveStateInfo.h"
#include <Common/File.h>
#include <Common/IniFile.h>
#include <Project64-core/N64System/SystemGlobals.h>
#include <Project64-core/Plugin.h>
#ifdef _WIN32
#include <windows.h>
#endif

CriticalSection CSaveStateInfo::m_CS;
std::string CSaveStateInfo::m_LabelsFileName;
uint64_t CSaveStateInfo::m_LabelsFileTime = 0;
std::map<uint32_t, std::string> CSaveStateInfo::m_Labels;

CPath CSaveStateInfo::StateDirectory(void)
{
    CPath Dir(g_Settings->LoadStringVal(Directory_InstantSave).c_str(), "");
    if (g_Settings->LoadBool(Setting_UniqueSaveDir))
    {
        Dir.AppendDirectory(g_Settings->LoadStringVal(Game_UniqueSaveDir).c_str());
    }
#ifdef _WIN32
    Dir.NormalizePath(CPath(CPath::MODULE_DIRECTORY));
#endif
    return Dir;
}

CPath CSaveStateInfo::StateFile(uint32_t Slot)
{
    CPath File(StateDirectory());
    if (Slot != 0)
    {
        File.SetNameExtension(stdstr_f("%s.pj%d", g_Settings->LoadStringVal(Rdb_GoodName).c_str(), Slot).c_str());
    }
    else
    {
        File.SetNameExtension(stdstr_f("%s.pj", g_Settings->LoadStringVal(Rdb_GoodName).c_str()).c_str());
    }
    return File;
}

CPath CSaveStateInfo::ThumbnailDirectory(uint32_t Slot)
{
    CPath Dir(StateDirectory());
    Dir.AppendDirectory("Thumbnails");
    Dir.AppendDirectory(StateFile(Slot).GetNameExtension().c_str());
    return Dir;
}

CPath CSaveStateInfo::ThumbnailFile(uint32_t Slot)
{
    // The video plugin names the screenshot, so take whatever image it left
    CPath File(ThumbnailDirectory(Slot));
    File.SetNameExtension("*.*");
    if (File.FindFirst())
    {
        do
        {
            std::string Extension = File.GetExtension();
            if (!Extension.empty() && Extension[0] == '.')
            {
                Extension.erase(0, 1);
            }
            if (_stricmp(Extension.c_str(), "png") == 0 || _stricmp(Extension.c_str(), "bmp") == 0 || _stricmp(Extension.c_str(), "jpg") == 0)
            {
                return File;
            }
        } while (File.FindNext());
    }
    return CPath();
}

CPath CSaveStateInfo::LabelsFile(void)
{
    CPath File(StateDirectory());
    File.SetNameExtension(stdstr_f("%s.labels", g_Settings->LoadStringVal(Rdb_GoodName).c_str()).c_str());
    return File;
}

void CSaveStateInfo::LoadLabels(const CPath & File)
{
    // Called with m_CS held. Labels are read for every slot whenever the menu is
    // rebuilt, so keep them cached until the file changes on disk.
    uint64_t FileTime = 0;
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA Data;
    if (GetFileAttributesExA(File, GetFileExInfoStandard, &Data))
    {
        FileTime = ((uint64_t)Data.ftLastWriteTime.dwHighDateTime << 32) | Data.ftLastWriteTime.dwLowDateTime;
    }
#endif
    if (m_LabelsFileName == (const std::string &)File && m_LabelsFileTime == FileTime)
    {
        return;
    }
    m_LabelsFileName = (const std::string &)File;
    m_LabelsFileTime = FileTime;
    m_Labels.clear();
    if (FileTime == 0)
    {
        return;
    }

    CIniFile LabelsIni(File, false, true);
    CIniFileBase::strlist Keys;
    LabelsIni.GetKeyList("Labels", Keys);
    for (CIniFileBase::strlist::const_iterator itr = Keys.begin(); itr != Keys.end(); itr++)
    {
        uint32_t Slot;
        if (sscanf(itr->c_str(), "Slot %u", &Slot) == 1)
        {
            m_Labels[Slot] = LabelsIni.GetString("Labels", itr->c_str(), "");
        }
    }
}

std::string CSaveStateInfo::GetLabel(uint32_t Slot)
{
    CGuard Guard(m_CS);
    LoadLabels(LabelsFile());
    std::map<uint32_t, std::string>::const_iterator itr = m_Labels.find(Slot);
    return itr != m_Labels.end() ? itr->second : "";
}

void CSaveStateInfo::SetLabel(uint32_t Slot, const char * Label)
{
    CGuard Guard(m_CS);
    CPath File(LabelsFile());
    if (!File.DirectoryExists())
    {
        File.DirectoryCreate();
    }
    {
        CIniFile LabelsIni(File);
        stdstr Value(Label != nullptr ? Label : "");
        Value.Trim();
        LabelsIni.SaveString("Labels", stdstr_f("Slot %d", Slot).c_str(), Value.empty() ? nullptr : Value.c_str());
    }
    m_LabelsFileName.clear();
}

void CSaveStateInfo::CaptureThumbnail(uint32_t Slot)
{
    // Never leave a thumbnail of an older state behind
    CPath Dir(ThumbnailDirectory(Slot));
    CPath Old(Dir);
    Old.SetNameExtension("*.*");
    if (Old.FindFirst())
    {
        do
        {
            Old.Delete();
        } while (Old.FindNext());
    }

    if (g_Plugins == nullptr || g_Plugins->Gfx() == nullptr || g_Plugins->Gfx()->CaptureScreen == nullptr)
    {
        return;
    }
    if (!Dir.DirectoryExists())
    {
        Dir.DirectoryCreate();
    }
    // The video plugin saves a screenshot of the next frame it renders
    g_Plugins->Gfx()->CaptureScreen(Dir);
}
