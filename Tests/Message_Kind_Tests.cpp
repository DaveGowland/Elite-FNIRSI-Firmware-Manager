// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Message_Kind_Tests.cpp
// Description: Checks That Each Operator Message Gets The Right Meaning And Color
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#include "Message_Kind.h"

#include <iostream>
#include <set>
#include <utility>

using namespace Elite::Manager;

int main()
{
    const std::pair<const wchar_t*, Message_Kind> Cases[] = {
        {L"STOP: Bound Serial Not Found", Message_Kind::Error},
        {L"Settings Could Not Be Saved: X", Message_Kind::Error},
        {L"SCSI 0x28 LBA=4 FAIL status=2", Message_Kind::Error},
        {L"WARNING: Calibration Table Differs From A Previous Backup", Message_Kind::Warning},
        {L"Firmware Installation Is Not Verified Yet", Message_Kind::Warning},
        {L"Incomplete Capture. Offline Planning Is Disabled", Message_Kind::Warning},
        {L"STEP 5 OF 7 - PROGRAMMING. Do NOT Unplug USB", Message_Kind::Warning},
        {L"Full Scope Preflight And Minimal Rollback Image Verified.", Message_Kind::Good},
        {L"SCSI 0x28 LBA=4 PASS status=0", Message_Kind::Good},
        {L"STEP 1 OF 3 - CONNECT.", Message_Kind::Busy},
        {L"Log Folder: C:\\Logs", Message_Kind::Normal}};
    unsigned Passed = 0;
    for (const auto& [Text, Kind] : Cases)
    {
        if (Classify_Message(Text) != Kind)
        {
            std::wcout << L"FAIL " << Text << L'\n';
            return 1;
        }

        ++Passed;
    }

    const std::set<std::uint32_t> Colors{Message_Color(Message_Kind::Normal), Message_Color(Message_Kind::Good),
                                         Message_Color(Message_Kind::Busy), Message_Color(Message_Kind::Warning),
                                         Message_Color(Message_Kind::Error)};
    if (Colors.size() != 5)
    {
        std::cout << "FAIL Colors Are Not Different\n";
        return 1;
    }

    // Names, Paths, Codes, Units And Capitals Stay As They Are
    const std::pair<const wchar_t*, const wchar_t*> Titles[] = {
        {L"STEP 3 OF 3 - SUCCESS: firmware matches expected image.",
         L"STEP 3 OF 3 - SUCCESS: Firmware Matches Expected Image."},
        {L"select scope/meter (90 s); do not force-power-off.", L"Select Scope/Meter (90 s); Do Not Force-power-off."},
        {L"Saved: D:\\my files\\app_v1.bin | status=0 a1b2", L"Saved: D:\\my files\\app_v1.bin | status=0 a1b2"},
        {L"", L""}};
    for (const auto& [Text, Expected] : Titles)
    {
        if (Title_Text(Text) != Expected)
        {
            std::wcout << L"FAIL " << Title_Text(Text) << L'\n';
            return 1;
        }

        ++Passed;
    }

    std::cout << Passed + 1 << " Message Kind Checks Passed\n";
    return 0;
}
