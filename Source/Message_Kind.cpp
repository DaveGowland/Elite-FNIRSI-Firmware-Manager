// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Message_Kind.cpp
// Description: Sorts Operator Messages By Meaning, With One Color For Each
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#include "Message_Kind.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <initializer_list>

namespace Elite::Manager
{

namespace
{

constexpr std::uint32_t Color_Value(std::uint32_t Red, std::uint32_t Green, std::uint32_t Blue)
{
    return Red | Green << 8 | Blue << 16;
}

bool Contains_Any(const std::wstring& Text, std::initializer_list<const wchar_t*> Words)
{
    return std::any_of(Words.begin(), Words.end(),
                       [&](const wchar_t* Word) { return Text.find(Word) != std::wstring::npos; });
}

} // namespace

Message_Kind Classify_Message(const std::wstring& Message)
{
    std::wstring Text = Message;
    std::transform(Text.begin(), Text.end(), Text.begin(),
                   [](wchar_t Character) { return static_cast<wchar_t>(std::towupper(Character)); });

    // The Most Serious Meaning Always Wins
    if (Contains_Any(Text, {L"STOP:", L"STOPPED", L"FAIL", L"REJECTED", L"EXCEPTION", L"DOES NOT MATCH", L"COULD NOT",
                            L"MISMATCH"}))
    {
        return Message_Kind::Error;
    }

    if (Contains_Any(Text, {L"WARNING", L"DO NOT", L"DID NOT", L"NOT VERIFIED", L"NOT COMPLETE", L"INCOMPLETE", L"BUSY",
                            L"UNAVAILABLE", L"UNCERTAIN", L"DIFFERS", L"CONFLICT", L"CANCELLED"}))
    {
        return Message_Kind::Warning;
    }

    if (Contains_Any(Text, {L"PASS", L"VERIFIED", L"COMPLETE", L"MATCH", L"SUCCESS", L"READY"}))
    {
        return Message_Kind::Good;
    }

    return Contains_Any(Text, {L"WAITING", L"STEP ", L"READING", L"CREATING"}) ? Message_Kind::Busy
                                                                               : Message_Kind::Normal;
}

std::uint32_t Message_Color(Message_Kind Kind)
{
    switch (Kind)
    {
        case Message_Kind::Good:
            return Color_Value(0, 112, 60);
        case Message_Kind::Busy:
            return Color_Value(0, 84, 150);
        case Message_Kind::Warning:
            return Color_Value(156, 88, 0);
        case Message_Kind::Error:
            return Color_Value(184, 20, 36);
        default:
            return Color_Value(24, 32, 42);
    }
}

std::wstring Title_Text(const std::wstring& Message)
{
    std::wstring Result = Message;
    std::size_t Start = 0;
    while (Start < Result.size())
    {
        const std::size_t End = std::min(Result.find_first_of(L" \t\r\n", Start), Result.size());

        // Look Past Opening Marks Such As ( And At Closing Marks Such As . Or ;
        std::size_t First = Start;
        while (First < End && std::wcschr(L"(\"'", Result[First]))
        {
            ++First;
        }

        std::size_t Last = End;
        while (Last > First && std::wcschr(L".,;:!?)\"'", Result[Last - 1]))
        {
            --Last;
        }

        // Only Letters, With - Or / Between Words. Anything Else Is A Name, A Path Or A Code
        const bool Plain = std::all_of(Result.begin() + First, Result.begin() + Last,
                                       [](wchar_t Character)
                                       {
                                           return (Character >= L'a' && Character <= L'z') || Character == L'-' ||
                                                  Character == L'/' || Character == L'\'';
                                       });
        const std::wstring Word = Result.substr(First, Last - First);
        if (Plain && First < Last && Word != L"s" && Word != L"ms")
        {
            for (std::size_t Index = First; Index < Last; ++Index)
            {
                const bool Word_Start = Index == First || Result[Index - 1] == L'/';
                if (Word_Start)
                {
                    Result[Index] = static_cast<wchar_t>(std::towupper(Result[Index]));
                }
            }
        }

        Start = End + 1;
    }

    return Result;
}

} // namespace Elite::Manager
