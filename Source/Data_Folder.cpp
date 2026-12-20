// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Data_Folder.cpp
// Description: Where An Installed Program Keeps Its Files
//
// Revision History:
// 2026-12-19 - Initial Version, For Programs Installed With The Elite FNIRSI Installer
//
// =====================================================

#define NOMINMAX
#include <windows.h>

#include <shlobj.h>

#include "Data_Folder.h"

#include "Settings_File.h"

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

namespace Elite::Manager
{

std::optional<std::filesystem::path> Installed_Data_Folder(const std::filesystem::path& Executable_Folder,
                                                           const std::wstring& Program_Name)
{
    const auto Record = Executable_Folder.parent_path() / L"Installed.json";
    std::error_code Error;
    if (!std::filesystem::is_regular_file(Record, Error))
    {
        return std::nullopt;
    }

    Elite::Settings::Settings_File File;
    File.Load(Record);
    std::filesystem::path Data = File.Get_Text(L"Paths", L"Data_Folder");
    if (Data.is_absolute())
    {
        return Data / Program_Name;
    }

    // No Folder Was Chosen, So Every Windows User Gets A Folder In Their Own Documents
    PWSTR Documents = nullptr;
    const HRESULT Result = SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &Documents);
    if (FAILED(Result))
    {
        CoTaskMemFree(Documents);
        throw std::runtime_error("Cannot Find The Windows Documents Folder");
    }

    Data = std::filesystem::path(Documents) / L"Elite_FNIRSI";
    CoTaskMemFree(Documents);
    return Data / Program_Name;
}

} // namespace Elite::Manager
