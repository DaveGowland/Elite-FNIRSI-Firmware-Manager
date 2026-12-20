// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Write_Journal_Tests.cpp
// Description: Firmware Write Record, Interrupted Writes And The CSV Log
//
// Revision History:
// 2026-12-19 - Initial Version
//
// =====================================================

#include "Structured_Log.h"
#include "Write_Journal.h"

#include <cstdio>
#include <exception>
#include <fstream>
#include <string>

using namespace Elite::Manager;

namespace
{

int Passed = 0;
int Failed = 0;

void Check(bool Good, const char* Name)
{
    ++(Good ? Passed : Failed);
    if (!Good)
    {
        std::printf("FAILED: %s\n", Name);
    }
}

Write_Record Step(const char* Time, const char* Operation, const char* Serial, Write_Stage Stage)
{
    return {Time, "V1.0.0.15", Operation, Serial, std::string(64, 'a'), Stage};
}

template <typename Action> bool Throws(Action Work)
{
    try
    {
        Work();
    }
    catch (const std::exception&)
    {
        return true;
    }

    return false;
}

} // namespace

int wmain(int Count, wchar_t** Arguments)
{
    if (Count != 2 || std::filesystem::exists(Arguments[1]))
    {
        std::puts("Usage: Write_Journal_Tests <New Folder>");
        return 2;
    }

    const std::filesystem::path Folder = Arguments[1];
    std::filesystem::create_directories(Folder);
    const auto Path = Folder / "Journal.jsonl";
    const Write_Journal Journal(Path);
    Check(Journal.Read().empty() && !Journal.Find_Unverified(), "No Journal Means No Warning");

    // A Write That Never Started Needs No Warning
    Journal.Add(Step("2026-12-19 10:00:00", "A", "111111111111", Write_Stage::Authorized));
    Check(!Journal.Find_Unverified(), "Agreement Alone Is Not A Write");
    Journal.Add(Step("2026-12-19 10:00:01", "A", "111111111111", Write_Stage::Not_Written));
    Check(!Journal.Find_Unverified(), "Nothing Written Needs No Warning");

    // The PC Stops During The Write
    Journal.Add(Step("2026-12-19 10:05:00", "B", "111111111111", Write_Stage::Authorized));
    Journal.Add(Step("2026-12-19 10:05:01", "B", "111111111111", Write_Stage::First_Command_Next));
    {
        std::ofstream File(Path, std::ios::binary | std::ios::app);
        File << "{\"Time_UTC\":\"2026-12-19 10:05:02\",\"Version\":\"V1";
    }

    const Write_Journal After_Restart(Path);
    const auto Interrupted = After_Restart.Find_Unverified();
    Check(Interrupted && Interrupted->Stage == Write_Stage::First_Command_Next && Interrupted->Operation == "B",
          "Interrupted Write Found After A Restart");
    Check(Interrupted && Unverified_Text(*Interrupted).find(L"Do Not Write Again") != std::wstring::npos,
          "Warning Says Not To Write Again");
    Check(After_Restart.Read().size() == 4, "Cut Line Left Out");

    // Another Meter Does Not Settle The First One
    After_Restart.Add(Step("2026-12-19 11:00:00", "C", "222222222222", Write_Stage::Sent));
    After_Restart.Add(Step("2026-12-19 11:01:00", "C", "222222222222", Write_Stage::Verified));
    Check(After_Restart.Read().size() == 6, "Step After A Cut Line Is Kept Apart");
    Check(After_Restart.Find_Unverified() && After_Restart.Find_Unverified()->Serial == "111111111111",
          "Other Meter Does Not Settle This Write");
    Check(!After_Restart.Find_Unverified("222222222222"), "Verified Meter Has No Warning");
    After_Restart.Add(Step("2026-12-19 12:00:00", "B", "111111111111", Write_Stage::Not_Verified));
    Check(After_Restart.Find_Unverified("111111111111")->Stage == Write_Stage::Not_Verified,
          "Failed Read Back Stays Open");
    After_Restart.Add(Step("2026-12-19 12:10:00", "D", "111111111111", Write_Stage::Verified));
    Check(!After_Restart.Find_Unverified(), "Verified Read Back Settles The Write");

    for (const auto Stage : {Write_Stage::Stopped, Write_Stage::Sent, Write_Stage::Final_Reply_Uncertain})
    {
        After_Restart.Add(Step("2026-12-19 13:00:00", "E", "111111111111", Stage));
        Check(After_Restart.Find_Unverified()->Stage == Stage, "Every Unproven Result Warns");
    }

    // A Write May Not Start Without Its Record
    Check(Throws([&] { Write_Journal(Folder / "Missing" / "J").Add(Step("T", "F", "1", Write_Stage::Authorized)); }),
          "Missing Folder Stops The Write");
    Check(Throws([&] { Journal.Add(Step("T", "F", "", Write_Stage::Authorized)); }), "Missing Serial Stops The Write");
    Check(Throws([&] { Journal.Add(Step("T", "F\"", "1", Write_Stage::Authorized)); }), "Damaging Letters Refused");

    const auto Line = Structured_Log_Line({"U", "L", "V", "S", "1", "Error", "He Said \"Stop\", Then\nLeft"});
    Check(Line == "U,L,V,\"S\",\"1\",Error,\"He Said \"\"Stop\"\", Then\nLeft\"\n", "CSV Text Quoted");
    Check(Structured_Log_Line({"", "", "", "", "", "", "=1+1"}).find("\"'=1+1\"") != std::string::npos,
          "Formula Not Run By A Spreadsheet");

    std::printf("Write Journal Tests: %d Passed, %d Failed\n", Passed, Failed);
    return Failed ? 1 : 0;
}
