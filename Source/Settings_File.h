// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Settings_File.h
// Description: Readable JSON Settings Shared By The Elite FNIRSI Applications
//
// Revision History:
// 2026-12-18 - Initial Version, Replaces The INI Settings File
// 2026-12-18 - Added Decimal Numbers
//
// =====================================================

#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <variant>

namespace Elite::Settings
{

/// <summary>Settings Layout Number Written To Every File</summary>
constexpr std::int64_t Current_Version = 1;

/// <summary>Largest Settings File Accepted, So A Damaged File Cannot Exhaust Memory</summary>
constexpr std::uintmax_t Maximum_File_Bytes = 1024 * 1024;

/// <summary>Result Of Reading The Settings File At Startup</summary>
enum class Load_Result
{
    Loaded,
    Missing,
    Invalid
};

/// <summary>One Setting: Text, A Whole Number, A Decimal Number Or On / Off</summary>
using Setting_Value = std::variant<std::wstring, std::int64_t, double, bool>;

/// <summary>Named Settings Within One Group</summary>
using Setting_Group = std::map<std::wstring, Setting_Value>;

/// <summary>Loads, Holds And Safely Saves One JSON Settings File</summary>
class Settings_File
{
  public:
    /// <summary>Reads The File, Keeping A Dated Copy If It Is Damaged</summary>
    /// <param name="File_Path">Full Path To The JSON File</param>
    /// <returns>Loaded, Missing Or Invalid. Defaults Apply Unless Loaded</returns>
    Load_Result Load(const std::filesystem::path& File_Path);

    /// <summary>Replaces The File In One Step, So A Failed Save Leaves The Old File Intact</summary>
    /// <returns>False When The File Could Not Be Saved. Never Throws</returns>
    bool Save() noexcept;

    /// <summary>Copies One Text Value From An Older INI File When It Is Present</summary>
    bool Import_INI_Text(const std::filesystem::path& INI_Path, const wchar_t* INI_Section, const wchar_t* INI_Key,
                         const std::wstring& Group, const std::wstring& Name);

    std::wstring Get_Text(const std::wstring& Group, const std::wstring& Name, const std::wstring& Default = {}) const;
    std::int64_t Get_Number(const std::wstring& Group, const std::wstring& Name, std::int64_t Default) const;
    double Get_Decimal(const std::wstring& Group, const std::wstring& Name, double Default) const;
    bool Get_Switch(const std::wstring& Group, const std::wstring& Name, bool Default) const;

    void Set(const std::wstring& Group, const std::wstring& Name, Setting_Value Value);

    /// <summary>Where The Damaged File Was Copied, Or Empty When None Was Found</summary>
    const std::filesystem::path& Damaged_Copy() const;

  private:
    const Setting_Value* Find(const std::wstring& Group, const std::wstring& Name) const;

    std::filesystem::path m_File_Path;
    std::filesystem::path m_Damaged_Copy;
    std::map<std::wstring, Setting_Group> m_Groups;

    // Saving Stays Off If A Damaged File Could Not Be Copied First
    bool m_Save_Allowed = false;
};

} // namespace Elite::Settings
