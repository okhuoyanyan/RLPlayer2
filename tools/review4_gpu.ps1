param([string]$ReviewRoot = "", [string]$OutputRoot = "", [string]$ReleaseDir = "")
$ErrorActionPreference='Stop'
$workspace=Split-Path -Parent $PSScriptRoot
$parent=Split-Path -Parent $workspace
if((Split-Path -Leaf $parent) -eq '_development'){
 $outer=Split-Path -Parent $parent
 if(Test-Path -LiteralPath (Join-Path $outer 'CMakeLists.txt') -PathType Leaf){$workspace=$outer}
}
. (Join-Path $PSScriptRoot 'package_paths.ps1')
$archive=Join-Path $workspace '_archive'
if(-not $ReviewRoot){$ReviewRoot=Join-Path $archive '2026-11-14-droot-cleanup\RLPlayer-Review4-20261102'}
if(-not $OutputRoot){$OutputRoot=Join-Path $workspace ('build-review4-gpu-'+[guid]::NewGuid().ToString('N'))}
# The retained archive contains the same bytes recorded for the 3.1.12 review.
$gpuDigests=@{
 'rtagpu.dll'='028F5FAD9FE740A51D68C59B34A2E630683EB3FC69FF802DEDDCBEEF60DF6BFB'
 'amdhip64_7.dll'='B558D1E23023E925C69B3A398F1D9A95E9C268BD347B7E596FBD08F013E84593'
}
function Test-ReviewReleaseFiles([string]$Path){
 foreach($dll in $gpuDigests.Keys){
  $file=Join-Path $Path $dll
  if(-not (Test-Path -LiteralPath $file -PathType Leaf)){return $false}
  $hash=[Security.Cryptography.SHA256]::Create()
  $stream=[IO.File]::OpenRead($file)
  try {$actual=[BitConverter]::ToString($hash.ComputeHash($stream)).Replace('-','')}
  finally {$stream.Dispose();$hash.Dispose()}
  if($actual -ne $gpuDigests[$dll]){return $false}
 }
 return $true
}
if(-not $ReleaseDir){
 $candidates=@(
  (Join-Path $ReviewRoot 'build-gpu'),
  (Join-Path $workspace 'dist\RLPlayer-3.1.12-win64'),
  (Join-Path $archive '2026-11-14-droot-cleanup\RLPlayer-review-3.0.1-round2-20261031\source\build')
 )
 $ReleaseDir=$candidates | Where-Object {Test-ReviewReleaseFiles $_} | Select-Object -First 1
}
if(-not $ReleaseDir){throw 'Review release DLLs missing. Pass -ReleaseDir with the original RLPlayer 3.1.12 DLLs.'}
$ReviewRoot=[IO.Path]::GetFullPath($ReviewRoot).TrimEnd('\','/')
if($OutputRoot.StartsWith('\\?\') -or $OutputRoot.StartsWith('\\.\')){throw 'Device-path output prefixes are unsupported'}
$OutputRoot=[IO.Path]::GetFullPath($OutputRoot).TrimEnd('\','/')
$ReleaseDir=[IO.Path]::GetFullPath($ReleaseDir).TrimEnd('\','/')
$drive=[IO.Path]::GetPathRoot($OutputRoot)
$parent=[IO.Path]::GetDirectoryName($OutputRoot)
if(-not $parent -or $parent.TrimEnd('\','/') -eq $drive.TrimEnd('\','/') -or
   ($drive -eq [IO.Path]::GetPathRoot($workspace) -and -not $OutputRoot.StartsWith($workspace+'\',[StringComparison]::OrdinalIgnoreCase))){
 throw "Review output cannot write outside the project on the same drive: $OutputRoot"
}
foreach($inputRoot in @($archive,$ReviewRoot,$ReleaseDir)){
 if($OutputRoot.Equals($inputRoot,[StringComparison]::OrdinalIgnoreCase) -or $OutputRoot.StartsWith($inputRoot+'\',[StringComparison]::OrdinalIgnoreCase)){
  throw "Review output must be separate from archived and input directories: $OutputRoot"
 }
}
Assert-ReleaseNoReparseAncestors $OutputRoot
if(Test-Path -LiteralPath $OutputRoot){throw "Review output must be a new directory: $OutputRoot"}
$compiler='C:\Program Files\AMD\ROCm\7.2\bin\clang++.exe'
$hip='C:\Program Files\AMD\ROCm\7.2\bin\hipcc.bat'
$bin=Join-Path $OutputRoot 'build-gpu'
$evidence=Join-Path $OutputRoot 'evidence\gpu'
$src=Join-Path $ReviewRoot 'baseline\src'
$test=Join-Path $ReviewRoot 'source\tests\test_review4_gpu.cpp'
foreach($inputFile in @($test,(Join-Path $ReviewRoot 'source\tools\review4_gpu_probe.cpp'),(Join-Path $ReviewRoot 'baseline\tests\test_gpu_multiphase_cache.cpp'),(Join-Path $src 'gpu\gpu_conv_hip.cpp'),(Join-Path $src 'gpu\gpu_resample_hip.cpp'))){
 if(-not (Test-Path -LiteralPath $inputFile -PathType Leaf)){throw "Review input file missing: $inputFile"}
}
if(-not (Test-ReviewReleaseFiles $ReleaseDir)){throw "Review release DLLs missing or different from the recorded SHA256: $ReleaseDir"}
foreach($out in @($bin,(Join-Path $bin 'rebuilt'),$evidence)){Assert-ReleaseNoReparseAncestors $out}
New-Item -ItemType Directory -Path $bin,(Join-Path $bin 'rebuilt'),$evidence -Force | Out-Null
& $compiler -std=c++23 -O3 -march=x86-64-v2 -ffp-contract=off -I $src $test -lpsapi -o (Join-Path $bin 'test_review4_gpu.exe')
if($LASTEXITCODE){throw 'CPU test build failed'}
& $hip --offload-arch=gfx1201 -O3 -ffp-contract=off (Join-Path $ReviewRoot 'source\tools\review4_gpu_probe.cpp') -o (Join-Path $bin 'review4_gpu_probe.exe')
if($LASTEXITCODE){throw 'HIP constant probe build failed'}
& (Join-Path $bin 'review4_gpu_probe.exe') | Tee-Object -FilePath (Join-Path $evidence 'hardware-probe.log')
if($LASTEXITCODE){throw 'HIP constant probe failed'}
& $hip --offload-arch=gfx1201 -O3 -ffp-contract=off (Join-Path $ReviewRoot 'baseline\tests\test_gpu_multiphase_cache.cpp') -o (Join-Path $bin 'review4_gpu_cache.exe')
if($LASTEXITCODE){throw 'HIP cache test build failed'}
& (Join-Path $bin 'review4_gpu_cache.exe') | Tee-Object -FilePath (Join-Path $evidence 'cache-real-hip.log')
if($LASTEXITCODE){throw 'HIP cache test failed'}
& $hip --offload-arch=gfx1201 -O3 -march=x86-64-v2 -ffp-contract=off -shared -I $src (Join-Path $src 'gpu\gpu_conv_hip.cpp') (Join-Path $src 'gpu\gpu_resample_hip.cpp') -o (Join-Path $bin 'rebuilt\rtagpu.dll')
if($LASTEXITCODE){throw 'HIP snapshot DLL build failed'}
# Released DLL is retained unchanged; the review DLL is isolated in rebuilt.
foreach($dll in $gpuDigests.Keys) {Copy-Item -LiteralPath (Join-Path $ReleaseDir $dll) -Destination (Join-Path $bin $dll) -Force}
Copy-Item -LiteralPath (Join-Path $bin 'amdhip64_7.dll'),(Join-Path $bin 'test_review4_gpu.exe') -Destination (Join-Path $bin 'rebuilt')
Push-Location $bin
try {
 & (Join-Path $bin 'test_review4_gpu.exe') exports | Tee-Object -FilePath (Join-Path $evidence 'production-exports.log')
 if($LASTEXITCODE){throw 'Release DLL exports probe failed'}
 & (Join-Path $bin 'test_review4_gpu.exe') | Tee-Object -FilePath (Join-Path $evidence 'production-dll-cpu-gpu.log')
 if($LASTEXITCODE){throw 'Release DLL CPU/GPU test failed'}
 for($sample=1;$sample -le 3;$sample++) {& (Join-Path $bin 'test_review4_gpu.exe') memory | Tee-Object -FilePath (Join-Path $evidence ('memory-baseline-process-'+$sample+'.log'));if($LASTEXITCODE){throw 'Memory test failed'}}
 & (Join-Path $bin 'rebuilt\test_review4_gpu.exe') require-compact | Tee-Object -FilePath (Join-Path $evidence 'baseline-rebuilt-dll-cpu-gpu.log')
 if($LASTEXITCODE){throw 'Snapshot DLL CPU/GPU test failed'}
} finally {Pop-Location}
