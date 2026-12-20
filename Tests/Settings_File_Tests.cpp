// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Settings_File_Tests.cpp
// Description: Checks JSON Settings, INI Import, Damaged Files And Safe Saving
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#include "../Source/Settings_File.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using namespace Elite::Settings;

unsigned Check_Count = 0;

/// <summary>Counts A Passed Check Or Stops At The First Failure</summary>
void Check(bool Passed, const char* Description)
{
    if (!Passed)
    {
        throw std::runtime_error(Description);
    }

    ++Check_Count;
    std::cout << "PASS " << Description << "\n";
}

void Write_File(const fs::path& File_Path, const std::string& Bytes)
{
    std::ofstream(File_Path, std::ios::binary | std::ios::trunc) << Bytes;
}

std::string Read_File(const fs::path& File_Path)
{
    std::ifstream Input(File_Path, std::ios::binary);
    return {std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};
}

int wmain(int Argument_Count, wchar_t** Arguments)
{
    try
    {
        if (Argument_Count != 2)
        {
            throw std::runtime_error("Give A New, Empty Output Folder");
        }

        const fs::path Folder = Arguments[1];
        fs::create_directories(Folder);
        if (!fs::is_empty(Folder))
        {
            throw std::runtime_error("Output Folder Is Not Empty");
        }

        const fs::path JSON_Path = Folder / L"Settings.json";
        const fs::path INI_Path = Folder / L"Settings.ini";
        const std::wstring Firmware_Path = L"D:\\Meter Files\\Caf\u00e9 \u2126 \U0001F527\\\"Quoted\"\\App.bin";

        // Save And Reload Every Value Type
        Settings_File First;
        Check(First.Load(JSON_Path) == Load_Result::Missing, "Missing File Uses Defaults");
        Check(First.Get_Text(L"Paths", L"Last_Zip", L"None") == L"None", "Missing Text Returns Default");
        First.Set(L"Paths", L"Last_Firmware", Firmware_Path + L"\t\n");
        First.Set(L"Display", L"Font_Pixels", std::int64_t{-15});
        First.Set(L"Display", L"Grid", true);
        First.Set(L"Alarm", L"High", 0.1);
        First.Set(L"Alarm", L"Low", -1.5e-9);
        First.Set(L"Alarm", L"Whole", 10.0);
        Check(First.Save(), "Settings Save");
        Check(!fs::exists(Folder / L"Settings.json.tmp"), "No Temporary File Remains");

        Settings_File Second;
        Check(Second.Load(JSON_Path) == Load_Result::Loaded, "Saved Settings Reload");
        Check(Second.Get_Text(L"Paths", L"Last_Firmware") == Firmware_Path + L"\t\n", "Unicode Windows Path Survives");
        Check(Second.Get_Number(L"Display", L"Font_Pixels", 0) == -15, "Number Survives");
        Check(Second.Get_Switch(L"Display", L"Grid", false), "Switch Survives");
        Check(Second.Get_Decimal(L"Alarm", L"High", 0) == 0.1, "Decimal Survives Exactly");
        Check(Second.Get_Decimal(L"Alarm", L"Low", 0) == -1.5e-9, "Very Small Decimal Survives");
        Check(Second.Get_Decimal(L"Alarm", L"Whole", 0) == 10.0, "Whole Decimal Survives");
        Check(Second.Get_Number(L"Display", L"Grid", 7) == 7, "Wrong Type Returns Default");

        const std::string First_Bytes = Read_File(JSON_Path);
        Check(Second.Save() && Read_File(JSON_Path) == First_Bytes, "Saving Again Gives The Same File");

        // Edited Files May Include A Byte Order Mark, Unknown Settings Or Escapes
        Write_File(JSON_Path, "\xEF\xBB\xBF{ \"Settings_Version\":1, \"Later\":{\"Kept\":\"\\u0041\\/\"} }");
        Check(Second.Load(JSON_Path) == Load_Result::Loaded, "Byte Order Mark Accepted");
        Check(Second.Save() && Second.Load(JSON_Path) == Load_Result::Loaded, "Edited File Saves And Reloads");
        Check(Second.Get_Text(L"Later", L"Kept") == L"A/", "Unknown Setting Is Kept");

        // Every Damaged Form Must Be Copied Before Any Later Save
        const std::string Damaged_Files[] = {
            "",
            "{",
            "{}",
            "{\"Settings_Version\":2}",
            "{\"Settings_Version\":1} Extra",
            "{\"Settings_Version\":1,}",
            "{\"Settings_Version\":1,\"A\":{\"B\":1.}}",
            "{\"Settings_Version\":1,\"A\":{\"B\":01}}",
            "{\"Settings_Version\":1,\"A\":{\"B\":9999999999999999999999}}",
            "{\"Settings_Version\":1,\"A\":{\"B\":1,\"B\":2}}",
            "{\"Settings_Version\":1,\"A\":{\"B\":\"\\x\"}}",
            "{\"Settings_Version\":1,\"A\":{\"B\":\"\xFF\"}}",
            "{\"Settings_Version\":1,\"A\":{\"B\":\"Open",
            std::string("{\"Settings_Version\":1}\0", 23),
        };

        for (const std::string& Damaged : Damaged_Files)
        {
            Write_File(JSON_Path, Damaged);
            Settings_File Settings;
            Check(Settings.Load(JSON_Path) == Load_Result::Invalid, "Damaged File Rejected");
            Check(Read_File(Settings.Damaged_Copy()) == Damaged, "Damaged File Copied Exactly");
            Check(Settings.Save() && Settings.Load(JSON_Path) == Load_Result::Loaded, "Defaults Replace Damaged File");
            Sleep(2);
        }

        // Import From The Older INI File Without Changing It
        fs::remove(JSON_Path);
        const std::string INI_Bytes = "[Paths]\r\nLastFirmware=D:\\Meter Files\\Firmware\\App.bin\r\n";
        Write_File(INI_Path, INI_Bytes);
        Settings_File Imported;
        Check(Imported.Load(JSON_Path) == Load_Result::Missing, "First JSON Run Detected");
        Check(Imported.Import_INI_Text(INI_Path, L"Paths", L"LastFirmware", L"Paths", L"Last_Firmware"),
              "INI Imported");
        Check(!Imported.Import_INI_Text(INI_Path, L"Paths", L"LastZip", L"Paths", L"Last_Zip"),
              "Missing INI Key Skipped");
        Check(Imported.Save() && Imported.Load(JSON_Path) == Load_Result::Loaded, "Imported Settings Reload");
        Check(Imported.Get_Text(L"Paths", L"Last_Firmware") == L"D:\\Meter Files\\Firmware\\App.bin",
              "Imported Path Matches");
        Check(Read_File(INI_Path) == INI_Bytes, "INI File Unchanged");

        // A Locked File Must Fail Quietly And Keep Its Contents
        const std::string Before_Lock = Read_File(JSON_Path);
        const HANDLE Lock =
            CreateFileW(JSON_Path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        Check(Lock != INVALID_HANDLE_VALUE, "File Locked For Test");
        Imported.Set(L"Paths", L"Last_Firmware", std::wstring(L"Changed"));
        const bool Saved_While_Locked = Imported.Save();
        CloseHandle(Lock);
        Check(!Saved_While_Locked, "Locked Save Reports Failure");
        Check(Read_File(JSON_Path) == Before_Lock, "Locked File Keeps Old Settings");

        std::cout << Check_Count << " Checks Passed\n";
        return 0;
    }
    catch (const std::exception& Error)
    {
        std::cerr << "FAIL: " << Error.what() << "\n";
        return 1;
    }
}
