param(
    [string]$Filter = "*",
    [int]$TimeoutSec = 120,
    [switch]$NoBuild
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$app = Join-Path $root "test_app"
$buildDir = Join-Path $app "build"

if (-not (Get-Command idf.py -ErrorAction SilentlyContinue)) {
    . C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1
}

$qemu = "C:\Espressif\tools\qemu-xtensa\bin\qemu-system-xtensa.exe"
if (-not (Test-Path $qemu)) { Write-Host "qemu not found: $qemu"; exit 2 }

if (-not $NoBuild) {
    Push-Location $app
    try {
        idf.py reconfigure
        if ($LASTEXITCODE -ne 0) { Write-Host "CONFIGURE FAILED"; exit 1 }
        idf.py build
        if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED"; exit 1 }
    } finally { Pop-Location }
}

$flash = Join-Path $buildDir "qemu_flash.bin"
Push-Location $buildDir
try {
    python -m esptool --chip=esp32 merge-bin "--output=$flash" --pad-to-size=4MB "@flash_args"
    if ($LASTEXITCODE -ne 0) { Write-Host "FLASH IMAGE FAILED"; exit 1 }
} finally { Pop-Location }

$efuse = Join-Path $buildDir "qemu_efuse.bin"
$hex = "00000000000000000000000000800000000000000000100000000000000000000000000000000000" +
       "00000000000000000000000000000000000000000000000000000000000000000000000000000000" +
       "00000000000000000000000000000000000000000000000000000000000000000000000000000000" +
       "00000000"
$bytes = New-Object byte[] ($hex.Length / 2)
for ($i = 0; $i -lt $bytes.Length; $i++) { $bytes[$i] = [Convert]::ToByte($hex.Substring($i * 2, 2), 16) }
[IO.File]::WriteAllBytes($efuse, $bytes)

$log = Join-Path $buildDir "qemu_uart.log"
$err = Join-Path $buildDir "qemu_stderr.log"
Remove-Item $log, $err -ErrorAction SilentlyContinue

$qargs = @(
    "-M", "esp32", "-m", "4M", "-nographic",
    "-global", "driver=esp32.gpio,property=strap_mode,value=0x12",
    "-drive", "file=$flash,if=mtd,format=raw",
    "-drive", "file=$efuse,if=none,format=raw,id=efuse",
    "-global", "driver=nvram.esp32.efuse,property=drive,value=efuse",
    "-global", "driver=timer.esp32.timg,property=wdt_disable,value=true"
)

$port = 5555
$qargs += @("-serial", "tcp:127.0.0.1:$port,server,nowait")
$proc = Start-Process -FilePath $qemu -ArgumentList ($qargs | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -PassThru -WindowStyle Hidden -RedirectStandardError $err

$client = $null
$connectDeadline = (Get-Date).AddSeconds(20)
while (-not $client -and (Get-Date) -lt $connectDeadline) {
    try { $client = New-Object System.Net.Sockets.TcpClient("127.0.0.1", $port) } catch { Start-Sleep -Milliseconds 200 }
}
if (-not $client) { if (-not $proc.HasExited) { $proc.Kill() }; Write-Host "could not connect to QEMU serial"; exit 1 }
$stream = $client.GetStream()
$sb = New-Object System.Text.StringBuilder
$buf = New-Object byte[] 4096
$readTask = $stream.ReadAsync($buf, 0, $buf.Length)

function Send-Line([string]$s) {
    $b = [Text.Encoding]::ASCII.GetBytes($s + "`
")
    $stream.Write($b, 0, $b.Length)
    $stream.Flush()
}

if ($Filter -notmatch '^(\*|\[|")') { $Filter = '"' + $Filter + '"' }
$sentMenu = $false
$sentSel = $false
$deadline = (Get-Date).AddSeconds($TimeoutSec)
$result = $null
while ((Get-Date) -lt $deadline) {
    if ($readTask.Wait(200)) {
        $n = $readTask.Result
        if ($n -le 0) { break }
        [void]$sb.Append([Text.Encoding]::ASCII.GetString($buf, 0, $n))
        $readTask = $stream.ReadAsync($buf, 0, $buf.Length)
    }
    $text = $sb.ToString()
    if (-not $sentMenu -and $text -match "Press ENTER to see the list of tests") {
        Send-Line ""
        $sentMenu = $true
    }
    if ($sentMenu -and -not $sentSel -and $text -match "Enter test for running") {
        Send-Line $Filter
        $sentSel = $true
    }
    if ($sentSel) {
        $m = [regex]::Match($text, "(\d+) Tests (\d+) Failures (\d+) Ignored\s+(OK|FAIL)")
        if ($m.Success) { $result = $m; break }
    }
}
$client.Close()

if (-not $proc.HasExited) { $proc.Kill() }
$proc.WaitForExit()
[IO.File]::WriteAllText($log, $sb.ToString())

$text = $sb.ToString()
$idx = $text.IndexOf("Enter test for running")
if ($idx -ge 0) { Write-Host $text.Substring($idx) } else { Write-Host $text }

if ($null -eq $result) {
    Write-Host "TIMEOUT or no Unity summary (log: $log)"
    exit 1
}
Write-Host ("SUMMARY: " + $result.Value.Trim())
if ($result.Groups[4].Value -eq "OK" -and [int]$result.Groups[2].Value -eq 0 -and [int]$result.Groups[1].Value -gt 0) { exit 0 }
exit 1
