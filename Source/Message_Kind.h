// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Message_Kind.h
// Description: Sorts Operator Messages By Meaning, With One Color For Each
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#pragma once

#include <cstdint>
#include <string>

namespace Elite::Manager
{

/// <summary>What A Message Means To The Operator</summary>
enum class Message_Kind
{
    Normal,
    Good,
    Busy,
    Warning,
    Error
};

/// <summary>Finds The Meaning From The Words In A Message. It Only Chooses A Color, Never An Action</summary>
Message_Kind Classify_Message(const std::wstring& Message);

/// <summary>Text Color As A Windows COLORREF, Readable On A White Or Light Gray Background</summary>
std::uint32_t Message_Color(Message_Kind Kind);

/// <summary>
/// Starts Each Plain Word With A Capital For The Screen And The Log. File Names, Paths, Codes And Units Stay The Same.
/// Saved Reports Keep Their Original Words, Because The Program Reads Them Back
/// </summary>
std::wstring Title_Text(const std::wstring& Message);

} // namespace Elite::Manager
