[CmdletBinding()]
param([string]$Sdk=$env:ANDROID_HOME,[string]$Jdk=$env:JAVA_HOME,[string]$OutputDirectory)
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if(!$OutputDirectory){$OutputDirectory=Join-Path $root 'artifacts\WinUI-build\app'}
if(!$Sdk){$Sdk=$env:ANDROID_SDK_ROOT}
if(!$Sdk){$Sdk=Split-Path (Split-Path (Get-Command adb.exe).Source)}
if(!$Jdk){$Jdk=Split-Path (Split-Path (Get-Command javac.exe).Source)}
$tools=Join-Path $Sdk 'build-tools\35.0.1'
$android=Join-Path $Sdk 'platforms\android-35\android.jar'
$work=Join-Path $root ('artifacts\android\'+[guid]::NewGuid().ToString('N'))
$key=Join-Path $env:LOCALAPPDATA 'MiniWindow\screen.p12'
$apk=Join-Path $OutputDirectory 'MiniWindowScreen.apk'
function Invoke-BuildTool($tool) {
    & $tool @args
    if($LASTEXITCODE -ne 0){throw "$tool failed ($LASTEXITCODE)"}
}
New-Item -ItemType Directory -Force -Path "$work\classes","$work\assets",$OutputDirectory,(Split-Path $key) | Out-Null
$oldJava=$env:JAVA_HOME
$env:JAVA_HOME=$Jdk
Push-Location $work
try {
    $source=Get-Content -Raw -Encoding UTF8 "$root\src\MediaBridge.cpp"
    $media=[regex]::Match($source,'(?s)LR"MWBJS\((.*?)\)MWBJS"')
    if(!$media.Success){throw 'Media bootstrap missing'}
    [IO.File]::WriteAllText("$work\assets\media.js",$media.Groups[1].Value)
    Invoke-BuildTool "$Jdk\bin\javac.exe" -encoding UTF-8 --release 8 -classpath $android -d classes "$root\android\ScreenActivity.java" "$root\android\WebPolicy.java"
    Invoke-BuildTool "$Jdk\bin\javac.exe" -encoding UTF-8 --release 8 -classpath classes -d tests "$root\android\WebPolicyTest.java"
    Invoke-BuildTool "$Jdk\bin\java.exe" -ea -classpath "classes;tests" io.miniwindow.screen.WebPolicyTest
    Invoke-BuildTool "$Jdk\bin\jar.exe" cf classes.jar -C classes .
    Invoke-BuildTool "$tools\d8.bat" --min-api 26 --lib $android --output . classes.jar
    Invoke-BuildTool "$tools\aapt2.exe" link -I $android --manifest "$root\android\AndroidManifest.xml" -A assets -o raw.apk
    Invoke-BuildTool "$Jdk\bin\jar.exe" uf raw.apk classes.dex
    Invoke-BuildTool "$tools\zipalign.exe" -f 4 raw.apk aligned.apk
    if(!(Test-Path $key)){
        Invoke-BuildTool "$Jdk\bin\keytool.exe" -genkeypair -storetype PKCS12 -keystore $key -storepass android -alias screen -keyalg RSA -keysize 3072 -validity 10000 -dname 'CN=MiniWindow Local Development'
    }
    Invoke-BuildTool "$tools\apksigner.bat" sign --ks $key --ks-pass pass:android --out $apk aligned.apk
    Invoke-BuildTool "$tools\apksigner.bat" verify $apk
    $badging=Invoke-BuildTool "$tools\aapt.exe" dump badging $apk
    if($badging[0] -notmatch "^package: name='io\.miniwindow\.screen' versionCode='([0-9]+)'"){throw 'Unexpected APK package or version'}
    [IO.File]::WriteAllText("$OutputDirectory\MiniWindowScreen.version",$Matches[1])
    Write-Output "APK verified $apk (versionCode $($Matches[1]))"
} finally {
    Pop-Location
    $env:JAVA_HOME=$oldJava
}
