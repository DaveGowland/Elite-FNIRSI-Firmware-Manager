// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Write_Journal.cpp
// Description: Crash-Safe Record Of Every Firmware Write
//
// Revision History:
// 2026-12-19 - Initial Version
//
// =====================================================

#define NOMINMAX
#include <windows.h>

#include "Write_Journal.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace Elite::Manager
{

namespace
{

constexpr std::array<std::pair<Write_Stage, const char*>, 8> Stage_Names{{
    {Write_Stage::Authorized, "Authorized"},
    {Write_Stage::Not_Written, "Not_Written"},
    {Write_Stage::First_Command_Next, "First_Command_Next"},
    {Write_Stage::Stopped, "Stopped"},
    {Write_Stage::Sent, "Sent"},
    {Write_Stage::Final_Reply_Uncertain, "Final_Reply_Uncertain"},
    {Write_Stage::Verified, "Verified"},
    {Write_Stage::Not_Verified, "Not_Verified"},
}};

/// <summary>Every Value Is A Time, A Number Or A Name, So Other Letters Show A Damaged Line</summary>
bool Is_Plain(std::string_view Text)
{
    return !Text.empty() && Text.size() <= 120 &&
           std::all_of(Text.begin(), Text.end(),
                       [](unsigned char Letter)
                       {
                           return Letter < 128 && (std::isalnum(Letter) ||
                                                   std::string_view("_-.: ").find(Letter) != std::string_view::npos);
                       });
}

std::string Field(const char* Name, const std::string& Value)
{
    if (!Is_Plain(Value))
    {
        throw std::runtime_error("The Firmware Write Record Is Not Complete. No Firmware Command Was Sent.");
    }

    return std::string("\"") + Name + "\":\"" + Value + "\"";
}

/// <summary>Reads One Value, Or Empty Text When It Is Missing Or Damaged</summary>
std::string Find_Field(const std::string& Line, const char* Name)
{
    const std::string Start = std::string("\"") + Name + "\":\"";
    const auto First = Line.find(Start);
    if (First == std::string::npos)
    {
        return {};
    }

    const auto Value = First + Start.size();
    const auto Last = Line.find('"', Value);
    const auto Text = Last == std::string::npos ? std::string() : Line.substr(Value, Last - Value);
    return Is_Plain(Text) ? Text : std::string();
}

} // namespace

Write_Journal::Write_Journal(std::filesystem::path Path) : m_Path(std::move(Path))
{
}

void Write_Journal::Add(const Write_Record& Record) const
{
    const auto Stage = std::find_if(Stage_Names.begin(), Stage_Names.end(),
                                    [&](const auto& Entry) { return Entry.first == Record.Stage; });

    // A New Line First Keeps This Step Apart From A Line That Was Cut Short
    const std::string Line = "\n{" + Field("Time_UTC", Record.Time_UTC) + ',' + Field("Version", Record.Version) + ',' +
                             Field("Operation", Record.Operation) + ',' + Field("Serial", Record.Serial) + ',' +
                             Field("Firmware_SHA256", Record.Firmware_SHA) + ',' + Field("Stage", Stage->second) +
                             "}\n";

    const HANDLE File = CreateFileW(m_Path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (File == INVALID_HANDLE_VALUE)
    {
        throw std::runtime_error("The Firmware Write Record Could Not Be Opened.");
    }

    DWORD Written = 0;
    const bool Saved = WriteFile(File, Line.data(), static_cast<DWORD>(Line.size()), &Written, nullptr) &&
                       Written == Line.size() && FlushFileBuffers(File);
    CloseHandle(File);
    if (!Saved)
    {
        throw std::runtime_error("The Firmware Write Record Could Not Be Saved.");
    }
}

std::vector<Write_Record> Write_Journal::Read() const
{
    std::vector<Write_Record> Records;
    std::ifstream File(m_Path, std::ios::binary);
    for (std::string Line; std::getline(File, Line);)
    {
        if (Line.size() < 2 || Line.front() != '{' || Line.back() != '}')
        {
            continue;
        }

        Write_Record Record;
        Record.Time_UTC = Find_Field(Line, "Time_UTC");
        Record.Version = Find_Field(Line, "Version");
        Record.Operation = Find_Field(Line, "Operation");
        Record.Serial = Find_Field(Line, "Serial");
        Record.Firmware_SHA = Find_Field(Line, "Firmware_SHA256");
        const auto Name = Find_Field(Line, "Stage");
        const auto Stage = std::find_if(Stage_Names.begin(), Stage_Names.end(),
                                        [&](const auto& Entry) { return Name == Entry.second; });
        if (Stage != Stage_Names.end() && !Record.Operation.empty() && !Record.Serial.empty())
        {
            Record.Stage = Stage->first;
            Records.push_back(std::move(Record));
        }
    }

    return Records;
}

std::optional<Write_Record> Write_Journal::Find_Unverified(const std::string& Serial) const
{
    // The Last Step Of Each Meter Decides. A Verified Read Back Also Settles Every Earlier Write
    std::map<std::string, std::optional<Write_Record>> Open;
    for (const auto& Record : Read())
    {
        if (!Serial.empty() && Record.Serial != Serial)
        {
            continue;
        }

        if (Record.Stage == Write_Stage::Verified)
        {
            Open[Record.Serial].reset();
        }
        else if (Record.Stage != Write_Stage::Authorized && Record.Stage != Write_Stage::Not_Written)
        {
            Open[Record.Serial] = Record;
        }
    }

    std::optional<Write_Record> Newest;
    for (const auto& Entry : Open)
    {
        if (Entry.second && (!Newest || Entry.second->Time_UTC > Newest->Time_UTC))
        {
            Newest = Entry.second;
        }
    }

    return Newest;
}

std::wstring Unverified_Text(const Write_Record& Record)
{
    const wchar_t* What = L"The Read Back Did Not Match Or Did Not Finish";
    switch (Record.Stage)
    {
        case Write_Stage::First_Command_Next:
            What = L"The Program Or The PC Stopped During The Write";
            break;

        case Write_Stage::Stopped:
            What = L"The Write Stopped Part Way";
            break;

        case Write_Stage::Sent:
            What = L"Every Write Command Was Accepted, But The Firmware Was Not Read Back";
            break;

        case Write_Stage::Final_Reply_Uncertain:
            What = L"The Last Reply Of The Meter Did Not Arrive";
            break;

        default:
            break;
    }

    // Saved Values Contain Plain Letters Only
    const std::wstring Serial(Record.Serial.begin(), Record.Serial.end());
    const std::wstring Time(Record.Time_UTC.begin(), Record.Time_UTC.end());
    return L"WARNING: The Last Firmware Write Is Not Verified. Meter " + Serial + L", " + Time + L" UTC. " + What +
           L". Do Not Write Again. Start The Meter Normally And Choose CHECK / BACK UP.";
}

} // namespace Elite::Manager
