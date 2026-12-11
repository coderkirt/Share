param(
    [int]$SizeMB = 50
)

$ErrorActionPreference = "Stop"

$srcFile = "bench_source.bin"
$copyDest = "bench_copy.bin"
$recvDir = "bench_received"

Write-Host "Generating $SizeMB MB test file..."
$bytes = New-Object byte[] (1MB)
(New-Object Random 42).NextBytes($bytes)
$stream = [System.IO.File]::Create($srcFile)
try {
    for ($i = 0; $i -lt $SizeMB; $i++) {
        $stream.Write($bytes, 0, $bytes.Length)
    }
} finally {
    $stream.Dispose()
}

$copyWatch = [System.Diagnostics.Stopwatch]::StartNew()
Copy-Item $srcFile $copyDest -Force
$copyWatch.Stop()
$copySec = $copyWatch.Elapsed.TotalSeconds
$copyRate = [math]::Round($SizeMB / $copySec, 2)

New-Item -ItemType Directory -Force $recvDir | Out-Null

$server = Start-Process -FilePath ".\server.exe" -ArgumentList "$recvDir --code 9999 --auto-accept -p 5099" -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 400

$encWatch = [System.Diagnostics.Stopwatch]::StartNew()
& .\client.exe 127.0.0.1 -p 5099 --code 9999 $srcFile | Out-Null
$encWatch.Stop()
$server | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
$encSec = $encWatch.Elapsed.TotalSeconds
$encRate = [math]::Round($SizeMB / $encSec, 2)

Remove-Item "$recvDir\$srcFile" -Force -ErrorAction SilentlyContinue

$serverPlain = Start-Process -FilePath ".\server.exe" -ArgumentList "$recvDir --code 9999 --auto-accept -p 5099" -PassThru -WindowStyle Hidden
Start-Sleep -Milliseconds 400

$plainWatch = [System.Diagnostics.Stopwatch]::StartNew()
& .\client.exe 127.0.0.1 -p 5099 --code 9999 --no-encrypt $srcFile | Out-Null
$plainWatch.Stop()
$serverPlain | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
$plainSec = $plainWatch.Elapsed.TotalSeconds
$plainRate = [math]::Round($SizeMB / $plainSec, 2)

Write-Host ""
Write-Host "Benchmark Results ($SizeMB MB):"
Write-Host ("  Plain Copy-Item      : {0:N2} s ({1} MB/s)" -f $copySec, $copyRate)
Write-Host ("  wifi-share (plain)   : {0:N2} s ({1} MB/s)" -f $plainSec, $plainRate)
Write-Host ("  wifi-share (ChaCha20): {0:N2} s ({1} MB/s)" -f $encSec, $encRate)

Remove-Item $srcFile, $copyDest -Force -ErrorAction SilentlyContinue
Remove-Item $recvDir -Recurse -Force -ErrorAction SilentlyContinue
