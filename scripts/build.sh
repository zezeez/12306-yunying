#!/usr/bin/env bash
# 一键构建 + 测试 + 静态门禁。
# 用法：scripts/build.sh [-h|--help]（构建参数全部通过环境变量传入，见 -h 输出）。
#
# 支持三类工具链（自动检测，也可强制指定）：
#   - mingw  ：Windows + MinGW（make 程序 mingw32-make），Qt 为 win32-g++ 构建
#   - msvc   ：Windows + MSVC（make 程序 nmake），Qt 为 win32-msvc 构建
#   - native ：Linux（gcc/clang + make）/ macOS（clang + make），Qt 用系统 qmake
#
# 工具链选择优先级（从高到低）：
#   1. 环境变量 TOOLCHAIN 显式指定（mingw / msvc / native）；
#   2. QT_DIR 显式指定时，用 `qmake -query QMAKE_SPEC` 判断 Qt 构建风味；
#   3. 从当前 PATH 探测 qmake，按它的 QMAKE_SPEC 归类；
#   4. 常见默认安装位置扫描（C:/Qt、D:/Qt、~/Qt、/opt/Qt、/Applications/Qt 等）。
# Windows 上 MinGW 与 MSVC 两套 Qt 同时存在时默认选 MinGW（与 docs/qt-toolchain.md、
# CI 的约定一致）；本机只装了 MSVC Qt 时自动选 MSVC。
#
# MSVC 环境不走 vcvars64.bat：vcvars 依赖 reg.exe 查询安装位置，在受限环境会被拦；
# 这里直接探测 Visual Studio 目录 + Windows SDK 目录拼出 INCLUDE/LIB/PATH（已实测可编译）。
# Git Bash 细节：PATH 用 POSIX 形式（bash 自己解析），INCLUDE/LIB 用 Windows 分号形式
# （MSYS 不改写非 PATH 环境变量）；给 nmake 传 /NOLOGO 等参数时必须带
# MSYS2_ARG_CONV_EXCL='*'，否则 MSYS 会把 "/NOLOGO" 改写成磁盘上的路径。
#
# 常用环境变量：
#   TOOLCHAIN=mingw|msvc|native  强制工具链（默认自动检测）
#   QT_DIR=/path/to/qt           Qt 构建目录（含 bin/qmake）
#   MINGW_DIR=/path/to/mingw     MinGW 工具链目录（MinGW 模式用）
#   VS_DIR=/path/to/VisualStudio Visual Studio 安装根目录（MSVC 模式用，含 VC/Tools/MSVC）
#   CONFIG=debug|release         默认 release
#   BUILD_DIR=build-xxx          自定义构建目录（默认 build-${CONFIG}）
#   INCREMENTAL=1                增量构建（保留构建目录与 qmake 配置，日常修复用）
#   JOBS=8                       并行度（MinGW/native 传给 make -j；MSVC 转成 CL=/MP<N>）
#   SKIP_BUILD=1                 只跑门禁（跳过编译与测试）
#   SKIP_GATES=1                 跳过静态门禁
#   ALLOW_WARNINGS=1             有编译警告时不判失败（默认 MSVC=1、MinGW=0，原因见下方注释）
# 版本要求与 CI 对齐，见 docs/qt-toolchain.md（Qt 版本单一来源）。
set -euo pipefail

CONFIG="${CONFIG:-release}"
JOBS="${JOBS:-8}"
TOOLCHAIN="${TOOLCHAIN:-}"

ROOT="${BUILD_SH_ROOT:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"

print_help() {
    cat <<EOF
用法: scripts/build.sh [选项]

自动检测编译工具链（也可强制指定），依次执行编译 → 静态门禁 → 全部测试套件。
除 -h/--help 外不接受位置参数，构建行为全部通过环境变量配置。

选项:
  -h, --help                 打印本帮助并退出（不执行构建）

环境变量:
  TOOLCHAIN=mingw|msvc|native  强制工具链（默认自动检测）
  QT_DIR=/path/to/qt          Qt 安装目录（含 bin/qmake），按 qmake 自动识别工具链
  MINGW_DIR=/path/to/mingw    MinGW 工具链根目录（MinGW 模式用，缺省从 g++ 自动定位）
  VS_DIR=/path/to/vs          Visual Studio 安装根目录（MSVC 模式用，含 VC/Tools/MSVC）
  WIN_SDK_DIR=/path/to/sdk    Windows SDK 根目录（默认 C:/Program Files (x86)/Windows Kits/10）
  WIN_SDK_VERSION=10.0.xxxxx.0  指定 Windows SDK 版本（默认取目录中最新版本）
  CONFIG=release|debug        构建类型（默认 release）
  BUILD_DIR=dir               构建输出目录（默认 build-\${CONFIG}）
  JOBS=8                      并行编译数（默认取 CPU 核数；MSVC 优先用 jom 跨目标并行）
  USE_JOM=0                   MSVC 下禁用 jom、回退 nmake + CL=-MP<N>
  JOM=/path/to/jom            指定 jom 可执行文件（默认自动在 PATH 与 Qt Tools 下查找）
  INCREMENTAL=1               纯增量构建，不执行 qmake；若顶层工程清单比 Makefile 新则提示改用 QMAKE=1
  QMAKE=1                     保留已编译 .obj，强制 qmake -r 刷新全部 Makefile 后增量补编（修配置不同步）
  SKIP_BUILD=1                跳过编译与测试，只跑静态门禁
  SKIP_GATES=1                跳过静态门禁
  ALLOW_WARNINGS=0|1          有编译警告是否放行（默认 MSVC=1、MinGW/native=0）
  PYTHON=/path/to/python      指定运行静态门禁的 Python 解释器

示例:
  scripts/build.sh
  TOOLCHAIN=msvc JOBS=12 scripts/build.sh
  QT_DIR=/path/to/qt CONFIG=debug INCREMENTAL=1 scripts/build.sh
  SKIP_BUILD=1 scripts/build.sh
EOF
}

for arg in "$@"; do
    case "$arg" in
        -h|--help)
            print_help
            exit 0
            ;;
        *)
            echo "错误：不支持的参数 '${arg}'。构建选项请用环境变量传入；运行 scripts/build.sh -h 查看说明。" >&2
            exit 2
            ;;
    esac
done

# 防运行期改写保护：bash 按字节偏移边读边执行脚本，若构建途中源文件被编辑（哪怕在别处插入几行），
# 后续读取会从错位偏移开始解析，报莫名其妙的 syntax error（如 unexpected token 'FAIL!'）。
# 复制一份自身到临时文件执行副本，源文件中途被改也不影响本次运行；跑完清理副本并原样透传退出码。
if [ -z "${BUILD_SH_RUNNING_COPY:-}" ]; then
    _script_copy="$(mktemp "${TMPDIR:-/tmp}/yunying-build-XXXXXX.sh")" || exit 1
    cp "${BASH_SOURCE[0]}" "${_script_copy}" || { rm -f "${_script_copy}"; exit 1; }
    _copy_rc=0
    ( BUILD_SH_RUNNING_COPY=1 BUILD_SH_ROOT="${ROOT}" bash "${_script_copy}" "$@" ) || _copy_rc=$?
    rm -f "${_script_copy}"
    exit "${_copy_rc}"
fi

uname_s="$(uname -s)"
case "${uname_s}" in
    MINGW*|MSYS*|CYGWIN*) PLATFORM="windows" ;;
    Darwin*)              PLATFORM="macos" ;;
    *)                    PLATFORM="linux" ;;
esac

# Windows 路径（C:/x 或 C:\x）→ POSIX（/c/x）。无 cygpath 时用 sed 兜底。
to_posix_path() {
    local p="$1"
    if command -v cygpath >/dev/null 2>&1; then
        local converted
        if converted="$(cygpath -u "$p" 2>/dev/null)" && [ -n "$converted" ]; then
            printf '%s' "$converted"
            return 0
        fi
    fi
    if [[ "$p" =~ ^([A-Za-z]):[\\/](.*)$ ]]; then
        local drive rest
        drive="$(printf '%s' "${BASH_REMATCH[1]}" | tr '[:upper:]' '[:lower:]')"
        rest="${BASH_REMATCH[2]//\\//}"
        printf '/%s/%s' "$drive" "$rest"
        return 0
    fi
    printf '%s' "$p"
}

# POSIX 路径 → Windows 盘符形式（C:/x），供 MSVC INCLUDE/LIB 使用。
# 注意必须转成混合斜杠（C:/...）而不是反斜杠，避免 bash 双引号转义问题。
to_win_path() {
    local p="$1"
    if command -v cygpath >/dev/null 2>&1; then
        local converted
        if converted="$(cygpath -m "$p" 2>/dev/null)" && [ -n "$converted" ]; then
            printf '%s' "$converted"
            return 0
        fi
    fi
    if [[ "$p" =~ ^/([A-Za-z])/(.*)$ ]]; then
        printf '%s:/%s' "${BASH_REMATCH[1]}" "${BASH_REMATCH[2]}"
        return 0
    fi
    printf '%s' "$p"
}

# qmake 对应的 Qt 构建风味，归类成 mingw / msvc / native；读不到返回 1。
qmake_flavor() {
    local spec
    spec="$("$1" -query QMAKE_SPEC 2>/dev/null || true)"
    case "$spec" in
        win32-g++*)    printf 'mingw' ;;
        win32-msvc*)   printf 'msvc' ;;
        win32*)        return 1 ;;
        linux*|darwin*|macx*) printf 'native' ;;
        *)             return 1 ;;
    esac
}

# 候选 qmake 列表（去重）。顺序即优先级：显式 QT_DIR → PATH → 常见安装根目录。
collect_qmake_candidates() {
    local base q
    if [ -n "${QT_DIR:-}" ]; then
        QT_DIR="$(to_posix_path "${QT_DIR}")"
        printf '%s\n' "${QT_DIR}/bin/qmake"
    fi
    if q="$(command -v qmake 2>/dev/null)" && [ -n "$q" ]; then
        printf '%s\n' "$q"
    fi
    # 常见 Qt 安装根目录（Windows 盘符、Unix 常见位置与 Homebrew 前缀）。
    for base in /c/Qt /d/Qt /e/Qt "${HOME:-/nonexistent}/Qt" /opt/Qt /Applications/Qt \
                /opt/homebrew/opt /usr/local/opt; do
        [ -d "$base" ] || continue
        find "$base" -maxdepth 4 -type f \( -name qmake -o -name qmake.exe \) -path '*/bin/*' 2>/dev/null
    done
}

# 为指定工具链挑一个 qmake：命中时回写全局 QT_DIR（不能放在 $( ) 里调用，
# 否则子 shell 对 QT_DIR 的赋值不会传回主进程）。
pick_qmake_for() {
    local want="$1" q flavor
    while IFS= read -r q; do
        [ -n "$q" ] || continue
        # qmake 无后缀时补 .exe（Git Bash 的 command -v 有时给无后缀路径）
        if [ ! -x "$q" ] && [ -x "${q}.exe" ]; then q="${q}.exe"; fi
        [ -x "$q" ] || continue
        flavor="$(qmake_flavor "$q" || true)"
        if [ "$flavor" = "$want" ]; then
            QT_DIR="$(cd "$(dirname "$q")/.." && pwd)"
            return 0
        fi
    done < <(collect_qmake_candidates | awk '!seen[$0]++')
    return 1
}

# ---- 工具链自动检测 ----
if [ -z "$TOOLCHAIN" ]; then
    if [ -n "${QT_DIR:-}" ]; then
        QT_DIR="$(to_posix_path "${QT_DIR}")"
        qtmp="${QT_DIR}/bin/qmake"
        [ -x "$qtmp" ] || qtmp="${qtmp}.exe"
        if [ ! -x "$qtmp" ]; then
            echo "错误：QT_DIR=${QT_DIR} 下找不到 bin/qmake。" >&2
            exit 1
        fi
        TOOLCHAIN="$(qmake_flavor "$qtmp" || true)"
        if [ -z "$TOOLCHAIN" ]; then
            echo "错误：无法识别 QT_DIR 的 Qt 构建平台（QMAKE_SPEC 非 win32-g++/win32-msvc/linux/mac）。" >&2
            exit 1
        fi
    elif [ "${PLATFORM}" != "windows" ]; then
        TOOLCHAIN="native"
    else
        # Windows 自动模式：PATH 里的 qmake 优先；同时存在 MinGW/MSVC 时默认 MinGW。
        TOOLCHAIN=""
        if q="$(command -v qmake 2>/dev/null)"; then
            flavor="$(qmake_flavor "$q" || true)"
            [ -n "$flavor" ] && TOOLCHAIN="$flavor"
        fi
        if [ -z "$TOOLCHAIN" ]; then
            QT_DIR="${QT_DIR:-}"
            if pick_qmake_for mingw; then
                TOOLCHAIN="mingw"
            elif pick_qmake_for msvc; then
                TOOLCHAIN="msvc"
            else
                echo "错误：在 PATH 与常见安装目录都没找到可用的 Qt qmake。" >&2
                echo "  请设置 QT_DIR=/path/to/qt（含 bin/qmake）。" >&2
                exit 1
            fi
        fi
    fi
fi

# 校验 TOOLCHAIN 取值与当前平台兼容。
case "$TOOLCHAIN" in
    mingw|msvc)
        if [ "${PLATFORM}" != "windows" ]; then
            echo "错误：TOOLCHAIN=${TOOLCHAIN} 仅适用于 Windows，当前平台是 ${PLATFORM}。" >&2
            exit 1
        fi
        ;;
    native) ;;
    *)
        echo "错误：未知的 TOOLCHAIN='${TOOLCHAIN}'（可选 mingw / msvc / native）。" >&2
        exit 1
        ;;
esac

# ---- 按工具链准备环境 ----
MINGW_DIR="${MINGW_DIR:-}"
SDK_DIR=""
SDK_VER=""

# 目录列表取版本号最大的一项（按 sort -V 比较，兼容 14.44.x 与 14.5x.x）。
latest_subdir() {
    ls -1d "$1"/*/ 2>/dev/null | sort -V | tail -1
}

setup_mingw() {
    if ! pick_qmake_for mingw; then
        echo "错误：找不到 MinGW 构建的 qmake。请设置 QT_DIR 指向 mingw_64 目录。" >&2
        exit 1
    fi
    if [ -z "$MINGW_DIR" ]; then
        # PATH 里的 gcc → Qt 自带 mingw → 常见安装目录
        if g="$(command -v gcc 2>/dev/null)" && [ -n "$g" ]; then
            MINGW_DIR="$(cd "$(dirname "$g")/.." && pwd)"
        else
            for base in /c/Qt/Tools /d/Qt/Tools "${HOME:-/nonexistent}/Qt/Tools"; do
                d="$(latest_subdir "$base/mingw*")" || true
                if [ -n "$d" ] && [ -d "${d}/bin" ]; then
                    MINGW_DIR="$(cd "$d" && pwd)"
                    break
                fi
            done
        fi
    fi
    MINGW_DIR="$(to_posix_path "$MINGW_DIR")"
    # Qt bin 与 MinGW bin 前置（qmake 生成的 Makefile 用相对 PATH 调 moc/uic）。
    if [ -n "$MINGW_DIR" ]; then
        export PATH="${QT_DIR}/bin:${MINGW_DIR}/bin:${PATH}"
    else
        export PATH="${QT_DIR}/bin:${PATH}"
    fi
    for tool in qmake mingw32-make; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "错误：找不到 $tool。当前 QT_DIR=${QT_DIR}，MINGW_DIR=${MINGW_DIR:-<空>}。" >&2
            exit 1
        fi
    done
    MAKE_KIND="mingw32-make"
    ALLOW_WARNINGS="${ALLOW_WARNINGS:-0}"
}

setup_msvc() {
    if ! pick_qmake_for msvc; then
        echo "错误：找不到 MSVC 构建的 qmake。请设置 QT_DIR 指向 msvc20xx_64 目录（或 TOOLCHAIN=mingw）。" >&2
        exit 1
    fi
    local msvc_root="" vs_root="" vswhere=""
    if [ -n "${VS_DIR:-}" ]; then
        vs_root="$(to_posix_path "${VS_DIR}")"
    fi
    # 1. VS_DIR 显式指定；2. vswhere（原生 exe，不依赖 reg.exe）；3. 默认安装目录扫描。
    if [ -z "$vs_root" ]; then
        vswhere="/c/Program Files (x86)/Microsoft Visual Studio/Installer/vswhere.exe"
        if [ -x "$vswhere" ]; then
            local found
            found="$("$vswhere" -latest -products '*' -requires Microsoft.VisualCpp.Tools.Host.x86.Target.x64 -property installationPath 2>/dev/null || true)"
            [ -z "$found" ] && found="$("$vswhere" -latest -products '*' -property installationPath 2>/dev/null || true)"
            if [ -n "$found" ]; then
                vs_root="$(to_posix_path "$found")"
            fi
        fi
    fi
    if [ -n "$vs_root" ]; then
        msvc_root="$(latest_subdir "${vs_root}/VC/Tools/MSVC" || true)"
    fi
    if [ -z "$msvc_root" ]; then
        for base in "/c/Program Files/Microsoft Visual Studio" "/d/Program Files/Microsoft Visual Studio"; do
            [ -d "$base" ] || continue
            # 形如 <base>/<年份>/<版本>/VC/Tools/MSVC/<工具集版本>，取版本号最大的那个。
            while IFS= read -r d; do
                [ -n "$d" ] && msvc_root="${d%/}"
            done < <(ls -1d "$base"/*/*/VC/Tools/MSVC/*/ 2>/dev/null | sort -V)
        done
    fi
    if [ -z "$msvc_root" ] || [ ! -f "${msvc_root}/bin/Hostx64/x64/nmake.exe" ]; then
        echo "错误：找不到 MSVC 工具集目录（含 VC/Tools/MSVC/<版本>/bin/Hostx64/x64/nmake.exe）。" >&2
        echo "  可设置 VS_DIR='C:/Program Files/Microsoft Visual Studio/<年份>/<版本>'。" >&2
        exit 1
    fi
    msvc_root="${msvc_root%/}"

    local sdk_root="${WIN_SDK_DIR:-/c/Program Files (x86)/Windows Kits/10}"
    sdk_root="$(to_posix_path "$sdk_root")"
    if [ -n "${WIN_SDK_VERSION:-}" ]; then
        SDK_VER="${WIN_SDK_VERSION}"
    else
        SDK_VER="$(basename "$(latest_subdir "${sdk_root}/Include" || true)")"
    fi
    if [ -z "$SDK_VER" ] || [ ! -d "${sdk_root}/Include/${SDK_VER}" ]; then
        echo "错误：找不到 Windows SDK 头文件目录（${sdk_root}/Include/<版本>/ucrt）。" >&2
        echo "  可设置 WIN_SDK_DIR 与 WIN_SDK_VERSION。" >&2
        exit 1
    fi
    SDK_DIR="$sdk_root"

    local msvinc msvlib msvbin sdkinc sdklib
    msvinc="$(to_win_path "${msvc_root}/include")"
    msvlib="$(to_win_path "${msvc_root}/lib/x64")"
    msvbin="$(to_win_path "${msvc_root}/bin/Hostx64/x64")"
    sdkinc="$(to_win_path "${sdk_root}/Include/${SDK_VER}")"
    sdklib="$(to_win_path "${sdk_root}/Lib/${SDK_VER}")"
    export INCLUDE="${msvinc};${sdkinc}/ucrt;${sdkinc}/shared;${sdkinc}/um;${sdkinc}/winrt"
    export LIB="${msvlib};${sdklib}/ucrt/x64;${sdklib}/um/x64"
    # PATH 用 POSIX 形式给 bash 查找 nmake/cl/rc，MSYS 调子进程时自动转成 Windows 形式。
    export PATH="${QT_DIR}/bin:${msvc_root}/bin/Hostx64/x64:${sdk_root}/bin/${SDK_VER}/x64:${PATH}"

    for tool in qmake nmake cl; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "错误：环境准备后仍找不到 $tool（MSVC=${msvc_root}）。" >&2
            exit 1
        fi
    done
    MAKE_KIND="nmake"
    # common.pri 说明：MSVC 侧 /W4 警告数尚未清零、未开 /WX，故 MSVC 默认警告只统计
    # 不判失败（可用 ALLOW_WARNINGS=0 收紧）。MinGW 侧维持 0 警告硬要求。
    ALLOW_WARNINGS="${ALLOW_WARNINGS:-1}"
    # 注意用 "-MP" 而不是 "/MP"：CL 环境变量值若以 "/" 开头，MSYS 会把它当 POSIX 路径
    # 改写成 ".../PortableGit/MP12" 传给 cl（实测踩坑）。
    MSVC_CL_FLAGS="-MP${JOBS}"
}

setup_native() {
    if ! pick_qmake_for native; then
        echo "错误：找不到 native 平台的 qmake。请设置 QT_DIR 或把 qmake 加入 PATH。" >&2
        exit 1
    fi
    export PATH="${QT_DIR}/bin:${PATH}"
    # 测试可执行文件动态链接 Qt 库，确保运行时找得到（macOS 主要依赖 rpath，这里是兜底）。
    if [ "${PLATFORM}" = "linux" ]; then
        export LD_LIBRARY_PATH="${QT_DIR}/lib:${LD_LIBRARY_PATH:-}"
    elif [ "${PLATFORM}" = "macos" ]; then
        export DYLD_FALLBACK_LIBRARY_PATH="${QT_DIR}/lib:${DYLD_FALLBACK_LIBRARY_PATH:-}"
    fi
    if ! command -v make >/dev/null 2>&1; then
        echo "错误：找不到 make（Linux 请安装 build-essential，macOS 请安装 Xcode Command Line Tools）。" >&2
        exit 1
    fi
    MAKE_KIND="make"
    ALLOW_WARNINGS="${ALLOW_WARNINGS:-0}"
}

case "$TOOLCHAIN" in
    mingw)  setup_mingw ;;
    msvc)   setup_msvc ;;
    native) setup_native ;;
esac

BUILD_DIR="${BUILD_DIR:-build-${CONFIG}}"

# 统一执行 make 入口（在 ${BUILD_DIR} 内调用）。
run_make() {
    case "$MAKE_KIND" in
        nmake)      MSYS2_ARG_CONV_EXCL='*' nmake /NOLOGO "$@" ;;
        mingw32-make) mingw32-make "$@" ;;
        *)          make "$@" ;;
    esac
}


# 编译输出里的错误/警告判定（不同编译器格式不同）。
# MinGW: "file.cpp:12:3: error: ..." / "warning: ..."
# MSVC : "file.cpp(12): error C2065: ..." / "warning C..."，链接错误 "error LNK..."，
#        nmake 自身错误 "NMAKE : fatal error U1077"。
# 注：MSVC 的 "warning D9025（选项覆盖提示）" 已由 common.pri 改写
# QMAKE_CXXFLAGS_WARN_ON 消除；这里仍不把 D9025 计入代码告警统计，避免工具链差异误报。
build_has_errors() {
    # 加 -a：cl/link 输出里可能混入 NUL 字节，否则 grep 只当二进制文件报 matches。
    if [ "$MAKE_KIND" = "nmake" ]; then
        grep -aqE "error C[0-9]+|fatal error|error LNK[0-9]+|U1077" "$1"
    else
        grep -aqE "error:" "$1"
    fi
}

build_warnings() {
    # grep 无匹配返回 1，在 set -o pipefail + set -e 下会让 $( ) 赋值直接退出脚本，必须 || true。
    if [ "$MAKE_KIND" = "nmake" ]; then
        grep -aE "warning (C|LNK)[0-9]+" "$1" | sort | uniq | wc -l || true
    else
        grep -acE "warning:" "$1" || true
    fi
}

# 找一个能用的 Python（Windows 上 `python` 可能是应用商店的假 stub）。
pick_python() {
    for cand in "${PYTHON:-}" python3 python; do
        [ -n "${cand}" ] || continue
        if "${cand}" -c "import sys" >/dev/null 2>&1; then
            printf '%s' "${cand}"
            return 0
        fi
    done
    return 1
}

fail=0
step() { printf '\n\033[1m== %s\033[0m\n' "$1"; }

echo "平台: ${PLATFORM}  工具链: ${TOOLCHAIN} (${MAKE_KIND})  配置: ${CONFIG}"
echo "qmake: $(command -v qmake)  构建目录: ${BUILD_DIR}"

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    # 防呆：同一个构建目录混用不同工具链（MinGW Makefile 给 nmake 跑）会出诡异错误。
    stamp="${ROOT}/${BUILD_DIR}/.build-toolchain"
    prev="$(cat "$stamp" 2>/dev/null || true)"
    if { [ "${INCREMENTAL:-0}" = "1" ] || [ "${QMAKE:-0}" = "1" ]; } && [ -n "$prev" ] && [ "$prev" != "$TOOLCHAIN" ]; then
        echo "错误：构建目录 ${BUILD_DIR} 先前用 ${prev} 配置，当前请求 ${TOOLCHAIN}。" >&2
        echo "  请去掉 INCREMENTAL=1/QMAKE=1 重新全量配置，或用 BUILD_DIR=build-${TOOLCHAIN}-${CONFIG} 分开目录。" >&2
        exit 1
    fi
    top_mk="${ROOT}/${BUILD_DIR}/Makefile"
    if [ "${QMAKE:-0}" = "1" ]; then
        # QMAKE=1：保留已编译 .obj，强制递归重配 qmake Makefile 后增量补编（不做全量重编）。
        step "QMAKE=1 强制刷新 qmake 配置并增量构建（${TOOLCHAIN} / ${CONFIG}）"
        mkdir -p "${ROOT}/${BUILD_DIR}"
        (cd "${ROOT}/${BUILD_DIR}" && qmake -r "${ROOT}/yunying.pro" "CONFIG+=${CONFIG}" CONFIG-=debug_and_release) || exit 1
    elif [ "${INCREMENTAL:-0}" = "1" ]; then
        # 纯增量完全不碰 qmake；顶层 Makefile 缺失或 SUBDIRS 清单比它新时提前拦截并提示。
        if [ ! -f "${top_mk}" ]; then
            echo "错误：构建目录 ${BUILD_DIR} 尚无顶层 Makefile，无法直接增量构建。" >&2
            echo "  请先执行：QMAKE=1 bash scripts/build.sh（或去掉 INCREMENTAL=1 全量构建）" >&2
            exit 1
        fi
        if [ "${ROOT}/yunying.pro" -nt "${top_mk}" ] || [ "${ROOT}/tests/tests.pro" -nt "${top_mk}" ]; then
            echo "错误：检测到工程清单（yunying.pro / tests/tests.pro）比顶层 Makefile 新，纯增量模式未同步 qmake 配置。" >&2
            echo "  为避免子工程漏编或库依赖缺失，请先执行：QMAKE=1 bash scripts/build.sh" >&2
            echo "  （QMAKE=1 只刷新 qmake Makefile 并保留已有 .obj 增量补编，不会全量重编）" >&2
            exit 1
        fi
        step "增量构建（${TOOLCHAIN} / ${CONFIG}，不执行 qmake）"
    else
        step "清理构建目录并全量配置（${TOOLCHAIN} / ${CONFIG}）"
        rm -rf "${ROOT}/${BUILD_DIR}"
        mkdir -p "${ROOT}/${BUILD_DIR}"
        (cd "${ROOT}/${BUILD_DIR}" && qmake "${ROOT}/yunying.pro" "CONFIG+=${CONFIG}" CONFIG-=debug_and_release) || exit 1
    fi
    printf '%s\n' "$TOOLCHAIN" > "$stamp"

    step "编译（${MAKE_KIND}，并行度 ${JOBS}）"
    # F39：make 的退出码必须独立判定（不能放进管道末尾被 grep/tee 的成功码掩盖）。
    make_status=0
    if [ "$MAKE_KIND" = "nmake" ]; then
        # nmake 自身串行调度子目录（28 个测试目标会一个个排队编链）；jom 可跨子目标
        # 并行执行 moc/cl/link。USE_JOM=0 可强制回退 nmake；JOM=/path/to/jom 可指定路径。
        jom_bin=""
        if [ "${USE_JOM:-1}" != "0" ]; then
            qt_bins="$(dirname "$(command -v qmake)")"
            for cand in "${JOM:-}" jom \
                        "${qt_bins}/../../../Tools/QtCreator/bin/jom/jom.exe" \
                        "${qt_bins}/../../Tools/QtCreator/bin/jom/jom.exe" \
                        "${qt_bins}/../Tools/QtCreator/bin/jom/jom.exe"; do
                [ -n "${cand}" ] || continue
                if command -v "${cand}" >/dev/null 2>&1; then
                    jom_bin="${cand}"
                    break
                elif [ -x "${cand}" ]; then
                    jom_bin="${cand}"
                    break
                fi
            done
        fi
        (
            cd "${ROOT}/${BUILD_DIR}"
            if [ -n "${jom_bin}" ]; then
                # jom 已在任务层并行，CL 的 -MP 只保留小并发避免线程过订阅。
                export CL="-MP2"
                MSYS2_ARG_CONV_EXCL='*' "${jom_bin}" /NOLOGO /J "${JOBS}" 2>&1 | tee build.log
            else
                export CL="${MSVC_CL_FLAGS} ${CL:-}"
                MSYS2_ARG_CONV_EXCL='*' nmake /NOLOGO 2>&1 | tee build.log
            fi
        ) || make_status=$?
    else
        (
            cd "${ROOT}/${BUILD_DIR}"
            run_make -j"${JOBS}" 2>&1 | tee build.log
        ) || make_status=$?
    fi

    log_path="${ROOT}/${BUILD_DIR}/build.log"
    build_ok=1
    if build_has_errors "$log_path"; then
        echo "构建输出里出现编译/链接错误，见 ${BUILD_DIR}/build.log"
        grep -aE "error C[0-9]+|fatal error|error LNK[0-9]+|error:" "$log_path" | head -20 || true
        fail=1
        build_ok=0
    fi
    warn_count="$(build_warnings "$log_path")"
    echo "编译警告统计（去重后）: ${warn_count}"
    if [ "${ALLOW_WARNINGS}" != "1" ] && [ "${warn_count}" != "0" ]; then
        echo "构建输出里出现 warning（ALLOW_WARNINGS=1 可放行），见 ${BUILD_DIR}/build.log"
        fail=1
    fi
    if [ "${make_status}" -ne 0 ]; then
        echo "编译命令失败（exit ${make_status}），见 ${BUILD_DIR}/build.log"
        fail=1
        build_ok=0
    fi
    [ "${build_ok}" = "0" ] && build_or_test_failed=1

if [ "${build_ok}" = "1" ]; then
    step "单元测试"
    build_or_test_failed=0
    # 套件按 core/net 分组后是两层；构建目录里可能残留旧结构的二进制（本机
    # 清理整个 build 目录会被安全策略拦下）。因此不按构建目录 glob，而是以
    # 源码树的套件 .pro 为准逐一映射，每个套件必须恰好有一个可执行文件。
    mapfile -t suite_dirs < <(find "${ROOT}/tests" -mindepth 2 -name '*.pro' -printf '%h\n' \
        | sed "s#^${ROOT}/tests/##" | sort)
    if [ "${#suite_dirs[@]}" -eq 0 ]; then
        echo "没有找到任何测试套件，测试环节判定失败"
        fail=1
    fi
    for suite in "${suite_dirs[@]}"; do
        exe_dir="${ROOT}/${BUILD_DIR}/tests/${suite}"
        if [ "${PLATFORM}" = "windows" ]; then
            mapfile -t exes < <(find "${exe_dir}" -maxdepth 1 -type f -name 'tst_*.exe' 2>/dev/null)
        else
            # Linux/macOS 测试二进制无后缀；用 [ -x ] 过滤，避免不同 find 的 -perm 语法差异。
            exes=()
            while IFS= read -r f; do
                [ -x "$f" ] && exes+=("$f")
            done < <(find "${exe_dir}" -maxdepth 1 -type f -name 'tst_*' ! -name '*.o' 2>/dev/null)
        fi
        if [ "${#exes[@]}" -ne 1 ]; then
            printf '%-32s %s\n' "${suite}" "可执行文件数量异常：${#exes[@]}"
            fail=1
            continue
        fi
        # 编译与增量补链已由上方主编译步骤统一完成（Makefile 依赖图与 PRE_TARGETDEPS
        # 负责精确重编），测试循环这里只校验 exe 并运行，不再在测试目录二次跑 make。
        exe="${exes[0]}"
        name="$(basename "$exe")"
        # Windows 下 QtTest 不一定把结果写到 stdout，统一显式落到文件再读。
        log="${name}.log"
        # 测试临时目录统一放在构建目录内（自建、权限与构建产物一致），避免外部 TEMP
        # 不可写或权限域不同时 QTemporaryDir 失败、整组用例在 initTestCase 被跳过。
        test_tmp="${ROOT}/${BUILD_DIR}/.test-tmp"
        mkdir -p "${test_tmp}"
        test_status=0
        if [ "${PLATFORM}" = "windows" ]; then
            test_tmp_win="$(to_win_path "${test_tmp}")"
            (cd "$(dirname "$exe")" && TMP="${test_tmp_win}" TEMP="${test_tmp_win}" "./${name}" -o "${log},txt" >/dev/null 2>&1) || test_status=$?
        else
            (cd "$(dirname "$exe")" && TMPDIR="${test_tmp}" "./${name}" -o "${log},txt" >/dev/null 2>&1) || test_status=$?
        fi
        if [ "${test_status}" -ne 0 ]; then
            fail=1
        fi
        out="$(cat "$(dirname "$exe")/${log}" 2>/dev/null || true)"
        totals="$(printf '%s\n' "$out" | grep -E "^Totals:" | tail -1 || true)"
        printf '%-32s %s\n' "$name" "${totals:-无 Totals 输出}"
        printf '%s\n' "$out" | grep -qE "^(FAIL!|QFATAL)" && { fail=1; build_or_test_failed=1; }
        printf '%s\n' "$out" | grep -q "^Totals:.* 0 failed" || { fail=1; build_or_test_failed=1; }
    done
else
    step "跳过单元测试（编译/链接失败，不运行旧测试二进制）"
fi
else
    step "跳过构建"
fi

if [ "${SKIP_GATES:-0}" != "1" ]; then
    step "静态门禁"
    if ! PY="$(pick_python)"; then
        echo "no usable python; set PYTHON=/path/to/python" >&2
        exit 1
    fi
    # 门禁清单只在 scripts/gates.txt 里写一份：CI 跑的是同一份，
    # 不会再出现"本地过了 CI 没跑"或反之的漂移（评审 finding 13）。
    if ! "${PY}" "${ROOT}/scripts/run_gates.py" --root "${ROOT}"; then fail=1; fi
fi

if [ "${fail}" -ne 0 ]; then
    printf '\n\033[31m失败\033[0m\n'
    if [ "${build_or_test_failed:-0}" = "1" ] && [ "${QMAKE:-0}" != "1" ]; then
        printf '\033[33m提示：若本次改动涉及 .pro/.pri 或 SUBDIRS 工程结构，增量 Makefile 可能未同步。\033[0m\n'
        printf '\033[33m可执行 QMAKE=1 bash scripts/build.sh 强制刷新 qmake 配置（保留已编译 .obj，不做全量重编）后重试。\033[0m\n'
    fi
    exit 1
fi
printf '\n\033[32m全部通过\033[0m\n'
