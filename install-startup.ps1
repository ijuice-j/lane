# Adds Lane to Windows Startup (runs at every sign-in). Run with -Remove to take it out again.
param([switch]$Remove)
$startup = [Environment]::GetFolderPath('Startup')
$lnk = Join-Path $startup 'Lane.lnk'
if ($Remove) {
  if (Test-Path $lnk) { Remove-Item $lnk; "Removed $lnk" } else { "Not in Startup." }
  return
}
$exe = Join-Path $PSScriptRoot 'Lane.exe'
$sh = New-Object -ComObject WScript.Shell
$s = $sh.CreateShortcut($lnk)
$s.TargetPath = $exe
$s.WorkingDirectory = $PSScriptRoot
$s.IconLocation = "$exe,0"
$s.Description = 'Lane: Spotify dimming, phone call remote and phone mic'
$s.Save()
"Added $lnk"
