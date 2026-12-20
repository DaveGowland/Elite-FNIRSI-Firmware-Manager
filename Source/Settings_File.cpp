// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Settings_File.cpp
// Description: Strict JSON Reading And Safe File Replacement For Application Settings
//
// Revision History:
// 2026-12-18 - Initial Version, Replaces The INI Settings File
// 2026-12-18 - Added Decimal Numbers
//
// =====================================================

#define NOMINMAX
#include <windows.h>

#include "Settings_File.h"

#include <charconv>
#include <cmath>
#include <cwchar>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace Elite::Settings
{

namespace
{

namespace fs = std::filesystem;

constexpr wchar_t Version_Name[] = L"Settings_Version";

/// <summary>Convert Windows Text To UTF-8 For The File</summary>
std::string To_UTF8(const std::wstring& Text)
{
    if (Text.empty())
    {
        return {};
    }

    const int Text_Length = static_cast<int>(Text.size());
    const int Byte_Count =
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Text.data(), Text_Length, nullptr, 0, nullptr, nullptr);

    if (Byte_Count <= 0)
    {
        throw std::runtime_error("Settings Text Is Not Valid Unicode");
    }

    std::string Result(static_cast<std::size_t>(Byte_Count), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, Text.data(), Text_Length, Result.data(), Byte_Count, nullptr,
                        nullptr);
    return Result;
}

/// <summary>Convert UTF-8 From The File To Windows Text</summary>
std::wstring From_UTF8(const std::string& Bytes)
{
    if (Bytes.empty())
    {
        return {};
    }

    const int Byte_Count = static_cast<int>(Bytes.size());
    const int Text_Length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Bytes.data(), Byte_Count, nullptr, 0);

    if (Text_Length <= 0)
    {
        throw std::runtime_error("Settings File Is Not Valid UTF-8");
    }

    std::wstring Result(static_cast<std::size_t>(Text_Length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, Bytes.data(), Byte_Count, Result.data(), Text_Length);
    return Result;
}

/// <summary>Add JSON Quotes And Escapes, Needed For Every Windows Path</summary>
std::wstring JSON_Quote(const std::wstring& Text)
{
    std::wstring Result = L"\"";

    for (const wchar_t Character : Text)
    {
        if (Character == L'"' || Character == L'\\')
        {
            Result += L'\\';
            Result += Character;
        }
        else if (Character < 0x20)
        {
            wchar_t Escape[7]{};
            swprintf_s(Escape, L"\\u%04x", static_cast<unsigned>(Character));
            Result += Escape;
        }
        else
        {
            Result += Character;
        }
    }

    return Result + L"\"";
}

/// <summary>Write The Shortest Decimal That Reads Back As Exactly The Same Number</summary>
std::wstring Decimal_Text(double Value)
{
    // JSON Cannot Hold Infinity Or An Undefined Number
    if (!std::isfinite(Value))
    {
        throw std::runtime_error("Setting Is Not A Finite Number");
    }

    char Buffer[64]{};
    const auto Result = std::to_chars(Buffer, Buffer + sizeof(Buffer), Value);
    return std::wstring(Buffer, Result.ptr);
}

/// <summary>Reads Only The Simple Group And Value Layout Used By These Settings</summary>
class JSON_Reader
{
  public:
    explicit JSON_Reader(const std::wstring& Text) : m_Text(Text)
    {
    }

    std::map<std::wstring, Setting_Group> Read_File()
    {
        std::map<std::wstring, Setting_Group> Groups;
        bool Version_Found = false;

        Read_Object(
            [&](const std::wstring& Name)
            {
                if (Name == Version_Name)
                {
                    // A Newer Layout Must Not Be Guessed At
                    const Setting_Value Version = Read_Value();
                    const auto* Number = std::get_if<std::int64_t>(&Version);
                    Version_Found = Number && *Number == Current_Version;
                    return;
                }

                Setting_Group Group;
                Read_Object(
                    [&](const std::wstring& Setting_Name)
                    {
                        if (!Group.emplace(Setting_Name, Read_Value()).second)
                        {
                            Fail();
                        }
                    });

                if (!Groups.emplace(Name, std::move(Group)).second)
                {
                    Fail();
                }
            });

        Skip_Space();
        if (m_Position != m_Text.size() || !Version_Found)
        {
            Fail();
        }

        return Groups;
    }

  private:
    [[noreturn]] static void Fail()
    {
        throw std::runtime_error("Settings File Is Damaged Or Not Supported");
    }

    void Skip_Space()
    {
        while (m_Position < m_Text.size() && wcschr(L" \t\r\n", m_Text[m_Position]) && m_Text[m_Position] != L'\0')
        {
            ++m_Position;
        }
    }

    bool Accept(const std::wstring& Expected)
    {
        Skip_Space();
        if (m_Text.compare(m_Position, Expected.size(), Expected) != 0)
        {
            return false;
        }

        m_Position += Expected.size();
        return true;
    }

    wchar_t Next()
    {
        if (m_Position >= m_Text.size())
        {
            Fail();
        }

        return m_Text[m_Position++];
    }

    template <class Member_Reader> void Read_Object(Member_Reader Read_Member)
    {
        if (!Accept(L"{"))
        {
            Fail();
        }

        if (Accept(L"}"))
        {
            return;
        }

        do
        {
            const std::wstring Name = Read_Text();
            if (!Accept(L":"))
            {
                Fail();
            }

            Read_Member(Name);
        } while (Accept(L","));

        if (!Accept(L"}"))
        {
            Fail();
        }
    }

    Setting_Value Read_Value()
    {
        Skip_Space();

        if (m_Position < m_Text.size() && m_Text[m_Position] == L'"')
        {
            return Read_Text();
        }

        if (Accept(L"true"))
        {
            return true;
        }

        if (Accept(L"false"))
        {
            return false;
        }

        return Read_Number();
    }

    /// <summary>Move Past Digits And Return How Many Were Found</summary>
    std::size_t Skip_Digits()
    {
        const std::size_t Start = m_Position;

        while (m_Position < m_Text.size() && m_Text[m_Position] >= L'0' && m_Text[m_Position] <= L'9')
        {
            ++m_Position;
        }

        return m_Position - Start;
    }

    bool Accept_Character(const wchar_t* Choices)
    {
        if (m_Position >= m_Text.size() || m_Text[m_Position] == L'\0' || !wcschr(Choices, m_Text[m_Position]))
        {
            return false;
        }

        ++m_Position;
        return true;
    }

    Setting_Value Read_Number()
    {
        const std::size_t Start = m_Position;
        Accept_Character(L"-");

        const std::size_t First_Digit = m_Position;
        const std::size_t Digit_Count = Skip_Digits();
        if (Digit_Count == 0 || (Digit_Count > 1 && m_Text[First_Digit] == L'0'))
        {
            Fail();
        }

        bool Is_Decimal = false;
        if (Accept_Character(L"."))
        {
            Is_Decimal = true;
            if (Skip_Digits() == 0)
            {
                Fail();
            }
        }

        if (Accept_Character(L"eE"))
        {
            Is_Decimal = true;
            Accept_Character(L"+-");
            if (Skip_Digits() == 0)
            {
                Fail();
            }
        }

        // The Number Holds Only Plain Digits And Symbols At This Point
        std::string Number;
        for (std::size_t Index = Start; Index < m_Position; ++Index)
        {
            Number += static_cast<char>(m_Text[Index]);
        }

        if (Is_Decimal)
        {
            // This Conversion Ignores Regional Settings, So A Decimal Point Is Always A Point
            double Value = 0;
            if (std::from_chars(Number.data(), Number.data() + Number.size(), Value).ec != std::errc())
            {
                Fail();
            }

            return Value;
        }

        std::int64_t Value = 0;
        if (std::from_chars(Number.data(), Number.data() + Number.size(), Value).ec != std::errc())
        {
            Fail();
        }

        return Value;
    }

    std::wstring Read_Text()
    {
        if (!Accept(L"\""))
        {
            Fail();
        }

        std::wstring Result;
        for (wchar_t Character = Next(); Character != L'"'; Character = Next())
        {
            if (Character < 0x20)
            {
                Fail();
            }

            Result += Character == L'\\' ? Read_Escape() : Character;
        }

        return Result;
    }

    wchar_t Read_Escape()
    {
        const wchar_t Code = Next();
        switch (Code)
        {
            case L'"':
            case L'\\':
            case L'/':
                return Code;
            case L'b':
                return L'\b';
            case L'f':
                return L'\f';
            case L'n':
                return L'\n';
            case L'r':
                return L'\r';
            case L't':
                return L'\t';
            case L'u':
                return Read_Unicode_Escape();
            default:
                Fail();
        }
    }

    wchar_t Read_Unicode_Escape()
    {
        unsigned Value = 0;

        for (int Index = 0; Index < 4; ++Index)
        {
            const wchar_t Digit = Next();
            Value <<= 4;

            if (Digit >= L'0' && Digit <= L'9')
            {
                Value += static_cast<unsigned>(Digit - L'0');
            }
            else if (Digit >= L'a' && Digit <= L'f')
            {
                Value += static_cast<unsigned>(Digit - L'a' + 10);
            }
            else if (Digit >= L'A' && Digit <= L'F')
            {
                Value += static_cast<unsigned>(Digit - L'A' + 10);
            }
            else
            {
                Fail();
            }
        }

        return static_cast<wchar_t>(Value);
    }

    const std::wstring& m_Text;
    std::size_t m_Position = 0;
};

/// <summary>Build A New Dated File Name Beside The Settings File</summary>
fs::path Damaged_Copy_Path(const fs::path& File_Path)
{
    SYSTEMTIME Time{};
    GetLocalTime(&Time);

    wchar_t Stamp[32]{};
    swprintf_s(Stamp, L"%04u-%02u-%02u_%02u-%02u-%02u-%03u", Time.wYear, Time.wMonth, Time.wDay, Time.wHour,
               Time.wMinute, Time.wSecond, Time.wMilliseconds);

    return File_Path.parent_path() / (std::wstring(Stamp) + L" - Damaged " + File_Path.filename().wstring());
}

} // namespace

Load_Result Settings_File::Load(const fs::path& File_Path)
{
    m_File_Path = File_Path;
    m_Damaged_Copy.clear();
    m_Groups.clear();
    m_Save_Allowed = true;

    std::error_code Error;
    const auto Status = fs::status(File_Path, Error);
    if (Status.type() == fs::file_type::not_found)
    {
        return Load_Result::Missing;
    }

    try
    {
        if (fs::file_size(File_Path) > Maximum_File_Bytes)
        {
            throw std::runtime_error("Settings File Is Too Large");
        }

        std::ifstream Input(File_Path, std::ios::binary);
        if (!Input)
        {
            throw std::runtime_error("Settings File Could Not Be Opened");
        }

        std::string Bytes{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};

        // Some Text Editors Add A Byte Order Mark When Saving
        if (Bytes.compare(0, 3, "\xEF\xBB\xBF") == 0)
        {
            Bytes.erase(0, 3);
        }

        const std::wstring Text = From_UTF8(Bytes);
        m_Groups = JSON_Reader(Text).Read_File();
        return Load_Result::Loaded;
    }
    catch (const std::exception&)
    {
        // Keep The Original Before A Later Save Replaces It
        const fs::path Copy = Damaged_Copy_Path(File_Path);
        m_Save_Allowed = fs::copy_file(File_Path, Copy, Error) && !Error;

        if (m_Save_Allowed)
        {
            m_Damaged_Copy = Copy;
        }

        return Load_Result::Invalid;
    }
}

bool Settings_File::Save() noexcept
{
    if (!m_Save_Allowed || m_File_Path.empty())
    {
        return false;
    }

    try
    {
        std::wstring Text = L"{\r\n    " + JSON_Quote(Version_Name) + L": " + std::to_wstring(Current_Version);

        for (const auto& [Group_Name, Group] : m_Groups)
        {
            Text += L",\r\n    " + JSON_Quote(Group_Name) + L": {";
            const wchar_t* Separator = L"\r\n";

            for (const auto& [Name, Value] : Group)
            {
                Text += Separator;
                Text += L"        " + JSON_Quote(Name) + L": ";
                Separator = L",\r\n";

                if (const auto* Text_Value = std::get_if<std::wstring>(&Value))
                {
                    Text += JSON_Quote(*Text_Value);
                }
                else if (const auto* Number = std::get_if<std::int64_t>(&Value))
                {
                    Text += std::to_wstring(*Number);
                }
                else if (const auto* Decimal = std::get_if<double>(&Value))
                {
                    Text += Decimal_Text(*Decimal);
                }
                else
                {
                    Text += std::get<bool>(Value) ? L"true" : L"false";
                }
            }

            Text += L"\r\n    }";
        }

        const std::string Bytes = To_UTF8(Text + L"\r\n}\r\n");
        fs::path Temporary_Path = m_File_Path;
        Temporary_Path += L".tmp";

        {
            std::ofstream Output(Temporary_Path, std::ios::binary | std::ios::trunc);
            Output.write(Bytes.data(), static_cast<std::streamsize>(Bytes.size()));
            Output.close();

            if (!Output)
            {
                return false;
            }
        }

        return MoveFileExW(Temporary_Path.c_str(), m_File_Path.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    }
    catch (...)
    {
        // Losing A Preference Must Never Interrupt A Firmware Or Recording Operation
        return false;
    }
}

bool Settings_File::Import_INI_Text(const fs::path& INI_Path, const wchar_t* INI_Section, const wchar_t* INI_Key,
                                    const std::wstring& Group, const std::wstring& Name)
{
    std::vector<wchar_t> Buffer(32768);
    const DWORD Length = GetPrivateProfileStringW(INI_Section, INI_Key, L"", Buffer.data(),
                                                  static_cast<DWORD>(Buffer.size()), INI_Path.c_str());

    if (Length == 0)
    {
        return false;
    }

    Set(Group, Name, std::wstring(Buffer.data(), Length));
    return true;
}

const Setting_Value* Settings_File::Find(const std::wstring& Group, const std::wstring& Name) const
{
    const auto Found_Group = m_Groups.find(Group);
    if (Found_Group == m_Groups.end())
    {
        return nullptr;
    }

    const auto Found_Value = Found_Group->second.find(Name);
    return Found_Value == Found_Group->second.end() ? nullptr : &Found_Value->second;
}

std::wstring Settings_File::Get_Text(const std::wstring& Group, const std::wstring& Name,
                                     const std::wstring& Default) const
{
    const Setting_Value* Value = Find(Group, Name);
    const auto* Text = Value ? std::get_if<std::wstring>(Value) : nullptr;
    return Text ? *Text : Default;
}

std::int64_t Settings_File::Get_Number(const std::wstring& Group, const std::wstring& Name, std::int64_t Default) const
{
    const Setting_Value* Value = Find(Group, Name);
    const auto* Number = Value ? std::get_if<std::int64_t>(Value) : nullptr;
    return Number ? *Number : Default;
}

double Settings_File::Get_Decimal(const std::wstring& Group, const std::wstring& Name, double Default) const
{
    const Setting_Value* Value = Find(Group, Name);

    if (const auto* Decimal = Value ? std::get_if<double>(Value) : nullptr)
    {
        return *Decimal;
    }

    // A Decimal Setting Such As 10.0 Is Stored As 10
    const auto* Number = Value ? std::get_if<std::int64_t>(Value) : nullptr;
    return Number ? static_cast<double>(*Number) : Default;
}

bool Settings_File::Get_Switch(const std::wstring& Group, const std::wstring& Name, bool Default) const
{
    const Setting_Value* Value = Find(Group, Name);
    const auto* Switch = Value ? std::get_if<bool>(Value) : nullptr;
    return Switch ? *Switch : Default;
}

void Settings_File::Set(const std::wstring& Group, const std::wstring& Name, Setting_Value Value)
{
    m_Groups[Group][Name] = std::move(Value);
}

const fs::path& Settings_File::Damaged_Copy() const
{
    return m_Damaged_Copy;
}

} // namespace Elite::Settings
