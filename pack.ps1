# Makes the two installable zips in bin\Release (run build.bat first).
param([string]$Version = '1.1.1', [string]$ColumnsVersion = '1.0.0')
$r = $PSScriptRoot; $b = "$r\bin\Release"
Compress-Archive -Force -DestinationPath "$b\ms74ro.MediaView_v$Version.zip" -Path "$r\pack\wlx\pluginst.inf", "$b\MediaView.wlx64", "$b\libmpv-2.dll", "$r\README.md", "$r\LICENSE", "$r\LICENSE_LGPL_21.txt", "$r\THIRD-PARTY.md"
Compress-Archive -Force -DestinationPath "$b\ms74ro.MediaViewColumns_v$ColumnsVersion.zip" -Path "$r\pack\wdx\pluginst.inf", "$b\MediaView.wdx64", "$r\README.md", "$r\LICENSE"
