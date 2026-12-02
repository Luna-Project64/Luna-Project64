#include "stdafx.h"
#include "StarTimesUI.h"

CStarTimesDlg::CStarTimesDlg(const std::string & GameKey, const std::string & GameName) :
    m_GameKey(GameKey),
    m_GameName(GameName),
    m_SortColumn(Column_Course),
    m_SortAscending(true)
{
    m_HaveNames = CPlayTime::Get().GetStarNames(GameKey, m_Names);
}

std::wstring CStarTimesDlg::CourseName(int Course)
{
    // Hacks reuse the vanilla course slots with their own levels, so stick to slot numbers
    if (Course == 0) { return L"Castle"; }
    if (Course <= 15) { return stdstr_f("Course %d", Course).ToUTF16(); }
    if (Course <= 18) { return stdstr_f("Bowser %d", Course - 15).ToUTF16(); }
    if (Course <= 24) { return stdstr_f("Secret %d", Course - 18).ToUTF16(); }
    return L"Ending";
}

std::wstring CStarTimesDlg::DisplayCourse(int Course)
{
    // Prefer the hack's own name, keep the slot number so rows still line up with the game
    if (!m_HaveNames || Course <= 0 || Course >= CSm64Probe::CourseCount || m_Names.Course[Course].empty())
    {
        return CourseName(Course);
    }
    std::string Name = Course <= 15 ? stdstr_f("%d \xC2\xB7 ", Course) : std::string();
    Name += m_Names.Course[Course];
    return stdstr(Name).ToUTF16();
}

LRESULT CStarTimesDlg::OnInitDialog(UINT /*uMsg*/, WPARAM /*wParam*/, LPARAM /*lParam*/, BOOL & /*bHandled*/)
{
    SetWindowText(stdstr_f("Course Times - %s", m_GameName.c_str()).ToUTF16().c_str());

    CPlayTime::CourseTimeMap Courses = CPlayTime::Get().GetCourseTimes(m_GameKey);
    uint32_t TotalSeconds = 0;
    const Row * MostTime = nullptr;
    for (CPlayTime::CourseTimeMap::const_iterator itr = Courses.begin(); itr != Courses.end(); itr++)
    {
        if (itr->second == 0)
        {
            continue;
        }
        Row NewRow = { itr->first, itr->second };
        m_Rows.push_back(NewRow);
        TotalSeconds += itr->second;
    }
    for (size_t i = 0; i < m_Rows.size(); i++)
    {
        // The castle is mostly walking between courses, it isn't a stage
        if (m_Rows[i].Course != 0 && (MostTime == nullptr || m_Rows[i].Seconds > MostTime->Seconds))
        {
            MostTime = &m_Rows[i];
        }
    }

    std::wstring Summary;
    if (m_Rows.empty())
    {
        Summary = L"No course times yet. They are tracked for Super Mario 64 hacks built on the original game engine.";
    }
    else
    {
        Summary = L"Tracked: " + CPlayTime::FormatDuration(TotalSeconds) + L", practice included.";
        if (MostTime != nullptr)
        {
            Summary += L"     Most time: " + DisplayCourse(MostTime->Course) + L" (" + CPlayTime::FormatDuration(MostTime->Seconds) + L")";
        }
    }
    GetDlgItem(IDC_STARS_SUMMARY).SetWindowText(Summary.c_str());

    m_List.Attach(GetDlgItem(IDC_STARS_LIST));
    m_List.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    CRect rcList;
    m_List.GetClientRect(&rcList);
    int Width = rcList.Width() - GetSystemMetrics(SM_CXVSCROLL);
    m_List.InsertColumn(Column_Course, L"Course", LVCFMT_LEFT, Width * 78 / 100);
    m_List.InsertColumn(Column_Time, L"Time", LVCFMT_LEFT, Width * 22 / 100);

    for (size_t i = 0; i < m_Rows.size(); i++)
    {
        const Row & r = m_Rows[i];
        int Item = m_List.InsertItem(LVIF_TEXT | LVIF_PARAM, (int)i, DisplayCourse(r.Course).c_str(), 0, 0, 0, (LPARAM)i);
        m_List.SetItemText(Item, Column_Time, CPlayTime::FormatDuration(r.Seconds).c_str());
    }
    m_List.SortItems(CompareItems, (LPARAM)this);
    return TRUE;
}

LRESULT CStarTimesDlg::OnColumnClick(LPNMHDR pnmh)
{
    LPNMLISTVIEW pnmv = (LPNMLISTVIEW)pnmh;
    if (pnmv->iSubItem == m_SortColumn)
    {
        m_SortAscending = !m_SortAscending;
    }
    else
    {
        m_SortColumn = pnmv->iSubItem;
        m_SortAscending = m_SortColumn == Column_Course;
    }
    m_List.SortItems(CompareItems, (LPARAM)this);
    return 0;
}

LRESULT CStarTimesDlg::OnCloseCmd(WORD /*wNotifyCode*/, WORD /*wID*/, HWND /*hWndCtl*/, BOOL & /*bHandled*/)
{
    EndDialog(IDOK);
    return 0;
}

static int Compare(uint32_t a, uint32_t b)
{
    return a < b ? -1 : (a > b ? 1 : 0);
}

int CALLBACK CStarTimesDlg::CompareItems(LPARAM lParam1, LPARAM lParam2, LPARAM lParamSort)
{
    CStarTimesDlg * _this = (CStarTimesDlg *)lParamSort;
    const Row & a = _this->m_Rows[lParam1];
    const Row & b = _this->m_Rows[lParam2];

    int Result = 0;
    if (_this->m_SortColumn == Column_Time)
    {
        Result = Compare(a.Seconds, b.Seconds);
    }
    if (Result == 0)
    {
        Result = Compare(a.Course, b.Course);
    }
    return _this->m_SortAscending ? Result : -Result;
}
