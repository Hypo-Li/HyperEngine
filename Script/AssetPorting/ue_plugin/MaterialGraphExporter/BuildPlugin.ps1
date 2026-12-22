param(
    [string]$EngineRoot = "C:\Program Files\Epic Games\UE_5.7",
    [string]$PackageDirectory = "C:\Code\MaterialGraphExporter_Package"
)

$ErrorActionPreference = "Stop"
$pluginPath = Join-Path $PSScriptRoot "MaterialGraphExporter.uplugin"
$runUat = Join-Path $EngineRoot "Engine\Build\BatchFiles\RunUAT.bat"

if (-not (Test-Path -LiteralPath $runUat)) {
    throw "RunUAT.bat was not found under EngineRoot: $EngineRoot"
}

if (-not (Test-Path -LiteralPath $pluginPath)) {
    throw "Plugin descriptor was not found: $pluginPath"
}

& $runUat BuildPlugin `
    "-Plugin=$pluginPath" `
    "-Package=$PackageDirectory" `
    -TargetPlatforms=Win64 `
    -Rocket

if ($LASTEXITCODE -ne 0) {
    throw "BuildPlugin failed with exit code $LASTEXITCODE."
}

Write-Host "Packaged plugin: $PackageDirectory"

