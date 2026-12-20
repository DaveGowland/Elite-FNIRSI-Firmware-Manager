// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Structured_Log.h
// Description: Session Log Lines For Spreadsheets And Other Programs
//
// Revision History:
// 2026-12-19 - Initial Version
//
// =====================================================

#pragma once

#include <string>

namespace Elite::Manager
{

/// <summary>One Event Of A Session</summary>
struct Log_Event
{
    std::string Time_UTC;
    std::string Time_Local;
    std::string Version;
    std::string Session;
    std::string Serial;
    std::string Severity;
    std::string Message;
};

/// <summary>Column Names, Ending With A New Line</summary>
std::string Structured_Log_Header();

/// <summary>One CSV Line, Ending With A New Line. Text Is Quoted, So A Message Can Never Break The Columns</summary>
std::string Structured_Log_Line(const Log_Event& Event);

} // namespace Elite::Manager
