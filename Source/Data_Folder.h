// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Data_Folder.h
// Description: Where An Installed Program Keeps Its Files
//
// Revision History:
// 2026-12-19 - Initial Version, For Programs Installed With The Elite FNIRSI Installer
//
// =====================================================

#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace Elite::Manager
{

/// <summary>Reads Installed.json, Which The Installer Puts In The Folder Above The Program</summary>
/// <param name="Executable_Folder">Folder Of The Running Program</param>
/// <param name="Program_Name">Folder Name Of This Program, Such As Elite_FNIRSI_Firmware_Manager</param>
/// <returns>The Folder For Logs, Settings And Recordings, Or Nothing For A Copy That Was Not Installed</returns>
std::optional<std::filesystem::path> Installed_Data_Folder(const std::filesystem::path& Executable_Folder,
                                                           const std::wstring& Program_Name);

} // namespace Elite::Manager
