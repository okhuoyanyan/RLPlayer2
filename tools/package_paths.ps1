# Pure admission/path checks shared by packaging and its negative controls.
function Assert-ReleaseNoReparseAncestors([string]$Path){
 $cursor=[IO.Path]::GetFullPath($Path)
 while($cursor){
  try { $entry=Get-Item -LiteralPath $cursor -Force -ErrorAction Stop }
  catch [Management.Automation.ItemNotFoundException] { $entry=$null }
  if ($entry -and ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
   throw "Release path refuses reparse ancestor: $cursor"
  }
  $next=Split-Path -Parent $cursor;if(-not $next -or $next -eq $cursor){break};$cursor=$next
 }
}
function Resolve-ReleaseBuildDirectory([string]$SourceRoot,[string]$BuildDir){
 $source=[IO.Path]::GetFullPath($SourceRoot).TrimEnd('\','/')
 $build=Resolve-ReleaseWorkspaceOutput $source $BuildDir
 Assert-ReleaseNoReparseAncestors $source
 if(-not (Test-Path -LiteralPath $source -PathType Container) -or -not (Test-Path -LiteralPath $build -PathType Container)){throw 'Source/build directory is missing'}
 $cache=Join-Path $build 'CMakeCache.txt';if(-not (Test-Path -LiteralPath $cache -PathType Leaf)){throw 'Explicit release build lacks CMakeCache.txt'}
 Assert-ReleaseNoReparseAncestors $cache
 $cacheHomeEntries=@(Select-String -LiteralPath $cache -Encoding UTF8 -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$')
 if($cacheHomeEntries.Count -ne 1){throw 'CMakeCache must contain exactly one source-home identity'}
 $cacheSourceRoot=[IO.Path]::GetFullPath($cacheHomeEntries[0].Matches[0].Groups[1].Value).TrimEnd('\','/')
 Assert-ReleaseNoReparseAncestors $cacheSourceRoot
 if(-not $cacheSourceRoot.Equals($source,[StringComparison]::OrdinalIgnoreCase)){throw "CMake source-home mismatch: expected=$source actual=$cacheSourceRoot"}
 return $build
}
function Resolve-ReleaseCleanupDirectory([string]$BuildDir,[string]$Target,[string]$Parent){
 $build=[IO.Path]::GetFullPath($BuildDir).TrimEnd('\','/');$targetAbs=[IO.Path]::GetFullPath($Target).TrimEnd('\','/');$parentAbs=[IO.Path]::GetFullPath($Parent).TrimEnd('\','/')
 if(-not ($parentAbs.Equals($build,[StringComparison]::OrdinalIgnoreCase) -or $parentAbs.StartsWith($build+'\',[StringComparison]::OrdinalIgnoreCase))){throw "Recursive cleanup parent is outside explicit build: $parentAbs"}
 if(-not $targetAbs.StartsWith($parentAbs+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Recursive cleanup target must be a strict child, never the build or stage root'}
 Assert-ReleaseNoReparseAncestors $targetAbs;Assert-ReleaseNoReparseAncestors $parentAbs
 if(-not (Test-Path -LiteralPath $targetAbs -PathType Container)){throw 'Recursive cleanup target is not an existing directory'}
 return $targetAbs
}
function Assert-ReleasePublishChild([string]$Target,[string]$Parent){
 $parentAbs=[IO.Path]::GetFullPath($Parent).TrimEnd('\','/');$targetAbs=[IO.Path]::GetFullPath($Target).TrimEnd('\','/')
 if(-not $targetAbs.StartsWith($parentAbs+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Publication must stay inside its named dist directory'}
 Assert-ReleaseNoReparseAncestors $targetAbs;Assert-ReleaseNoReparseAncestors $parentAbs
 return $targetAbs
}

function Resolve-ReleaseWorkspaceOutput([string]$SourceRoot, [string]$Path) {
 if ($Path.StartsWith('\\?\') -or $Path.StartsWith('\\.\')) {
  throw 'Device-path output prefixes are unsupported'
 }
 $source = [IO.Path]::GetFullPath($SourceRoot).TrimEnd('\','/')
 $owner = $source
 $sourceParent = [IO.Path]::GetDirectoryName($source)
 if ($sourceParent -and [IO.Path]::GetFileName($sourceParent) -eq '_development') {
  $outer = [IO.Path]::GetDirectoryName($sourceParent)
  if (Test-Path -LiteralPath (Join-Path $outer 'CMakeLists.txt') -PathType Leaf) { $owner = $outer }
 }
 $provider = $null
 $providerDrive = $null
 $nativePath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path, [ref]$provider, [ref]$providerDrive)
 if ($provider.Name -ne 'FileSystem') { throw "Release output requires a filesystem path: $Path" }
 if ($nativePath.StartsWith('\\?\') -or $nativePath.StartsWith('\\.\')) {
  throw 'Device-path output prefixes are unsupported'
 }
 $absolute = [IO.Path]::GetFullPath($nativePath)
 $volume = [IO.Path]::GetPathRoot($absolute)
 $target = $absolute.TrimEnd('\','/')
 $relative = $target.Substring($volume.TrimEnd('\','/').Length).TrimStart('\','/')
 $components = $relative.Split([IO.Path]::DirectorySeparatorChar)
 if ($components.Count -lt 2) {
  throw "Release output cannot use a drive root or its immediate child: $absolute"
 }
 if ($volume.Equals([IO.Path]::GetPathRoot($owner), [StringComparison]::OrdinalIgnoreCase)) {
  if (-not $target.StartsWith($owner+'\', [StringComparison]::OrdinalIgnoreCase)) {
   throw "Release output on the project drive must be inside its workspace: $absolute"
  }
 } else {
  $existingTop = Join-Path $volume $components[0]
  if (-not (Test-Path -LiteralPath $existingTop -PathType Container)) {
   throw "Release output cannot create an external top-level directory: $existingTop"
  }
 }
 Assert-ReleaseNoReparseAncestors $target
 return $target
}

function New-ReleaseStageDirectory([string]$BuildDir) {
 $parent = Join-Path $BuildDir '_dist_stage'
 Assert-ReleaseNoReparseAncestors $parent
 New-Item -ItemType Directory -Path $parent -Force | Out-Null
 $name = 'run-' + [guid]::NewGuid().ToString('N').Substring(0, 16)
 $path = Join-Path $parent $name
 Assert-ReleaseNoReparseAncestors $path
 New-Item -ItemType Directory -Path $path | Out-Null
 Assert-ReleaseNoReparseAncestors $path
 return $path
}

function Remove-ReleaseOwnedTree([string]$Path) {
 Assert-ReleaseNoReparseAncestors $Path
 $directories = [Collections.Generic.List[string]]::new()
 $files = [Collections.Generic.List[string]]::new()
 $directories.Add($Path)
 for ($i = 0; $i -lt $directories.Count; $i++) {
  Assert-ReleaseNoReparseAncestors $directories[$i]
  foreach ($entry in (Get-ChildItem -LiteralPath $directories[$i] -Force -ErrorAction Stop)) {
   if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) {
    throw "Release cleanup refuses reparse entry: $($entry.FullName)"
   }
   if ($entry.PSIsContainer) { $directories.Add($entry.FullName) }
   else { $files.Add($entry.FullName) }
  }
 }
 foreach ($file in $files) {
  Assert-ReleaseNoReparseAncestors $file
  Remove-Item -LiteralPath $file -Force -ErrorAction Stop
 }
 for ($i = $directories.Count - 1; $i -ge 0; $i--) {
  Assert-ReleaseNoReparseAncestors $directories[$i]
  [IO.Directory]::Delete($directories[$i], $false)
 }
}

function Remove-ReleaseStageDirectory([string]$BuildDir, [string]$Stage) {
 $parent = Join-Path $BuildDir '_dist_stage'
 $resolved = Resolve-ReleaseCleanupDirectory $BuildDir $Stage $parent
 if ([IO.Path]::GetDirectoryName($resolved) -ne $parent -or
     [IO.Path]::GetFileName($resolved) -cnotmatch '^run-[0-9a-f]{16}$') {
  throw "Release cleanup refuses a non-invocation stage: $Stage"
 }
 Remove-ReleaseOwnedTree $resolved
}

function Enter-ReleasePublicationLock([string]$Delivery) {
 $sha = [Security.Cryptography.SHA256]::Create()
 try {
  $bytes = [Text.Encoding]::UTF8.GetBytes($Delivery.ToUpperInvariant())
  $id = [BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','')
 } finally { $sha.Dispose() }
 $mutex = [Threading.Mutex]::new($false, 'Local\RLPlayer-Package-' + $id)
 try {
  try { $owned = $mutex.WaitOne([TimeSpan]::FromMinutes(10)) }
  catch [Threading.AbandonedMutexException] { $owned = $true }
  if (-not $owned) { throw "Timed out waiting to publish: $Delivery" }
  return $mutex
 } catch { $mutex.Dispose(); throw }
}
