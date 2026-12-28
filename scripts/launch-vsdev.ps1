param([ValidateSet("x64", "x86")][string]$Arch = "x64")

# Locate the installed C++ toolchain without assuming a Visual Studio edition.
$installer = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer'
$vswhere = Join-Path $installer 'vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw "Install Visual Studio with the desktop C++ workload." }
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw "Visual Studio C++ tools not found." }
if (($env:Path -split ';') -notcontains $installer) { $env:Path = "$installer;$env:Path" }
$devShell = Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1'
$targetArch = if ($Arch -eq "x86") { "x86" } else { "amd64" }
& $devShell -Arch $targetArch -HostArch amd64 -SkipAutomaticLocation
