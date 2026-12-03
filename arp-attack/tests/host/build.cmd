@echo off
rem Build and run the Arp Attack host tests with MSVC (Visual Studio 18).
rem Exit code is non-zero if any suite fails to compile or any check fails.
setlocal EnableDelayedExpansion
set VCVARS=C:\Program Files\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvars64.bat
if not exist "%VCVARS%" (echo vcvars64.bat not found & exit /b 2)
set PATH=%PATH%;C:\Program Files (x86)\Microsoft Visual Studio\Installer
call "%VCVARS%" >nul || exit /b 2
set ROOT=%~dp0..\..
set OUT=%~dp0out
if not exist "%OUT%" mkdir "%OUT%"
set CORE="%ROOT%\core\aa_timebase.c" "%ROOT%\core\aa_sched.c" "%ROOT%\core\aa_clockout.c" "%ROOT%\core\aa_clockin.c" "%ROOT%\core\aa_arp.c" "%ROOT%\core\aa_lanes.c" "%ROOT%\core\aa_harmony.c" "%ROOT%\core\aa_engine.c" "%ROOT%\core\aa_humanize.c" "%ROOT%\core\aa_mod.c"
set FAIL=0
for %%T in (test_timing test_arp test_lanes test_harmony test_engine test_humanize test_generative test_mod test_perf test_fm1_sim) do (
  cl /nologo /std:c11 /W4 /WX /O2 /I"%ROOT%\core" "%~dp0%%T.c" %CORE% /Fo"%OUT%\\" /Fe"%OUT%\%%T.exe" >"%OUT%\%%T.build.log"
  if !errorlevel! neq 0 (
    echo BUILD FAILED: %%T
    type "%OUT%\%%T.build.log"
    set FAIL=1
  ) else (
    "%OUT%\%%T.exe"
    if !errorlevel! neq 0 set FAIL=1
  )
)
rem The real FM-1 port, on the PC with SDK stand-ins (kit headers in host-test mode).
set KIT=%ROOT%\..\Study\FM1-Open-V14-Development-Kit
cl /nologo /std:c11 /W3 /O2 /DFM1_HOST_TEST /I"%ROOT%\core" /I"%ROOT%\port\fm1" /I"%KIT%\sdk\include" /I"%KIT%\app" /I"%KIT%\app\synth" /I"%KIT%\app\board" /I"%KIT%\sdk\config" "%~dp0test_port_host.c" "%ROOT%\port\fm1\aa_fm1_ui.c" "%ROOT%\port\fm1\aa_fm1_store.c" %CORE% /Fo"%OUT%\\" /Fe"%OUT%\test_port_host.exe" >"%OUT%\test_port_host.build.log"
if !errorlevel! neq 0 (
  echo BUILD FAILED: test_port_host
  type "%OUT%\test_port_host.build.log"
  set FAIL=1
) else (
  "%OUT%\test_port_host.exe"
  if !errorlevel! neq 0 set FAIL=1
)
rem The user guide's walkthrough on the real port; writes the emulator script to docs\guide.
cl /nologo /std:c11 /W3 /O2 /DFM1_HOST_TEST /D_CRT_SECURE_NO_WARNINGS /I"%ROOT%\core" /I"%ROOT%\port\fm1" /I"%KIT%\sdk\include" /I"%KIT%\app" /I"%KIT%\app\synth" /I"%KIT%\app\board" /I"%KIT%\sdk\config" "%~dp0test_walkthrough.c" "%ROOT%\port\fm1\aa_fm1_ui.c" "%ROOT%\port\fm1\aa_fm1_store.c" %CORE% /Fo"%OUT%\\" /Fe"%OUT%\test_walkthrough.exe" >"%OUT%\test_walkthrough.build.log"
if !errorlevel! neq 0 (
  echo BUILD FAILED: test_walkthrough
  type "%OUT%\test_walkthrough.build.log"
  set FAIL=1
) else (
  "%OUT%\test_walkthrough.exe" "%ROOT%\..\docs\guide\walkthrough.txt" "%ROOT%\..\docs\guide"
  if !errorlevel! neq 0 set FAIL=1
  "%OUT%\test_walkthrough.exe" "%ROOT%\..\docs\guide\reference.txt" "%ROOT%\..\docs\guide" --no-compare
  if !errorlevel! neq 0 set FAIL=1
)
rem Settings store against a simulated user Flash.
cl /nologo /std:c11 /W3 /O2 /DFM1_HOST_TEST /I"%ROOT%\core" /I"%ROOT%\port\fm1" /I"%KIT%\sdk\include" /I"%KIT%\app" /I"%KIT%\app\synth" /I"%KIT%\app\board" /I"%KIT%\sdk\config" "%~dp0test_store_host.c" "%ROOT%\port\fm1\aa_fm1_store.c" /Fo"%OUT%\\" /Fe"%OUT%\test_store_host.exe" >"%OUT%\test_store_host.build.log"
if !errorlevel! neq 0 (
  echo BUILD FAILED: test_store_host
  type "%OUT%\test_store_host.build.log"
  set FAIL=1
) else (
  "%OUT%\test_store_host.exe"
  if !errorlevel! neq 0 set FAIL=1
)
exit /b %FAIL%
