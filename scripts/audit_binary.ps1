param(
    [Parameter(Mandatory = $false)]
    [string]$BinaryPath = "build/keepalive.exe",
    [Parameter(Mandatory = $false)]
    [string]$WorkloadObjPath = "",
    [Parameter(Mandatory = $false)]
    [int]$MaxSizeMB = 5
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $BinaryPath)) {
    Write-Error "[FAIL] Binary not found: $BinaryPath"
    exit 1
}

$item = Get-Item -LiteralPath $BinaryPath
$sizeBytes = $item.Length
$sizeMB = [math]::Round($sizeBytes / 1MB, 3)
$maxBytes = $MaxSizeMB * 1MB

Write-Output "[INFO] Binary: $($item.FullName)"
Write-Output "[INFO] Size: $sizeBytes bytes ($sizeMB MB)"

if ($sizeBytes -ge $maxBytes) {
    Write-Error "[FAIL] Binary size ($sizeMB MB) exceeds limit ($MaxSizeMB MB)."
    exit 1
}
Write-Output "[PASS] Size is under $MaxSizeMB MB."

# Read PE subsystem directly from PE header
$bytes = [System.IO.File]::ReadAllBytes($item.FullName)
if ($bytes.Length -lt 0x40 -or $bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) {
    Write-Error "[FAIL] Invalid MZ header."
    exit 1
}
$peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
if ($peOffset + 0x5E -gt $bytes.Length) {
    Write-Error "[FAIL] Truncated PE header."
    exit 1
}
$optHeaderOffset = $peOffset + 24
$subsystem = [BitConverter]::ToUInt16($bytes, $optHeaderOffset + 68)
if ($subsystem -ne 2) {
    Write-Error "[FAIL] Expected PE subsystem 2 (Windows GUI), got $subsystem."
    exit 1
}
Write-Output "[PASS] PE subsystem is 2 (Windows GUI, no console window)."

$objdump = Get-Command objdump -ErrorAction SilentlyContinue
if ($objdump) {
    $imports = & $objdump.Source -p $item.FullName | Select-String -Pattern "DLL Name:"
    $dllNames = $imports | ForEach-Object { ($_ -split "DLL Name:\s*")[1].Trim() }
    Write-Output "[INFO] Imported DLLs: $($dllNames -join ', ')"

    $forbidden = @("libstdc++", "libgcc", "libwinpthread")
    foreach ($dll in $dllNames) {
        foreach ($bad in $forbidden) {
            if ($dll -like "*$bad*") {
                Write-Error "[FAIL] Non-static MinGW runtime DLL dependency detected: $dll"
                exit 1
            }
        }
    }
    Write-Output "[PASS] No external MinGW runtime DLL dependencies detected."

    if ($WorkloadObjPath -ne "") {
        if (-not (Test-Path -LiteralPath $WorkloadObjPath)) {
            Write-Error "[FAIL] Workload object not found: $WorkloadObjPath"
            exit 1
        }
        $vecMatches = & $objdump.Source -d $WorkloadObjPath | Select-String -Pattern "ymm|zmm|vfmadd|vpxor"
        if ($vecMatches) {
            Write-Error "[FAIL] Vectorized AVX/FMA instructions detected in workload object."
            exit 1
        }
        Write-Output "[PASS] Zero AVX/FMA instructions in workload object."
    }
} else {
    Write-Output "[WARN] objdump not found on PATH; skipped DLL import and codegen audit."
}

Write-Output "[PASS] All binary checks succeeded."
