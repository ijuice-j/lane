# Builds Lane.apk straight from the Android SDK tools (no Gradle, no Android Studio).
# Needs the Android SDK (build-tools 36.0.0, platform android-36) and a JDK on PATH.
# Signs with the standard Android debug keystore.
$ErrorActionPreference = 'Stop'
$sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { "$env:LOCALAPPDATA\Android\Sdk" }
if (-not (Test-Path $sdk)) { $sdk = 'G:\AppData\Local\Android\Sdk' }   # this PC's own SDK location
$bt  = "$sdk\build-tools\36.0.0"
$jar = "$sdk\platforms\android-36\android.jar"
$here = $PSScriptRoot
$out = Join-Path $here 'build'
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force "$out\gen", "$out\classes", "$out\dex" | Out-Null

function Run($exe) { & $exe @args; if ($LASTEXITCODE) { throw "$exe failed ($LASTEXITCODE)" } }

Run "$bt\aapt2.exe" compile --dir "$here\res" -o "$out\res.zip"
Run "$bt\aapt2.exe" link -o "$out\unsigned.apk" -I $jar --manifest "$here\AndroidManifest.xml" `
    --min-sdk-version 26 --target-sdk-version 34 --version-code 13 --version-name 1.11 `
    --java "$out\gen" "$out\res.zip"

$src = @(Get-ChildItem "$here\src", "$out\gen" -Recurse -Filter *.java | ForEach-Object FullName)
Run javac -nowarn '-Xlint:-options' -source 8 -target 8 -bootclasspath "$jar;$bt\core-lambda-stubs.jar" -d "$out\classes" @src

$cls = @(Get-ChildItem "$out\classes" -Recurse -Filter *.class | ForEach-Object FullName)
Run "$bt\d8.bat" --release --min-api 26 --lib $jar --output "$out\dex" @cls

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open("$out\unsigned.apk", 'Update')
[void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, "$out\dex\classes.dex", 'classes.dex')
$zip.Dispose()

Run "$bt\zipalign.exe" -f 4 "$out\unsigned.apk" "$out\aligned.apk"
Run "$bt\apksigner.bat" sign --ks "$env:USERPROFILE\.android\debug.keystore" --ks-pass pass:android --key-pass pass:android `
    --out "$here\Lane.apk" "$out\aligned.apk"
"built $here\Lane.apk ($([math]::Round((Get-Item "$here\Lane.apk").Length / 1KB)) KB)"
