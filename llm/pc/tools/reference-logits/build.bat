@echo off
rem =====================================================================================
rem Compile logits_ref.c avec le compilateur C de Visual Studio (MSVC), puis regenere
rem le fichier de logits de reference utilise par les tests C#.
rem
rem A lancer depuis ce dossier : .\build.bat (ou double-clic).
rem
rem vswhere     : outil de Microsoft qui retrouve le dossier d'installation de
rem               Visual Studio (ici la version la plus recente avec le C++).
rem vcvars64    : script qui met cl.exe (le compilateur) dans le PATH.
rem /fp:precise : calcul flottant strict (pas de rearrangement des operations),
rem               pour que la reference soit reproductible.
rem /I          : dossier ou chercher run.c et win.h.
rem win.c       : fourni par llama2.c, remplace mmap() qui n'existe pas sous Windows.
rem (Pas d'accents dans ce fichier : cmd.exe les lit mal.)
rem =====================================================================================
setlocal
cd /d "%~dp0"
set REF=..\..\reference\llama2.c
set OUT=%TEMP%\logits_ref_build
set VSWHERE="%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"

for /f "usebackq delims=" %%i in (`%VSWHERE% -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VSDIR=%%i
if not defined VSDIR (
    echo Visual Studio avec le C++ est introuvable.
    exit /b 1
)

call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 || exit /b 1
if not exist "%OUT%" mkdir "%OUT%"
if not exist ..\..\LlmLab.Tests\Reference mkdir ..\..\LlmLab.Tests\Reference

rem 1. Les logits de "Once upon a time" (test du forward pass, etape 5).
cl /nologo /fp:precise /O2 /I "%REF%" /Fo"%OUT%\\" /Fe"%OUT%\logits_ref.exe" logits_ref.c "%REF%\win.c" || exit /b 1
"%OUT%\logits_ref.exe" ..\..\models\stories260K.bin ..\..\LlmLab.Tests\Reference\stories260K_logits.csv || exit /b 1

rem 2. Les tokens generes pour plusieurs reglages (test de la generation, etape 6).
cl /nologo /fp:precise /O2 /I "%REF%" /Fo"%OUT%\\" /Fe"%OUT%\generate_ref.exe" generate_ref.c "%REF%\win.c" || exit /b 1
"%OUT%\generate_ref.exe" ..\..\models\stories260K.bin ..\..\LlmLab.Tests\Reference\stories260K_generation.csv
