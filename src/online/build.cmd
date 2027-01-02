@echo off
rem Builds build\doa4online.xex: Dwreckgg's d4ro_360 (https://github.com/Dwreckgg/doa4-online, tools/d4ro_360, MIT)
rem with the parts marked "doa4mods:". doa4mods.xex of the patched default.xex loads it from DOA4Mods.
setlocal
set ROOT=%~dp0
if not defined DOA4_XDK echo Set DOA4_XDK to your XDK folder first & exit /b 1
if not defined DOA4_XEXTOOL echo Set DOA4_XEXTOOL to xextool.exe first & exit /b 1
set PATH=%DOA4_XDK%\bin\win32;%PATH%
set INCLUDE=%DOA4_XDK%\include\xbox
set LIB=%DOA4_XDK%\lib\xbox
if not exist "%ROOT%build\obj" mkdir "%ROOT%build\obj"
cd /d "%ROOT%"
cl /nologo /c /TC /O2 /W3 /D_XBOX /I"." /I"third_party" /I"third_party\xdk_compat" third_party\monocypher.c third_party\monocypher-ed25519.c d4ro_config.c d4ro_crypto.c d4ro_wire.c d4ro_match_guard.c d4ro_proto.c d4ro_360_net.c d4ro_360_hooks.c d4ro_360_main.c /Fo"%ROOT%build\obj\\" || goto :fail
cd /d "%ROOT%build"
link /nologo /DLL /OPT:NOICF /ALIGN:128,4096 /BASE:0x99000000 /DEF:"%ROOT%online.def" /XEXCONFIG:"%ROOT%xex_title.xml" /OUT:devkit.xex obj\*.obj xapilib.lib xboxkrnl.lib libcMT.lib || goto :fail
if exist doa4online.xex del doa4online.xex
"%DOA4_XEXTOOL%" -r a -o doa4online.xex devkit.xex || goto :fail
echo Built: %ROOT%build\doa4online.xex
exit /b 0
:fail
echo BUILD FAILED
exit /b 1
