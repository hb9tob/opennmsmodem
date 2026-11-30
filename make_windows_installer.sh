#!/usr/bin/env bash
# Builds the Windows installer of opennmsmodem (the modem and its GUI) on a Linux machine.
#
#   1. Detects the distribution (Fedora, Debian, Ubuntu, Linux Mint and their relatives) and installs, with its package manager, what
#      this script needs: the MinGW-w64 cross compilers for 32 and 64 bits, zlib for them, CMake, make, NSIS, curl, Python 3 and pip.
#   2. Compiles opennmsmodem.exe twice, for 32-bit and 64-bit Windows, with the oldest supported system set to Windows 7 SP1. The
#      programs are linked statically (no MinGW or zlib DLL is needed) and their imports are checked against the Windows 7 libraries.
#   3. Downloads, into a cache, what the installed program needs to run on Windows: Python 3.8.10 (the last Python that runs on
#      Windows 7; it also runs on Windows 8.1, 10 and 11) in its 32-bit and 64-bit installers, with the wheels of CustomTkinter.
#   4. Generates an NSIS script and compiles it into one installer, opennmsmodem-<version>-setup.exe, that runs on Windows 7 SP1 (32 and
#      64 bits), 10 (64 bits) and 11 (64 bits). The installer installs, in this order:
#        - the requirements: the Universal C Runtime update on Windows 7 (when the file was given, see UCRT_MSU_X64 / UCRT_MSU_X86) and
#          Python with Tcl/Tk and pip, in a folder of its own that no other program uses;
#        - opennmsmodem.exe for the architecture of the system (bin\);
#        - the GUI (gui\), its CustomTkinter wheels, and the shortcuts of the Start menu (and optionally the desktop);
#        - an uninstaller that also removes the Python it installed.
#
# Usage: ./make_windows_installer.sh [options]
#   -o, --output DIR      folder of the installer (default: dist/ in the project)
#   -j, --jobs N          compiler jobs (default: the number of CPUs)
#       --cache DIR       folder of the downloads (default: $XDG_CACHE_HOME/opennmsmodem_installer)
#       --skip-deps       do not install packages with the package manager (the tools must be present)
#       --no-python       leave Python out: the installer installs the modem only and the GUI cannot run
#       --clean           delete the build folders before building
#   -h, --help            this text
# Environment:
#   WINDOWS_MIN           _WIN32_WINNT of the programs (default 0x0601, Windows 7)
#   UCRT_MSU_X64, UCRT_MSU_X86   paths of Microsoft's update KB2999226 (Windows6.1-KB2999226-x64.msu / -x86.msu); when given, the
#                         installer includes them and installs them on a Windows 7 that lacks the Universal C Runtime
#   PYTHON_MD5_X64, PYTHON_MD5_X86   MD5 sums of the Python installers (the defaults are those python.org publishes for 3.8.10)
#
# Result: <output>/opennmsmodem-<version>-setup.exe. Nothing is installed on this machine apart from the packages of step 1.
set -euo pipefail

SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="$SRC/dist"
JOBS="$(nproc 2>/dev/null || echo 2)"
CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/opennmsmodem_installer"
SKIP_DEPS=0; WITH_PYTHON=1; CLEAN=0
WINDOWS_MIN="${WINDOWS_MIN:-0x0601}"

PY_VER=3.8.10
PY_URL="https://www.python.org/ftp/python/$PY_VER"
PYTHON_MD5_X64="${PYTHON_MD5_X64:-62cf1a12a5276b0259e8761d4cf4fe42}"
PYTHON_MD5_X86="${PYTHON_MD5_X86:-b355cfc84b681ace8908ae50908e8761}"
# Pure-Python wheels that run on Python 3.8 (the newest packaging that supports it is 25.0).
WHEELS=(customtkinter==5.2.2 darkdetect==0.8.0 packaging==25.0)

say() { printf '\n==== %s\n' "$*"; }
die() { printf 'make_windows_installer: %s\n' "$*" >&2; exit 1; }

while [ $# -gt 0 ]; do
    case "$1" in
        -o|--output) OUT="$(mkdir -p "${2:?$1 needs a folder}" && cd "$2" && pwd)"; shift 2 ;;
        -j|--jobs) JOBS="${2:?$1 needs a number}"; shift 2 ;;
        --cache) CACHE="${2:?--cache needs a folder}"; shift 2 ;;
        --skip-deps) SKIP_DEPS=1; shift ;;
        --no-python) WITH_PYTHON=0; shift ;;
        --clean) CLEAN=1; shift ;;
        -h|--help) sed -n '2,/^set -euo/p' "${BASH_SOURCE[0]}" | sed '$d' | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) die "unknown option $1 (see --help)" ;;
    esac
done
case "$JOBS" in ''|*[!0-9]*) die "--jobs needs a number" ;; esac
[ -f "$SRC/CMakeLists.txt" ] && [ -d "$SRC/gui" ] || die "run this script from the opennmsmodem project (CMakeLists.txt and gui/ not found in $SRC)"
[ "$(uname -s)" = Linux ] || die "this script runs on Linux"

# ---- 1. the distribution and the tools ------------------------------------------------------------------------------------------
detect_family() {
    local id="" like="" name=""
    if [ -r /etc/os-release ]; then
        # shellcheck disable=SC1091
        . /etc/os-release
        id="${ID:-}"; like="${ID_LIKE:-}"; name="${PRETTY_NAME:-$id}"
    fi
    DISTRO_NAME="${name:-unknown}"
    case "$id" in
        fedora) FAMILY=fedora; return ;;
        debian|ubuntu|linuxmint|lmde) FAMILY=debian; return ;;
    esac
    case " $like " in
        *" fedora "*|*" rhel "*) FAMILY=fedora ;;
        *" ubuntu "*|*" debian "*) FAMILY=debian ;;
        *) FAMILY="" ;;
    esac
}

have() { command -v "$1" >/dev/null 2>&1; }

mingw_cc() {  # arch -> the compiler with the posix thread model, or nothing
    local t="$1-w64-mingw32" c
    for c in "$t-gcc-posix" "$t-gcc"; do
        if have "$c" && "$c" -v 2>&1 | grep -q "Thread model: posix"; then echo "$c"; return 0; fi
    done
    return 1
}

static_zlib() {  # arch -> the path of the static zlib of that MinGW, or nothing
    local t="$1-w64-mingw32" cc p
    cc="$(mingw_cc "$1")" || return 1
    p="$("$cc" -print-file-name=libz.a 2>/dev/null)"
    if [ -f "$p" ]; then echo "$p"; return 0; fi
    for p in "/usr/$t/lib/libz.a" "/usr/$t/sys-root/mingw/lib/libz.a"; do
        if [ -f "$p" ]; then echo "$p"; return 0; fi
    done
    return 1
}

tools_missing() {
    local m=()
    have makensis || m+=(makensis)
    have cmake || m+=(cmake)
    have make || m+=(make)
    have curl || m+=(curl)
    have python3 || m+=(python3)
    python3 -m pip --version >/dev/null 2>&1 || m+=(pip)
    local a
    for a in x86_64 i686; do
        mingw_cc "$a" >/dev/null || m+=("mingw-$a")
        static_zlib "$a" >/dev/null || m+=("zlib-$a")
    done
    echo "${m[*]:-}"
}

install_deps() {
    local sudo=""
    if [ "$(id -u)" -ne 0 ]; then
        have sudo || die "root rights are needed to install packages: run as root, install sudo, or install the tools by hand and use --skip-deps"
        sudo=sudo
    fi
    case "$FAMILY" in
        debian)
            say "installing packages with apt-get"
            $sudo apt-get update
            $sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
                mingw-w64 libz-mingw-w64-dev nsis cmake make curl ca-certificates python3 python3-pip osslsigncode file binutils
            ;;
        fedora)
            say "installing packages with dnf"
            $sudo dnf install -y mingw64-gcc mingw32-gcc mingw64-winpthreads-static mingw32-winpthreads-static \
                mingw64-zlib mingw32-zlib mingw64-zlib-static mingw32-zlib-static mingw64-binutils mingw32-binutils \
                mingw32-nsis cmake make curl ca-certificates python3 python3-pip osslsigncode file binutils
            ;;
    esac
}

say "checking this system"
detect_family
echo "system: $DISTRO_NAME"
[ -n "$FAMILY" ] || die "unsupported distribution. Supported: Fedora, Debian, Ubuntu, Linux Mint (and relatives). Needed: MinGW-w64 (x86_64 and i686, posix threads, with static zlib), NSIS (makensis), CMake, make, curl, Python 3 with pip"
echo "package manager family: $FAMILY"
MISSING="$(tools_missing)"
if [ -n "$MISSING" ]; then
    echo "missing: $MISSING"
    if [ "$SKIP_DEPS" -eq 1 ]; then die "missing tools and --skip-deps given"; fi
    install_deps
    MISSING="$(tools_missing)"
    [ -z "$MISSING" ] || die "still missing after the installation: $MISSING"
else
    echo "all tools are present"
fi

# ---- 2. the programs -----------------------------------------------------------------------------------------------------------
VERSION="$(sed -n 's/^project(opennmsmodem VERSION \([0-9][0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt" | head -n1)"
[ -n "$VERSION" ] || die "the version is not in CMakeLists.txt"
WORK="$SRC/build-windows"
[ "$CLEAN" -eq 1 ] && rm -rf "$WORK"
STAGE="$WORK/stage"
rm -rf "$STAGE"; mkdir -p "$STAGE/x64" "$STAGE/x86" "$STAGE/redist" "$OUT" "$CACHE"

ALLOWED_DLLS=" kernel32.dll advapi32.dll avrt.dll iphlpapi.dll msvcrt.dll ole32.dll oleaut32.dll setupapi.dll ws2_32.dll user32.dll shell32.dll psapi.dll "
# Functions that a Windows 7 kernel does not export (the precise clock is looked up at run time).
NEWER_API='GetSystemTimePreciseAsFileTime|WaitOnAddress|SetThreadDescription|PrefetchVirtualMemory|GetCurrentPackageId|CreateFile2|GetOverlappedResultEx'

build_arch() {  # arch(x86_64|i686) stage-folder
    local arch="$1" dest="$2" bdir="$WORK/$1" zlib objdump strip
    local t="$arch-w64-mingw32"
    zlib="$(static_zlib "$arch")"
    objdump="$t-objdump"; strip="$t-strip"
    say "building opennmsmodem.exe for $arch (Windows 7 or later)"
    cmake -S "$SRC" -B "$bdir" -DCMAKE_TOOLCHAIN_FILE="$SRC/cmake/toolchain-mingw-w64.cmake" -DOPENNMSMODEM_MINGW_ARCH="$arch" \
        -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_TESTS=OFF -DOPENNMSMODEM_WINDOWS_MIN="$WINDOWS_MIN" \
        -DZLIB_LIBRARY="$zlib" -DCMAKE_EXE_LINKER_FLAGS="-static -static-libgcc" >"$WORK/$arch-configure.log" 2>&1 \
        || { tail -n 30 "$WORK/$arch-configure.log"; die "configuring $arch failed"; }
    cmake --build "$bdir" -j"$JOBS" --target opennmsmodem >"$WORK/$arch-build.log" 2>&1 \
        || { tail -n 40 "$WORK/$arch-build.log"; die "building $arch failed"; }
    local exe="$bdir/opennmsmodem.exe"
    [ -f "$exe" ] || die "$exe was not built"
    "$strip" -o "$dest/opennmsmodem.exe" "$exe"

    # The program must start on Windows 7: only system DLLs, and none of the functions that Windows 8 or later added.
    local dlls bad="" d
    dlls="$("$objdump" -p "$dest/opennmsmodem.exe" | sed -n 's/^[[:space:]]*DLL Name: //p' | tr 'A-Z' 'a-z')"
    for d in $dlls; do
        case "$ALLOWED_DLLS" in *" $d "*) ;; *) bad="$bad $d" ;; esac
    done
    [ -z "$bad" ] || die "$arch: the program imports DLLs that Windows 7 does not have or that would have to be shipped:$bad"
    if "$objdump" -p "$dest/opennmsmodem.exe" | grep -Eq "[[:space:]]($NEWER_API)\$"; then
        die "$arch: the program imports a function that Windows 7 lacks ($("$objdump" -p "$dest/opennmsmodem.exe" | grep -Eo "($NEWER_API)\$" | sort -u | tr '\n' ' '))"
    fi
    echo "$arch: $(file -b "$dest/opennmsmodem.exe" | cut -d, -f1-2); imports:$(echo " $dlls" | tr '\n' ' ')"
    if have wine; then
        if WINEDEBUG=-all timeout 90 wine "$dest/opennmsmodem.exe" --features >"$WORK/$arch-wine.log" 2>&1; then
            echo "$arch: runs under Wine: $(head -n1 "$WORK/$arch-wine.log")"
        else
            echo "$arch: warning: the program did not run under Wine (see $WORK/$arch-wine.log)"
        fi
    fi
}

mkdir -p "$WORK"
build_arch x86_64 "$STAGE/x64"
build_arch i686 "$STAGE/x86"

# ---- 3. what the GUI needs on Windows ------------------------------------------------------------------------------------------
fetch() {  # url file md5
    local url="$1" file="$2" md5="$3" got
    if [ ! -s "$file" ]; then
        echo "downloading $url"
        curl -fL --retry 3 --connect-timeout 30 -o "$file.part" "$url" || { rm -f "$file.part"; die "cannot download $url"; }
        mv "$file.part" "$file"
    fi
    got="$(md5sum "$file" | cut -d' ' -f1)"
    if [ "$got" != "$md5" ]; then
        # The sum is only a first check: a Python installer is also accepted when it carries the Python Software Foundation signature.
        if have osslsigncode && osslsigncode verify "$file" 2>&1 | grep -q "Python Software Foundation"; then
            echo "warning: $(basename "$file") has MD5 $got, not the expected $md5, but it is signed by the Python Software Foundation"
        else
            rm -f "$file"
            die "$(basename "$file") has MD5 $got, expected $md5: the download was deleted (set PYTHON_MD5_X64 / PYTHON_MD5_X86 if python.org changed the files)"
        fi
    fi
}

DEFS=()
if [ "$WITH_PYTHON" -eq 1 ]; then
    say "fetching Python $PY_VER and the GUI wheels"
    fetch "$PY_URL/python-$PY_VER-amd64.exe" "$CACHE/python-$PY_VER-amd64.exe" "$PYTHON_MD5_X64"
    fetch "$PY_URL/python-$PY_VER.exe" "$CACHE/python-$PY_VER.exe" "$PYTHON_MD5_X86"
    cp "$CACHE/python-$PY_VER-amd64.exe" "$STAGE/redist/python-amd64.exe"
    cp "$CACHE/python-$PY_VER.exe" "$STAGE/redist/python-x86.exe"
    mkdir -p "$CACHE/wheels" "$STAGE/redist/wheels"
    python3 -m pip download -q --disable-pip-version-check --no-deps --only-binary=:all: --python-version 3.8 --implementation cp \
        --abi cp38 --platform win_amd64 -d "$CACHE/wheels" "${WHEELS[@]}" || die "cannot download the wheels ${WHEELS[*]}"
    cp "$CACHE"/wheels/*.whl "$STAGE/redist/wheels/"
    DEFS+=(-DHAVE_PYTHON "-DPYTHON_VERSION=$PY_VER")
fi
for a in x64 x86; do
    var="UCRT_MSU_${a^^}"
    if [ -n "${!var:-}" ]; then
        [ -f "${!var}" ] || die "$var: ${!var} is not a file"
        cp "${!var}" "$STAGE/redist/ucrt-$a.msu"
        DEFS+=("-DHAVE_UCRT_${a^^}")
    fi
done

say "collecting the GUI and the documents"
mkdir -p "$STAGE/gui"
( cd "$SRC/gui" && find . -type f ! -path './tests/*' ! -path '*/__pycache__/*' ! -name '*.pyc' -print0 | \
    while IFS= read -r -d '' f; do mkdir -p "$STAGE/gui/$(dirname "$f")"; cp "$f" "$STAGE/gui/$f"; done )
# The licence page of the installer needs a text file with a byte order mark so that NSIS reads it as UTF-8.
[ -f "$STAGE/gui/icons/opennmsmodem.ico" ] || die "gui/icons/opennmsmodem.ico is missing"
{ printf '\xef\xbb\xbf'; cat "$SRC/LICENSE.md"; } >"$STAGE/LICENSE.txt"
cat >"$STAGE/README-windows.txt" <<'TXT'
opennmsmodem on Windows
=======================

Start menu > opennmsmodem > opennmsmodem GUI opens the operator console. It starts opennmsmodem.exe (folder bin) for you.

Audio: the program uses WASAPI. In the GUI choose Modem > Settings > Audio backend "wasapi", press Scan, and pick the capture
and playback devices of your radio interface. Receiving can use the default capture device; transmitting needs "radio mode",
an explicit playback device and a PTT method (VOX, serial RTS/DTR, CM108 or rigctld). Test into a dummy load first.
On Windows 10 and 11 allow desktop programs to use the microphone: Settings > Privacy > Microphone.

Command line: Start menu > opennmsmodem > List audio devices, or run "bin\opennmsmodem.exe --help" in a command prompt.
The host ports (8300 and 8301) listen on 127.0.0.1 only, so no firewall rule is needed.

Python 3.8 (the last version that runs on Windows 7) was installed in the "python" folder for the GUI only. The
uninstaller removes it.
TXT

# ---- 4. the installer ----------------------------------------------------------------------------------------------------------
say "writing the installer script"
NSI="$WORK/opennmsmodem.nsi"
cat >"$NSI" <<'NSI'
; Generated by make_windows_installer.sh
Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"

!define APP "opennmsmodem"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP}"

Name "${APP} ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES\${APP}"
RequestExecutionLevel admin
ManifestSupportedOS all
ManifestDPIAware true
!define ICON "${STAGE}\gui\icons\opennmsmodem.ico"
Icon "${ICON}"
UninstallIcon "${ICON}"
SetCompressor /SOLID lzma
BrandingText "${APP} ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "FileDescription" "${APP} installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "MIT License"

Var PYDIR
Var PYEXE

!define MUI_ABORTWARNING
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGE}\LICENSE.txt"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!ifdef HAVE_PYTHON
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "$(STR_RUN_GUI)"
!define MUI_FINISHPAGE_RUN_FUNCTION LaunchGui
!endif
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\README-windows.txt"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Spanish"

LangString SEC_PREREQ ${LANG_ENGLISH} "Requirements (Windows update and Python runtime for the GUI)"
LangString SEC_PREREQ ${LANG_SPANISH} "Requisitos (actualización de Windows y Python para la interfaz)"
LangString SEC_MODEM ${LANG_ENGLISH} "opennmsmodem (the modem, command line)"
LangString SEC_MODEM ${LANG_SPANISH} "opennmsmodem (el módem, línea de comandos)"
LangString SEC_GUI ${LANG_ENGLISH} "GUI (operator console) and Start menu shortcuts"
LangString SEC_GUI ${LANG_SPANISH} "Interfaz gráfica (consola del operador) y accesos del menú Inicio"
LangString SEC_DESK ${LANG_ENGLISH} "Desktop shortcut"
LangString SEC_DESK ${LANG_SPANISH} "Acceso directo en el escritorio"
LangString STR_RUN_GUI ${LANG_ENGLISH} "Start the opennmsmodem GUI"
LangString STR_RUN_GUI ${LANG_SPANISH} "Iniciar la interfaz de opennmsmodem"
LangString STR_OLD_OS ${LANG_ENGLISH} "opennmsmodem needs Windows 7 Service Pack 1 or later. Setup cannot continue."
LangString STR_OLD_OS ${LANG_SPANISH} "opennmsmodem necesita Windows 7 Service Pack 1 o posterior. La instalación no puede continuar."
LangString STR_NO_UCRT ${LANG_ENGLISH} "This Windows 7 lacks the Universal C Runtime (update KB2999226), which Python needs. Install it with Windows Update and run Setup again. The modem will be installed, but the GUI will not start until then."
LangString STR_NO_UCRT ${LANG_SPANISH} "Este Windows 7 no tiene el Universal C Runtime (actualización KB2999226) que necesita Python. Instálelo con Windows Update y ejecute de nuevo la instalación. El módem se instalará, pero la interfaz no arrancará hasta entonces."
LangString STR_PY_FAIL ${LANG_ENGLISH} "Python could not be installed (error code in the details). The modem is installed, but the GUI will not start until Python 3.8 is available."
LangString STR_PY_FAIL ${LANG_SPANISH} "No se pudo instalar Python (código de error en los detalles). El módem queda instalado, pero la interfaz no arrancará hasta que Python 3.8 esté disponible."
LangString STR_REBOOT ${LANG_ENGLISH} "A Windows update was installed: restart the computer before you use the GUI."
LangString STR_REBOOT ${LANG_SPANISH} "Se instaló una actualización de Windows: reinicie el equipo antes de usar la interfaz."
LangString STR_DEVICES ${LANG_ENGLISH} "List audio devices"
LangString STR_DEVICES ${LANG_SPANISH} "Listar dispositivos de audio"
LangString STR_GUI ${LANG_ENGLISH} "opennmsmodem GUI"
LangString STR_GUI ${LANG_SPANISH} "opennmsmodem interfaz"
LangString STR_UNINST ${LANG_ENGLISH} "Uninstall opennmsmodem"
LangString STR_UNINST ${LANG_SPANISH} "Desinstalar opennmsmodem"

Function .onInit
    ${If} ${IsWin7}
    ${AndIfNot} ${AtLeastServicePack} 1
        MessageBox MB_OK|MB_ICONSTOP "$(STR_OLD_OS)"
        Abort
    ${EndIf}
    ${IfNot} ${AtLeastWin7}
        MessageBox MB_OK|MB_ICONSTOP "$(STR_OLD_OS)"
        Abort
    ${EndIf}
    ${If} ${RunningX64}
        SetRegView 64
        StrCpy $INSTDIR "$PROGRAMFILES64\${APP}"
    ${EndIf}
    ReadRegStr $0 HKLM "Software\${APP}" "InstallDir"
    ${If} $0 != ""
        StrCpy $INSTDIR $0
    ${EndIf}
    InitPluginsDir
FunctionEnd

; The requirements come first: the Windows update that Python needs, then Python with Tcl/Tk and pip in a folder of its own.
Section "!$(SEC_PREREQ)" SEC_PREREQ_ID
    SectionIn RO
    ${If} ${RunningX64}
        SetRegView 64
    ${EndIf}
    SetOutPath "$INSTDIR"
    StrCpy $PYDIR "$INSTDIR\python"
!ifdef HAVE_PYTHON
    ; Universal C Runtime on Windows 7.
    ${If} ${IsWin7}
        IfFileExists "$SYSDIR\ucrtbase.dll" ucrt_done
        StrCpy $1 ""
        ${If} ${RunningX64}
!ifdef HAVE_UCRT_X64
            File "/oname=$PLUGINSDIR\ucrt.msu" "${STAGE}\redist\ucrt-x64.msu"
            StrCpy $1 "$PLUGINSDIR\ucrt.msu"
!endif
        ${Else}
!ifdef HAVE_UCRT_X86
            File "/oname=$PLUGINSDIR\ucrt.msu" "${STAGE}\redist\ucrt-x86.msu"
            StrCpy $1 "$PLUGINSDIR\ucrt.msu"
!endif
        ${EndIf}
        ${If} $1 == ""
            MessageBox MB_OK|MB_ICONEXCLAMATION "$(STR_NO_UCRT)"
            Goto py_skip
        ${EndIf}
        DetailPrint "KB2999226"
        ${DisableX64FSRedirection}
        ExecWait '"$SYSDIR\wusa.exe" "$1" /quiet /norestart' $0
        ${EnableX64FSRedirection}
        ${If} $0 == 3010
            SetRebootFlag true
            MessageBox MB_OK|MB_ICONINFORMATION "$(STR_REBOOT)"
        ${EndIf}
        ucrt_done:
    ${EndIf}

    ; Python 3.8 for the GUI, in its own folder (the uninstaller needs the installer that made it, so it stays in redist).
    SetOutPath "$INSTDIR\redist"
    ${If} ${RunningX64}
        File "/oname=python-setup.exe" "${STAGE}\redist\python-amd64.exe"
    ${Else}
        File "/oname=python-setup.exe" "${STAGE}\redist\python-x86.exe"
    ${EndIf}
    StrCpy $PYEXE "$INSTDIR\redist\python-setup.exe"
    IfFileExists "$PYDIR\pythonw.exe" py_ready
    DetailPrint "Python ${PYTHON_VERSION}"
    ExecWait '"$PYEXE" /quiet InstallAllUsers=1 TargetDir="$PYDIR" PrependPath=0 Shortcuts=0 AssociateFiles=0 Include_launcher=0 Include_test=0 Include_doc=0 Include_dev=0 Include_tcltk=1 Include_pip=1 CompileAll=0' $0
    DetailPrint "Python setup returned $0"
    ${If} $0 == 3010
        SetRebootFlag true
    ${ElseIf} $0 != 0
        ; Python may already exist elsewhere (error 1638): use the copy that Windows registered.
        ${If} ${RunningX64}
            SetRegView 64
        ${EndIf}
        ReadRegStr $2 HKLM "Software\Python\PythonCore\3.8\InstallPath" ""
        ${If} $2 == ""
            ReadRegStr $2 HKLM "Software\Python\PythonCore\3.8-32\InstallPath" ""
        ${EndIf}
        ${If} $2 != ""
        ${AndIf} ${FileExists} "$2\pythonw.exe"
            StrCpy $PYDIR $2
        ${Else}
            MessageBox MB_OK|MB_ICONEXCLAMATION "$(STR_PY_FAIL)"
            Goto py_skip
        ${EndIf}
    ${EndIf}
    py_ready:
    ; The wheels of CustomTkinter (the GUI also runs without them, with plain tkinter widgets).
    SetOutPath "$INSTDIR\redist\wheels"
    File "${STAGE}\redist\wheels\*.whl"
    nsExec::ExecToLog '"$PYDIR\python.exe" -m pip install --no-index --find-links "$INSTDIR\redist\wheels" --no-warn-script-location customtkinter darkdetect packaging'
    Pop $0
    RMDir /r "$INSTDIR\redist\wheels"
    py_skip:
!endif
    WriteRegStr HKLM "Software\${APP}" "PythonDir" "$PYDIR"
SectionEnd

Section "$(SEC_MODEM)" SEC_MODEM_ID
    SectionIn RO
    SetOutPath "$INSTDIR\bin"
    ${If} ${RunningX64}
        File "${STAGE}\x64\opennmsmodem.exe"
    ${Else}
        File "${STAGE}\x86\opennmsmodem.exe"
    ${EndIf}
    SetOutPath "$INSTDIR"
    File "${ICON}"
    File "${STAGE}\LICENSE.txt"
    File "${STAGE}\README-windows.txt"
    WriteRegStr HKLM "Software\${APP}" "InstallDir" "$INSTDIR"
    WriteUninstaller "$INSTDIR\uninstall.exe"
    WriteRegStr HKLM "${UNKEY}" "DisplayName" "${APP} ${VERSION}"
    WriteRegStr HKLM "${UNKEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKLM "${UNKEY}" "DisplayIcon" "$INSTDIR\opennmsmodem.ico"
    WriteRegStr HKLM "${UNKEY}" "Publisher" "opennms_group"
    WriteRegStr HKLM "${UNKEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "${UNKEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
    WriteRegDWORD HKLM "${UNKEY}" "NoModify" 1
    WriteRegDWORD HKLM "${UNKEY}" "NoRepair" 1
    SetShellVarContext all
    CreateDirectory "$SMPROGRAMS\${APP}"
    CreateShortCut "$SMPROGRAMS\${APP}\$(STR_DEVICES).lnk" "$SYSDIR\cmd.exe" '/k ""$INSTDIR\bin\opennmsmodem.exe" --list-devices --audio wasapi"' "$INSTDIR\opennmsmodem.ico" 0 SW_SHOWNORMAL "" ""
    CreateShortCut "$SMPROGRAMS\${APP}\README.lnk" "$INSTDIR\README-windows.txt"
    CreateShortCut "$SMPROGRAMS\${APP}\$(STR_UNINST).lnk" "$INSTDIR\uninstall.exe"
SectionEnd

Section "$(SEC_GUI)" SEC_GUI_ID
    SetOutPath "$INSTDIR\gui"
    File /r "${STAGE}\gui\*.*"
    ReadRegStr $PYDIR HKLM "Software\${APP}" "PythonDir"
    ${If} $PYDIR != ""
    ${AndIf} ${FileExists} "$PYDIR\pythonw.exe"
        nsExec::ExecToLog '"$PYDIR\python.exe" -m compileall -q "$INSTDIR\gui"'
        Pop $0
        SetShellVarContext all
        CreateShortCut "$SMPROGRAMS\${APP}\$(STR_GUI).lnk" "$PYDIR\pythonw.exe" '"$INSTDIR\gui\opennmsmodem_gui.py"' "$INSTDIR\opennmsmodem.ico" 0 SW_SHOWNORMAL "" ""
    ${EndIf}
SectionEnd

Section /o "$(SEC_DESK)" SEC_DESK_ID
    ReadRegStr $PYDIR HKLM "Software\${APP}" "PythonDir"
    SetShellVarContext all
    SetOutPath "$INSTDIR\gui"
    CreateShortCut "$DESKTOP\$(STR_GUI).lnk" "$PYDIR\pythonw.exe" '"$INSTDIR\gui\opennmsmodem_gui.py"' "$INSTDIR\opennmsmodem.ico" 0 SW_SHOWNORMAL "" ""
SectionEnd

Function LaunchGui
    SetShellVarContext all
    ; Explorer starts it with the rights of the user, not those of the installer.
    Exec '"$WINDIR\explorer.exe" "$SMPROGRAMS\${APP}\$(STR_GUI).lnk"'
FunctionEnd

Section "Uninstall"
    ${If} ${RunningX64}
        SetRegView 64
    ${EndIf}
    SetShellVarContext all
    ; The Python that Setup installed is removed with the installer that made it.
    ReadRegStr $PYDIR HKLM "Software\${APP}" "PythonDir"
    ${If} $PYDIR == "$INSTDIR\python"
    ${AndIf} ${FileExists} "$INSTDIR\redist\python-setup.exe"
        ExecWait '"$INSTDIR\redist\python-setup.exe" /uninstall /quiet'
    ${EndIf}
    Delete "$SMPROGRAMS\${APP}\*.lnk"
    RMDir "$SMPROGRAMS\${APP}"
    Delete "$DESKTOP\$(STR_GUI).lnk"
    RMDir /r "$INSTDIR\gui"
    RMDir /r "$INSTDIR\bin"
    RMDir /r "$INSTDIR\redist"
    RMDir /r "$INSTDIR\python"
    Delete "$INSTDIR\opennmsmodem.ico"
    Delete "$INSTDIR\LICENSE.txt"
    Delete "$INSTDIR\README-windows.txt"
    Delete "$INSTDIR\uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKLM "${UNKEY}"
    DeleteRegKey HKLM "Software\${APP}"
SectionEnd
NSI

# NSIS reads the script as UTF-8 when it starts with a byte order mark (the Spanish texts have accents).
{ printf '\xef\xbb\xbf'; cat "$NSI"; } >"$NSI.bom" && mv "$NSI.bom" "$NSI"

SETUP="$OUT/opennmsmodem-$VERSION-setup.exe"
say "compiling the installer"
rm -f "$SETUP"
makensis -V2 "-DVERSION=$VERSION" "-DSTAGE=$STAGE" "-DOUTFILE=$SETUP" "${DEFS[@]+"${DEFS[@]}"}" "$NSI" >"$WORK/makensis.log" 2>&1 \
    || { tail -n 40 "$WORK/makensis.log"; die "makensis failed"; }
grep -i "warning" "$WORK/makensis.log" || true
[ -f "$SETUP" ] || die "the installer was not created"

say "done"
echo "installer: $SETUP ($(du -h "$SETUP" | cut -f1))"
echo "sha256:    $(sha256sum "$SETUP" | cut -d' ' -f1)"
echo "runs on:   Windows 7 SP1 (32 and 64 bits), Windows 10 (64 bits), Windows 11 (64 bits)"
