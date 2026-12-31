#!/usr/bin/env bash
# CI 构建入口：按 runner 实际核心数并行编译（build.yml 与 release.yml 共用）。
#
# 为什么要单独一个脚本：
#   CI 的并行度以前散在两个 workflow 里各写一份（"清单抄两份必然漂移"，
#   scripts/gates.txt 就是为此收敛成唯一事实源）。并行度同理：改一处即可，
#   不会再出现 build.yml 开 -j、release.yml 忘了开的情况。
#
# 用法：
#   scripts/ci_build.sh build            # 并行编译（默认动作）
#   scripts/ci_build.sh check            # 串行跑测试（见下方"测试为什么不并行"）
#   scripts/ci_build.sh build --jobs 8   # 覆盖并行度
#
# 并行度 = 核心数（逻辑处理器数）：
#   Linux   nproc
#   macOS   sysctl -n hw.logicalcpu   （macOS 默认不带 nproc）
#   Windows NUMBER_OF_PROCESSORS
#
# 构建器：
#   Unix:    make -jN（GNU make，-j 经 MAKEFLAGS 传给子 make）
#   Windows: nmake 不支持 -j，用 jom（nmake 的并行克隆，/J N）。
#            jom 会把自身设为 $(MAKE) 并向下传 MAKEFLAGS=/J<N>，
#            所以 qmake 的 ordered 子工程链保持串行、每个子工程内部并行编译。
#            没有 jom 且在 CI 上时自动从 Qt 官方源下载（校验 sha256）；
#            下载失败才回退 nmake（此时退化为串行，不会让 CI 因缺工具而红）。
#
# 测试为什么串行：28 个套件里有共享的固定端口（tst_cdn 的 9123/9222/9124）
# 与共享缓存目录（tst_net 写 QStandardPaths::CacheLocation/cookies），
# 并发跑会互相干扰。编译才是耗时大头，测试保持串行以免引入偶发红。
set -euo pipefail

# jom.zip（Qt 官方 1.1.7）固定校验值，防止供应链被篡改
JOM_URL="https://download.qt.io/official_releases/jom/jom.zip"
JOM_SHA256="4c8af345586a9a08fbfd2f613fcac748226d91a75627aa3581b297dd513046fe"

ACTION="build"
JOBS_OVERRIDE=""

while [ $# -gt 0 ]; do
    case "$1" in
        build|check)
            ACTION="$1"
            shift
            ;;
        --jobs)
            JOBS_OVERRIDE="${2:-}"
            shift 2
            ;;
        -h|--help)
            sed -n '2,30p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        *)
            echo "ERROR: unsupported argument '$1' (expected: build | check | --jobs N)." >&2
            exit 2
            ;;
    esac
done

# ---- 平台探测 ----
uname_s="$(uname -s)"
case "${uname_s}" in
    MINGW*|MSYS*|CYGWIN*) PLATFORM="windows" ;;
    Darwin*)              PLATFORM="macos" ;;
    *)                    PLATFORM="linux" ;;
esac

detect_jobs() {
    case "${PLATFORM}" in
        windows)
            if [ -n "${NUMBER_OF_PROCESSORS:-}" ]; then
                echo "${NUMBER_OF_PROCESSORS}"
            elif command -v powershell >/dev/null 2>&1; then
                powershell -NoProfile -Command '[Environment]::ProcessorCount' | tr -d '\r'
            else
                echo 1
            fi
            ;;
        macos) sysctl -n hw.logicalcpu 2>/dev/null || echo 1 ;;
        linux) nproc 2>/dev/null || echo 1 ;;
    esac
}

JOBS="${JOBS_OVERRIDE:-$(detect_jobs)}"
case "${JOBS}" in
    ''|*[!0-9]*) echo "ERROR: jobs must be a positive integer, got '${JOBS}'." >&2; exit 2 ;;
esac
[ "${JOBS}" -ge 1 ] || { echo "ERROR: jobs must be >= 1, got '${JOBS}'." >&2; exit 2; }

# ---- 构建器选择 ----
MAKE_KIND=""
JOM_BIN=""

setup_unix_make() {
    if ! command -v make >/dev/null 2>&1; then
        echo "ERROR: make not found." >&2
        exit 1
    fi
    MAKE_KIND="make"
}

sha256_of() {
    # MSYS2 的 sha256sum 在文件名含反斜杠时会给哈希加前缀 '\'，需去掉。
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | awk '{print $1}' | tr -d '\\'
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$1" | awk '{print $1}' | tr -d '\\'
    else
        return 1
    fi
}

# Windows runner 的 bash 不一定带 unzip；按可用工具依次尝试，路径转成 Windows 形式供原生程序使用。
extract_zip() {
    local zip="$1" dest="$2" win_zip win_dest py
    if command -v unzip >/dev/null 2>&1; then
        unzip -o -q "${zip}" -d "${dest}" && return 0
    fi
    # CI 的 Windows runner 一定有 python（后面还要跑 scripts/run_gates.py）。
    for py in python python3; do
        if command -v "${py}" >/dev/null 2>&1; then
            "${py}" -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' \
                "${zip}" "${dest}" && return 0
        fi
    done
    if command -v cygpath >/dev/null 2>&1; then
        win_zip="$(cygpath -w "${zip}")"
        win_dest="$(cygpath -w "${dest}")"
    else
        win_zip="${zip}"
        win_dest="${dest}"
    fi
    if command -v powershell >/dev/null 2>&1; then
        powershell -NoProfile -Command \
            "Expand-Archive -LiteralPath '${win_zip}' -DestinationPath '${win_dest}' -Force" && return 0
    fi
    if command -v 7za >/dev/null 2>&1; then
        MSYS2_ARG_CONV_EXCL='*' 7za x -y "-o${dest}" "${zip}" >/dev/null && return 0
    fi
    return 1
}

# CI 上若环境未预装 jom，从 Qt 官方源取一份到临时目录（带 sha256 校验）
fetch_jom() {
    local dir zip exe got
    dir="$(mktemp -d)" || return 1
    zip="${dir}/jom.zip"
    exe="${dir}/jom.exe"
    if ! curl -fsSL --retry 3 -o "${zip}" "${JOM_URL}"; then
        rm -rf "${dir}"
        return 1
    fi
    got="$(sha256_of "${zip}" || true)"
    if [ "${got}" != "${JOM_SHA256}" ]; then
        echo "WARNING: jom.zip sha256 mismatch (expected ${JOM_SHA256}, got ${got}), skipping jom." >&2
        rm -rf "${dir}"
        return 1
    fi
    if ! extract_zip "${zip}" "${dir}"; then
        rm -rf "${dir}"
        return 1
    fi
    [ -f "${exe}" ] || { rm -rf "${dir}"; return 1; }
    chmod +x "${exe}"
    JOM_BIN="${exe}"
    return 0
}

setup_windows_make() {
    # CI 的 bash 会把 Git 自带的 /usr/bin 排在 PATH 前部，里面有 GNU link.exe，
    # 会劫持 MSVC 的 link（报 "extra operand /NXCOMPAT"）。把 cl.exe 所在目录提到最前，
    # 子进程 nmake/jom 解析 link 时就会命中 MSVC 工具链。
    local cl_path cl_dir
    cl_path="$(command -v cl.exe 2>/dev/null || command -v cl 2>/dev/null || true)"
    if [ -n "${cl_path}" ]; then
        cl_dir="$(dirname "${cl_path}")"
        export PATH="${cl_dir}:${PATH}"
    fi
    if [ -n "${JOM:-}" ] && command -v "${JOM}" >/dev/null 2>&1; then
        JOM_BIN="${JOM}"
    else
        for cand in jom \
                    "${QT_DIR:-}/../../../Tools/QtCreator/bin/jom/jom.exe" \
                    "${QT_DIR:-}/../../Tools/QtCreator/bin/jom/jom.exe" \
                    "${QT_DIR:-}/../Tools/QtCreator/bin/jom/jom.exe"; do
            [ -n "${cand}" ] || continue
            if command -v "${cand}" >/dev/null 2>&1; then
                JOM_BIN="${cand}"
                break
            fi
        done
    fi
    if [ -z "${JOM_BIN}" ] && { [ "${CI:-}" = "true" ] || [ "${GITHUB_ACTIONS:-}" = "true" ]; }; then
        echo "== jom not found, fetching parallel make from Qt official site =="
        fetch_jom || echo "WARNING: failed to fetch jom, falling back to serial nmake." >&2
    fi
    if [ -n "${JOM_BIN}" ]; then
        MAKE_KIND="jom"
    elif command -v nmake >/dev/null 2>&1; then
        MAKE_KIND="nmake"
    else
        echo "ERROR: neither jom nor nmake found on Windows." >&2
        exit 1
    fi
}

case "${PLATFORM}" in
    windows) setup_windows_make ;;
    *)       setup_unix_make ;;
esac

# ---- 执行 ----
# MSYS2 会把 "/NOLOGO" 之类的参数当成 POSIX 路径改写，必须排除掉；
# jom.exe 路径转成 Windows 形式，避免 POSIX 路径传给原生程序。
win_path() {
    if command -v cygpath >/dev/null 2>&1; then
        cygpath -m "$1"
    else
        echo "$1"
    fi
}

run_make() {
    case "${MAKE_KIND}" in
        jom)
            MSYS2_ARG_CONV_EXCL='*' "$(win_path "${JOM_BIN}")" /NOLOGO /J "${JOBS}" "$@"
            ;;
        nmake)
            MSYS2_ARG_CONV_EXCL='*' nmake /NOLOGO "$@"
            ;;
        make)
            make -j"${JOBS}" "$@"
            ;;
    esac
}

# 测试串行：不加 -j / /J，让 make 按依赖顺序一个个跑。
run_make_serial() {
    case "${MAKE_KIND}" in
        jom)
            MSYS2_ARG_CONV_EXCL='*' "$(win_path "${JOM_BIN}")" /NOLOGO "$@"
            ;;
        nmake)
            MSYS2_ARG_CONV_EXCL='*' nmake /NOLOGO "$@"
            ;;
        make)
            make "$@"
            ;;
    esac
}

case "${ACTION}" in
    build)
        echo "== CI parallel build: ${MAKE_KIND}, jobs=${JOBS} (CPU cores) =="
        run_make
        ;;
    check)
        echo "== CI tests: serial (avoid shared ports / cache dirs across suites) =="
        run_make_serial check
        ;;
esac
