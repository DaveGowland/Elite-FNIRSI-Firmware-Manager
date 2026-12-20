// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Structured_Log.cpp
// Description: Session Log Lines For Spreadsheets And Other Programs
//
// Revision History:
// 2026-12-19 - Initial Version
//
// =====================================================

#include "Structured_Log.h"

#include <string_view>

namespace Elite::Manager
{

namespace
{

/// <summary>Quotes Text And Keeps A Spreadsheet From Reading It As A Formula</summary>
std::string Quoted(std::string_view Text)
{
    std::string Result = "\"";
    if (!Text.empty() && std::string_view("=+-@\t\r").find(Text.front()) != std::string_view::npos)
    {
        Result += '\'';
    }

    for (const char Letter : Text)
    {
        Result += Letter;
        if (Letter == '"')
        {
            Result += Letter;
        }
    }

    return Result + "\"";
}

} // namespace

std::string Structured_Log_Header()
{
    return "Time_UTC,Time_Local,Version,Session,Serial,Severity,Message\n";
}

std::string Structured_Log_Line(const Log_Event& Event)
{
    return Event.Time_UTC + ',' + Event.Time_Local + ',' + Event.Version + ',' + Quoted(Event.Session) + ',' +
           Quoted(Event.Serial) + ',' + Event.Severity + ',' + Quoted(Event.Message) + '\n';
}

} // namespace Elite::Manager
