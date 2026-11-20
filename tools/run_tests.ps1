param(
    [string]$Filter = "*",
    [int]$TimeoutSec = 300,
    [switch]$NoBuild,
    [string]$IdfProfile = $(if ($env:IDF_PROFILE) { $env:IDF_PROFILE } else { "C:\Espressif\tools\Microsoft.v6.1.PowerShell_profile.ps1" }),
    [string]$Qemu = $(if ($env:QEMU_XTENSA) { $env:QEMU_XTENSA } else { "C:\Espressif\tools\qemu-xtensa\bin\qemu-system-xtensa.exe" })
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$app = Join-Path $root "test_app"
$buildDir = Join-Path $app "build"

if (-not (Get-Command idf.py -ErrorAction SilentlyContinue)) {
    . $IdfProfile
}

$qemu = $Qemu
if (-not (Test-Path $qemu)) { Write-Host "qemu not found: $qemu"; exit 2 }

if (-not $NoBuild) {
    Push-Location $app
    try {
        $ErrorActionPreference = "Continue"
        idf.py reconfigure
        if ($LASTEXITCODE -ne 0) { $ErrorActionPreference = "Stop"; Write-Host "CONFIGURE FAILED"; exit 1 }
        idf.py build
        $ErrorActionPreference = "Stop"
        if ($LASTEXITCODE -ne 0) { Write-Host "BUILD FAILED"; exit 1 }
    } finally { Pop-Location }
}

$flash = Join-Path $buildDir "qemu_flash.bin"
Push-Location $buildDir
try {
    $ErrorActionPreference = "Continue"
    python -m esptool --chip=esp32 merge-bin "--output=$flash" --pad-to-size=4MB "@flash_args"
    $ErrorActionPreference = "Stop"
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

$listener = New-Object System.Net.Sockets.TcpListener([System.Net.IPAddress]::Loopback, 0)
$listener.Start()
$port = ([System.Net.IPEndPoint]$listener.LocalEndpoint).Port
$listener.Stop()
$qargs += @("-serial", "tcp:127.0.0.1:$port,server")

$sb = New-Object System.Text.StringBuilder
$result = $null
$client = $null
$proc = $null
try {
    $proc = Start-Process -FilePath $qemu -ArgumentList ($qargs | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -PassThru -WindowStyle Hidden -RedirectStandardError $err

    $connectDeadline = (Get-Date).AddSeconds(20)
    while (-not $client -and (Get-Date) -lt $connectDeadline) {
        if ($proc.HasExited) { break }
        try { $client = New-Object System.Net.Sockets.TcpClient("127.0.0.1", $port) } catch { Start-Sleep -Milliseconds 200 }
    }
    if (-not $client) { Write-Host "could not connect to QEMU serial on port $port"; exit 1 }
    $stream = $client.GetStream()
    $buf = New-Object byte[] 4096
    $readTask = $stream.ReadAsync($buf, 0, $buf.Length)

    if ($Filter -notmatch '^(\*|\[|")') { $Filter = '"' + $Filter + '"' }
    $sentMenu = $false
    $sentSel = $false
    $lastEnter = Get-Date
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ($readTask.Wait(200)) {
            $n = $readTask.Result
            if ($n -le 0) { break }
            [void]$sb.Append([Text.Encoding]::ASCII.GetString($buf, 0, $n))
            $readTask = $stream.ReadAsync($buf, 0, $buf.Length)
        }
        $text = $sb.ToString()
        if (-not $sentMenu -and $text -match "Press ENTER to see the list of tests") {
            $stream.Write([byte[]](10), 0, 1)
            $stream.Flush()
            $sentMenu = $true
            $lastEnter = Get-Date
        }
        if ($sentMenu -and -not $sentSel -and $text -notmatch "Here's the test menu" -and ((Get-Date) - $lastEnter).TotalSeconds -ge 3) {
            $stream.Write([byte[]](10), 0, 1)
            $stream.Flush()
            $lastEnter = Get-Date
        }
        if ($sentMenu -and -not $sentSel -and $text -match "Enter test for running") {
            $b = [Text.Encoding]::ASCII.GetBytes($Filter) + [byte[]](10)
            $stream.Write($b, 0, $b.Length)
            $stream.Flush()
            $sentSel = $true
        }
        if ($sentSel) {
            $m = [regex]::Match($text, "(\d+) Tests (\d+) Failures (\d+) Ignored\s+(OK|FAIL)")
            if ($m.Success) { $result = $m; break }
        }
    }
} finally {
    if ($client) { $client.Close() }
    if ($proc) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue; $proc.WaitForExit(5000) | Out-Null }
    [IO.File]::WriteAllText($log, $sb.ToString())
}

function Show-QemuErrTail {
    if (Test-Path $err) {
        Write-Host "--- last 40 lines of qemu stderr ($err) ---"
        Get-Content $err -Tail 40 | ForEach-Object { Write-Host $_ }
    }
}

$text = $sb.ToString()
$idx = $text.IndexOf("Enter test for running")
if ($idx -ge 0) { Write-Host $text.Substring($idx) } else { Write-Host $text }

if ($null -eq $result) {
    Write-Host "TIMEOUT or no Unity summary (log: $log)"
    Show-QemuErrTail
    exit 1
}
Write-Host ("SUMMARY: " + $result.Value.Trim())
if ($result.Groups[4].Value -eq "OK" -and [int]$result.Groups[2].Value -eq 0 -and [int]$result.Groups[1].Value -gt 0) { exit 0 }
Show-QemuErrTail
exit 1
