[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [string]$Root = (Join-Path $PSScriptRoot '..'),
    [switch]$DryRun,
    [switch]$Quiet
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Get-GitProjectFiles {
    param([string]$RepositoryRoot)

    $startInfo = New-Object System.Diagnostics.ProcessStartInfo
    $startInfo.FileName = 'git'
    $startInfo.Arguments = '-C "{0}" ls-files --cached --others --exclude-standard -z' -f $RepositoryRoot
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true

    $process = [System.Diagnostics.Process]::Start($startInfo)
    $stdout = $process.StandardOutput.ReadToEnd()
    $stderr = $process.StandardError.ReadToEnd()
    $process.WaitForExit()

    if ($process.ExitCode -ne 0) {
        throw "git ls-files failed: $stderr"
    }

    return $stdout.Split([char]0, [System.StringSplitOptions]::RemoveEmptyEntries)
}

function Get-TextEncodingKind {
    param([byte[]]$Bytes)

    if ($Bytes.Length -ge 4) {
        if ($Bytes[0] -eq 0x00 -and $Bytes[1] -eq 0x00 -and
            $Bytes[2] -eq 0xFE -and $Bytes[3] -eq 0xFF) {
            return 'Utf32BE'
        }

        if ($Bytes[0] -eq 0xFF -and $Bytes[1] -eq 0xFE -and
            $Bytes[2] -eq 0x00 -and $Bytes[3] -eq 0x00) {
            return 'Utf32LE'
        }
    }

    if ($Bytes.Length -ge 2) {
        if ($Bytes[0] -eq 0xFE -and $Bytes[1] -eq 0xFF) {
            return 'Utf16BE'
        }

        if ($Bytes[0] -eq 0xFF -and $Bytes[1] -eq 0xFE) {
            return 'Utf16LE'
        }
    }

    # Match Git's default binary heuristic for text=auto: a NUL byte in the
    # beginning of a non-BOM file means it should not be rewritten.
    $probeLength = [Math]::Min($Bytes.Length, 8000)
    for ($index = 0; $index -lt $probeLength; ++$index) {
        if ($Bytes[$index] -eq 0) {
            return 'Binary'
        }
    }

    # UTF-8, ANSI and other single-byte-compatible text encodings all use
    # 0A for LF, so their original encoding can be preserved byte-for-byte.
    return 'SingleByte'
}

function Convert-SingleByteLineEndings {
    param([byte[]]$Bytes)

    $bareLfCount = 0
    for ($index = 0; $index -lt $Bytes.Length; ++$index) {
        if ($Bytes[$index] -eq 0x0A -and
            ($index -eq 0 -or $Bytes[$index - 1] -ne 0x0D)) {
            ++$bareLfCount
        }
    }

    if ($bareLfCount -eq 0) {
        return $null
    }

    $result = New-Object byte[] ($Bytes.Length + $bareLfCount)
    $destination = 0
    for ($index = 0; $index -lt $Bytes.Length; ++$index) {
        if ($Bytes[$index] -eq 0x0A -and
            ($index -eq 0 -or $Bytes[$index - 1] -ne 0x0D)) {
            $result[$destination++] = 0x0D
        }

        $result[$destination++] = $Bytes[$index]
    }

    return ,$result
}

function Convert-FixedWidthLineEndings {
    param(
        [byte[]]$Bytes,
        [int]$BomLength,
        [int]$CodeUnitWidth,
        [byte[]]$LfCodeUnit,
        [byte[]]$CrCodeUnit
    )

    $bareLfCount = 0
    for ($offset = $BomLength; $offset + $CodeUnitWidth -le $Bytes.Length; $offset += $CodeUnitWidth) {
        $isLf = $true
        for ($byteIndex = 0; $byteIndex -lt $CodeUnitWidth; ++$byteIndex) {
            if ($Bytes[$offset + $byteIndex] -ne $LfCodeUnit[$byteIndex]) {
                $isLf = $false
                break
            }
        }

        if (-not $isLf) {
            continue
        }

        $isPrecededByCr = $offset -ge ($BomLength + $CodeUnitWidth)
        if ($isPrecededByCr) {
            for ($byteIndex = 0; $byteIndex -lt $CodeUnitWidth; ++$byteIndex) {
                if ($Bytes[$offset - $CodeUnitWidth + $byteIndex] -ne $CrCodeUnit[$byteIndex]) {
                    $isPrecededByCr = $false
                    break
                }
            }
        }

        if (-not $isPrecededByCr) {
            ++$bareLfCount
        }
    }

    if ($bareLfCount -eq 0) {
        return $null
    }

    $result = New-Object byte[] ($Bytes.Length + $bareLfCount * $CodeUnitWidth)
    [Array]::Copy($Bytes, 0, $result, 0, $BomLength)
    $destination = $BomLength

    for ($offset = $BomLength; $offset -lt $Bytes.Length; $offset += $CodeUnitWidth) {
        $remaining = [Math]::Min($CodeUnitWidth, $Bytes.Length - $offset)
        $isLf = $remaining -eq $CodeUnitWidth
        if ($isLf) {
            for ($byteIndex = 0; $byteIndex -lt $CodeUnitWidth; ++$byteIndex) {
                if ($Bytes[$offset + $byteIndex] -ne $LfCodeUnit[$byteIndex]) {
                    $isLf = $false
                    break
                }
            }
        }

        $isPrecededByCr = $isLf -and $offset -ge ($BomLength + $CodeUnitWidth)
        if ($isPrecededByCr) {
            for ($byteIndex = 0; $byteIndex -lt $CodeUnitWidth; ++$byteIndex) {
                if ($Bytes[$offset - $CodeUnitWidth + $byteIndex] -ne $CrCodeUnit[$byteIndex]) {
                    $isPrecededByCr = $false
                    break
                }
            }
        }

        if ($isLf -and -not $isPrecededByCr) {
            [Array]::Copy($CrCodeUnit, 0, $result, $destination, $CodeUnitWidth)
            $destination += $CodeUnitWidth
        }

        [Array]::Copy($Bytes, $offset, $result, $destination, $remaining)
        $destination += $remaining
    }

    return ,$result
}

function Convert-LineEndings {
    param(
        [byte[]]$Bytes,
        [string]$EncodingKind
    )

    switch ($EncodingKind) {
        'SingleByte' {
            return Convert-SingleByteLineEndings $Bytes
        }
        'Utf16LE' {
            return Convert-FixedWidthLineEndings $Bytes 2 2 ([byte[]](0x0A, 0x00)) ([byte[]](0x0D, 0x00))
        }
        'Utf16BE' {
            return Convert-FixedWidthLineEndings $Bytes 2 2 ([byte[]](0x00, 0x0A)) ([byte[]](0x00, 0x0D))
        }
        'Utf32LE' {
            return Convert-FixedWidthLineEndings $Bytes 4 4 ([byte[]](0x0A, 0x00, 0x00, 0x00)) ([byte[]](0x0D, 0x00, 0x00, 0x00))
        }
        'Utf32BE' {
            return Convert-FixedWidthLineEndings $Bytes 4 4 ([byte[]](0x00, 0x00, 0x00, 0x0A)) ([byte[]](0x00, 0x00, 0x00, 0x0D))
        }
        default {
            return $null
        }
    }
}

$repositoryRoot = [System.IO.Path]::GetFullPath((Resolve-Path -LiteralPath $Root).Path)
$repositoryPrefix = $repositoryRoot.TrimEnd(
    [System.IO.Path]::DirectorySeparatorChar,
    [System.IO.Path]::AltDirectorySeparatorChar
) + [System.IO.Path]::DirectorySeparatorChar

$convertedCount = 0
$unchangedCount = 0
$binaryCount = 0
$skippedCount = 0

foreach ($relativePath in Get-GitProjectFiles $repositoryRoot) {
    $fullPath = [System.IO.Path]::GetFullPath((Join-Path $repositoryRoot $relativePath))
    if (-not $fullPath.StartsWith($repositoryPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        ++$skippedCount
        continue
    }

    if (-not [System.IO.File]::Exists($fullPath)) {
        ++$skippedCount
        continue
    }

    $item = Get-Item -LiteralPath $fullPath
    if (($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
        ++$skippedCount
        continue
    }

    $bytes = [System.IO.File]::ReadAllBytes($fullPath)
    $encodingKind = Get-TextEncodingKind $bytes
    if ($encodingKind -eq 'Binary') {
        ++$binaryCount
        continue
    }

    [byte[]]$convertedBytes = Convert-LineEndings $bytes $encodingKind
    if ($null -eq $convertedBytes) {
        ++$unchangedCount
        continue
    }

    ++$convertedCount
    if (-not $Quiet) {
        $verb = if ($DryRun) { 'Would convert' } else { 'Converting' }
        Write-Host "$verb $relativePath"
    }

    if (-not $DryRun -and $PSCmdlet.ShouldProcess($fullPath, 'Convert LF line endings to CRLF')) {
        [System.IO.File]::WriteAllBytes($fullPath, $convertedBytes)
    }
}

$mode = if ($DryRun) { 'Dry run complete' } else { 'Conversion complete' }
Write-Host "$mode. Converted: $convertedCount; unchanged: $unchangedCount; binary: $binaryCount; skipped: $skippedCount."
