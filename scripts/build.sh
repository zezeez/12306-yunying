#!/usr/bin/env bash
# 一键构建 + 测试 + 静态门禁。
#
# 工具链来源（优先级从高到低）：
#   1. 环境变量 QT_DIR / MINGW_DIR 显式指定；
#   2. 从当前 PATH 探测 qmake / gcc 所在目录；
#   3. 常见默认安装位置。
# 路径统一转成 POSIX 形式再拼进 PATH——Git Bash 下若 PATH 首条目是 Windows
# 形式（C:\...），MSYS 会停止 POSIX 解析，C:/Qt/... 形式的条目里的 qmake
# 将不可见（评审实测 TOOLCHAIN-2）。
# 已验证可用的版本见 docs/qt-toolchain.md（Qt / MinGW 单一来源）。
#
# 用法：
#   scripts/build.sh              # release 全量构建 + 跑测试 + 跑门禁
#   INCREMENTAL=1 scripts/build.sh # 增量构建（保留 build-* 与 qmake 配置），日常修复用
#   CONFIG=debug scripts/build.sh # debug 构建（Q_ASSERT 生效）
#   SKIP_BUILD=1 scripts/build.sh # 只跑门禁
set -euo pipefail

CONFIG="${CONFIG:-release}"
BUILD_DIR="build-${CONFIG}"
JOBS="${JOBS:-8}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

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

# 从 PATH 探测 qmake / gcc 的工具链根目录。
detect_from_path() {
    local qmake_bin gcc_bin
    qmake_bin="$(command -v qmake 2>/dev/null || true)"
    gcc_bin="$(command -v gcc 2>/dev/null || true)"
    if [ -n "$qmake_bin" ] && [ -x "$qmake_bin" ]; then
        DETECTED_QT_DIR="$(cd "$(dirname "$qmake_bin")/.." && pwd)"
    fi
    if [ -n "$gcc_bin" ] && [ -x "$gcc_bin" ]; then
        DETECTED_MINGW_DIR="$(cd "$(dirname "$gcc_bin")/.." && pwd)"
    fi
}

DETECTED_QT_DIR=""
DETECTED_MINGW_DIR=""
detect_from_path

# 用户显式指定优先；否则用 PATH 探测结果。
QT_DIR="${QT_DIR:-${DETECTED_QT_DIR}}"
MINGW_DIR="${MINGW_DIR:-${DETECTED_MINGW_DIR}}"

# 统一归一化为 POSIX 形式。
if [ -n "$QT_DIR" ]; then QT_DIR="$(to_posix_path "$QT_DIR")"; fi
if [ -n "$MINGW_DIR" ]; then MINGW_DIR="$(to_posix_path "$MINGW_DIR")"; fi

export PATH="${QT_DIR:+"${QT_DIR}/bin:"}${MINGW_DIR:+"${MINGW_DIR}/bin:"}${PATH}"

# 缺失时给明确报错，而不是让 shell 报 command not found。
if ! command -v qmake >/dev/null 2>&1; then
    echo "错误：找不到 qmake。请设置 QT_DIR 或把它加入 PATH。" >&2
    echo "  当前 QT_DIR: ${QT_DIR:-<空>}" >&2
    echo "  可从 docs/qt-toolchain.md 查看已验证的 Qt 版本与安装路径。" >&2
    exit 1
fi
if ! command -v mingw32-make >/dev/null 2>&1; then
    echo "错误：找不到 mingw32-make。请设置 MINGW_DIR 或把它加入 PATH。" >&2
    echo "  当前 MINGW_DIR: ${MINGW_DIR:-<空>}" >&2
    exit 1
fi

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

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    if [ "${INCREMENTAL:-0}" = "1" ] && [ -f "${ROOT}/${BUILD_DIR}/Makefile" ]; then
        step "增量构建（${CONFIG}，保留构建目录与 qmake 配置）"
    else
        step "qmake (${CONFIG})"
        if [ "${INCREMENTAL:-0}" != "1" ]; then
            rm -rf "${ROOT}/${BUILD_DIR}"
        fi
        mkdir -p "${ROOT}/${BUILD_DIR}"
        # shellcheck disable=SC2086
        (cd "${ROOT}/${BUILD_DIR}" && qmake ../yunying.pro "CONFIG+=${CONFIG}" CONFIG-=debug_and_release) || exit 1
    fi

    step "编译（警告数为 0 是我对这份代码的期望，勿新增）"
    # F39：make 的退出码必须独立判定。旧写法把 tee|grep 放进管道末尾，
    # grep 无匹配（即没有 warning）时返回 1，反而把构建成功吞成"未触发告警"；
    # 配合 pipefail 后，make 失败也不能再被 tee 的成功码掩盖。
    make_status=0
    (
        cd "${ROOT}/${BUILD_DIR}"
        mingw32-make -j"${JOBS}" 2>&1 | tee build.log
    ) || make_status=$?
    if grep -qE "error:|warning:" "${ROOT}/${BUILD_DIR}/build.log"; then
        echo "构建输出里出现 error/warning，见 ${BUILD_DIR}/build.log"
        fail=1
    fi
    if [ "${make_status}" -ne 0 ]; then
        echo "编译命令失败（exit ${make_status}），见 ${BUILD_DIR}/build.log"
        fail=1
    fi

    step "单元测试"
    # 套件按 core/net 分组后是两层；构建目录里可能残留旧结构的 exe（本机
    # 清理整个 build 目录会被安全策略拦下）。因此不按构建目录 glob，而是以
    # 源码树的套件 .pro 为准逐一映射，每个套件必须恰好有一个 exe。
    mapfile -t suite_dirs < <(find "${ROOT}/tests" -mindepth 2 -name '*.pro' -printf '%h\n' \
        | sed "s#^${ROOT}/tests/##" | sort)
    if [ "${#suite_dirs[@]}" -eq 0 ]; then
        echo "没有找到任何测试套件，测试环节判定失败"
        fail=1
    fi
    for suite in "${suite_dirs[@]}"; do
        exe_dir="${ROOT}/${BUILD_DIR}/tests/${suite}"
        mapfile -t exes < <(find "${exe_dir}" -maxdepth 1 -type f -name 'tst_*.exe' 2>/dev/null)
        if [ "${#exes[@]}" -ne 1 ]; then
            printf '%-32s %s\n' "${suite}" "可执行文件数量异常：${#exes[@]}"
            fail=1
            continue
        fi
        exe="${exes[0]}"
        # F39：增量构建可能留下旧 exe。旧检查只看套件自身 .cpp，头文件
        # 或其它源码变动后会拿陈旧二进制报通过；这里把 include/src/测试源码
        # 一起纳入新鲜度判定，命中就强制重建该套件。
        stale_sources="$(find "${ROOT}/include" "${ROOT}/src" "${ROOT}/tests/${suite}" \
            -type f \( -name '*.cpp' -o -name '*.h' \) -newer "${exe}" -print -quit 2>/dev/null || true)"
        if [ -n "${stale_sources}" ]; then
            (cd "${exe_dir}" && mingw32-make -B >/dev/null 2>&1) || {
                printf '%-32s %s\n' "${suite}" "源码较新但重建失败"
                fail=1
                continue
            }
        fi
        name="$(basename "$exe")"
        # Qt 6 在 Windows 下不一定把 QtTest 结果写到 stdout，显式落到文件再读。
        log="${name%.exe}.log"
        test_status=0
        (cd "$(dirname "$exe")" && "./${name}" -o "${log},txt" >/dev/null 2>&1) || test_status=$?
        if [ "${test_status}" -ne 0 ]; then
            fail=1
        fi
        out="$(cat "$(dirname "$exe")/${log}" 2>/dev/null || true)"
        totals="$(printf '%s\n' "$out" | grep -E "^Totals:" | tail -1 || true)"
        printf '%-32s %s\n' "$name" "${totals:-无 Totals 输出}"
        printf '%s\n' "$out" | grep -qE "^(FAIL!|QFATAL)" && fail=1
        printf '%s\n' "$out" | grep -q "^Totals:.* 0 failed" || fail=1
    done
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
    exit 1
fi
printf '\n\033[32m全部通过\033[0m\n'
