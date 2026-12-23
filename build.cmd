@echo off
rem Builds the three versions of doa4mods.xex
rem Needs the Xbox 360 XDK (DOA4_XDK) and xextool (DOA4_XEXTOOL), see building.md in docs
setlocal
set ROOT=%~dp0src\
set OUT=%~dp0build
if not defined DOA4_XDK echo Set DOA4_XDK to your Xbox 360 XDK folder& exit /b 1
if not defined DOA4_XEXTOOL echo Set DOA4_XEXTOOL to your xextool.exe& exit /b 1
set PATH=%DOA4_XDK%\bin\win32;%PATH%
set INCLUDE=%DOA4_XDK%\include\xbox
set LIB=%DOA4_XDK%\lib\xbox
if not exist "%OUT%" mkdir "%OUT%"
cd /d "%OUT%"
cl /nologo /c /O2 /W3 /D_XBOX /Fo"doa4mods.obj" "%ROOT%doa4mods.c" || goto :fail
rem System DLL, 4 KB pages at 0x91B80000: after ddrplug (0x91B00000-0x91B15400), before RB3ELoader (0x91C60000)
link /nologo /DLL /OPT:NOICF /ALIGN:128,4096 /BASE:0x91B80000 /XEXCONFIG:"%ROOT%xex.xml" /OUT:doa4mods_devkit.xex doa4mods.obj xapilib.lib xboxkrnl.lib libcMT.lib || goto :fail
rem Remove media/region limits so it can load from USB or HDD
if exist doa4mods.xex del doa4mods.xex
"%DOA4_XEXTOOL%" -r a -o doa4mods.xex doa4mods_devkit.xex || goto :fail
rem Game module for the patched default.xex (tools\patch_xex.py): title DLL at 0x88000000,
rem loaded by DOA4 itself, so no DashLaunch slot and nothing runs outside the game
if not exist "%OUT%\title" mkdir "%OUT%\title"
cl /nologo /c /O2 /W3 /D_XBOX /DDOA4_TITLE /Fo"doa4mods_title.obj" "%ROOT%doa4mods.c" || goto :fail
link /nologo /DLL /OPT:NOICF /ALIGN:128,4096 /BASE:0x88000000 /XEXCONFIG:"%ROOT%xex_title.xml" /OUT:title\doa4mods_devkit.xex doa4mods_title.obj xapilib.lib xboxkrnl.lib libcMT.lib || goto :fail
if exist title\doa4mods.xex del title\doa4mods.xex
"%DOA4_XEXTOOL%" -r a -o title\doa4mods.xex title\doa4mods_devkit.xex || goto :fail
rem Xenia build: for Xenia's plugin loader only (plugins\544307D1), never for a console
set XEN=%OUT%\xenia\plugins\544307D1
if not exist "%XEN%" mkdir "%XEN%"
if not exist "%OUT%\xenia_obj" mkdir "%OUT%\xenia_obj"
cl /nologo /c /O2 /W3 /D_XBOX /DDOA4_XENIA /Fo"xenia_obj\doa4mods.obj" "%ROOT%doa4mods.c" || goto :fail
link /nologo /DLL /OPT:NOICF /ALIGN:128,4096 /BASE:0x88000000 /XEXCONFIG:"%ROOT%xex_title.xml" /OUT:xenia_obj\doa4mods_devkit.xex xenia_obj\doa4mods.obj xapilib.lib xboxkrnl.lib libcMT.lib || goto :fail
if exist "%XEN%\doa4mods.xex" del "%XEN%\doa4mods.xex"
"%DOA4_XEXTOOL%" -r a -o "%XEN%\doa4mods.xex" xenia_obj\doa4mods_devkit.xex || goto :fail
copy /y "%ROOT%plugins.toml" "%XEN%\plugins.toml" >nul || goto :fail
copy /y "%~dp0docs\xenia.txt" "%XEN%\..\..\INSTALL.txt" >nul || goto :fail
echo.
echo Built: %OUT%\doa4mods.xex
echo Built: %OUT%\title\doa4mods.xex (for the patched default.xex)
echo Built: %XEN% (Xenia)
exit /b 0
:fail
echo BUILD FAILED
exit /b 1
