// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Write_Journal.h
// Description: Crash-Safe Record Of Every Firmware Write
//
// Revision History:
// 2026-12-19 - Initial Version
//
// =====================================================

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace Elite::Manager
{

/// <summary>How Far One Firmware Write Got. The Order Never Changes, Because The Names Are Saved</summary>
enum class Write_Stage
{
    Authorized,            // The Operator Agreed. Nothing Was Written Yet
    Not_Written,           // Stopped Before The First Write Command
    First_Command_Next,    // Saved Just Before The First Write Command
    Stopped,               // A Command Failed Part Way
    Sent,                  // Every Command Was Acknowledged. Not Proof Of The Result
    Final_Reply_Uncertain, // The Last Reply Did Not Arrive
    Verified,              // The Firmware Was Read Back And Matched
    Not_Verified           // The Read Back Did Not Match Or Did Not Finish
};

/// <summary>One Saved Step Of A Firmware Write</summary>
struct Write_Record
{
    std::string Time_UTC;
    std::string Version;
    std::string Operation; // The Same For Every Step Of One Write
    std::string Serial;
    std::string Firmware_SHA;
    Write_Stage Stage = Write_Stage::Authorized;
};

/// <summary>Keeps One Line Per Step And Waits Until Windows Has It On The Disk. It Never Starts Or Repeats A Write</summary>
class Write_Journal
{
  public:
    explicit Write_Journal(std::filesystem::path Path);

    /// <summary>Adds One Step. Throws When It Is Not Safely On The Disk, So A Write Cannot Start Without A Record</summary>
    void Add(const Write_Record& Record) const;

    /// <summary>Reads Every Complete Line. A Line Cut Short By A Power Failure Is Left Out</summary>
    std::vector<Write_Record> Read() const;

    /// <summary>The Newest Write That Reached The Meter And Was Never Verified</summary>
    /// <param name="Serial">One Meter, Or Empty For Any Meter</param>
    std::optional<Write_Record> Find_Unverified(const std::string& Serial = {}) const;

  private:
    std::filesystem::path m_Path;
};

/// <summary>Says In Plain Words What Is Known About An Unverified Write</summary>
std::wstring Unverified_Text(const Write_Record& Record);

} // namespace Elite::Manager
