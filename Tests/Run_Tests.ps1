# Builds And Runs Every Test. Open A Developer PowerShell For Visual Studio, Then: .\Tests\Run_Tests.ps1
$Root = Split-Path $PSScriptRoot
$Output = Join-Path $Root 'Build\Tests'
New-Item -ItemType Directory -Force $Output | Out-Null
$Tests = [ordered]@{
    Core_Tests = 'IAP_Image', 'Instrument_Device', 'HID_Readback', 'Guided_Support'
    Settings_File_Tests = 'Settings_File'
    Session_Name_Tests = 'Session_Name'
    Message_Kind_Tests = 'Message_Kind'
    Write_Journal_Tests = 'Write_Journal', 'Structured_Log'
}
$Failed = 0
Push-Location $Output
foreach ($Name in $Tests.Keys)
{
    $Files = @("$Root\Tests\$Name.cpp") + ($Tests[$Name] | ForEach-Object { "$Root\Source\$_.cpp" })
    $Folder = Join-Path $Output ($Name + '_' + [guid]::NewGuid().ToString('N').Substring(0, 6))
    $Text = cl /nologo /std:c++17 /EHsc /utf-8 /W4 /MT /DUNICODE /D_UNICODE "/I$Root\Source" "/I$Root\Tests\Example_Meter" "/Fe:$Name.exe" @Files setupapi.lib cfgmgr32.lib shell32.lib ole32.lib bcrypt.lib hid.lib uuid.lib user32.lib advapi32.lib
    if ($LASTEXITCODE) { $Text; $Failed++; continue }
    [string[]]$Arguments = if ($Name -in 'Core_Tests', 'Settings_File_Tests', 'Write_Journal_Tests') { @($Folder) } else { @() }
    $Result = & ".\$Name.exe" @Arguments
    if ($LASTEXITCODE) { $Failed++ }
    "$Name exit $LASTEXITCODE | $($Result | Select-Object -Last 1)"
}
Pop-Location
exit $Failed
