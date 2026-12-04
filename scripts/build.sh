#!/usr/bin/env bash
# 一键构建 + 测试 + 静态门禁。
#
# 本机验证过的工具链（Qt 官方 6.8.3 MinGW 包 + 配套 MinGW 13.1）：
#   C:/Qt/6.8.3/mingw_64
#   C:/Qt/Tools/mingw1310_64
# 想换路径就改下面两个变量，或用环境变量覆盖。
#
# 用法：
#   scripts/build.sh              # release 构建 + 跑测试 + 跑门禁
#   CONFIG=debug scripts/build.sh # debug 构建（Q_ASSERT 生效）
#   SKIP_BUILD=1 scripts/build.sh # 只跑门禁
set -u

QT_DIR="${QT_DIR:-C:/Qt/6.8.3/mingw_64}"
MINGW_DIR="${MINGW_DIR:-C:/Qt/Tools/mingw1310_64}"
CONFIG="${CONFIG:-release}"
BUILD_DIR="build-${CONFIG}"
JOBS="${JOBS:-8}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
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

export PATH="${QT_DIR}/bin:${MINGW_DIR}/bin:${PATH}"

fail=0
step() { printf '\n\033[1m== %s\033[0m\n' "$1"; }

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    step "qmake (${CONFIG})"
    rm -rf "${ROOT}/${BUILD_DIR}"
    mkdir -p "${ROOT}/${BUILD_DIR}"
    # shellcheck disable=SC2086
    (cd "${ROOT}/${BUILD_DIR}" && qmake ../yunying.pro "CONFIG+=${CONFIG}" CONFIG-=debug_and_release) || exit 1

    step "编译（警告数为 0 是我对这份代码的期望，勿新增）"
    (cd "${ROOT}/${BUILD_DIR}" && mingw32-make -j"${JOBS}" 2>&1 | tee build.log | grep -E "error:|warning:" ) && {
        echo "构建输出里出现 error/warning，见 ${BUILD_DIR}/build.log"
        fail=1
    }
    grep -q "error:" "${ROOT}/${BUILD_DIR}/build.log" && fail=1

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
        # 清理整个 build 目录被本机安全策略拦下时，增量构建可能留下旧 exe；
        # 源码比 exe 新就强制重建该套件，绝不用陈旧二进制报通过。
        if [ -n "$(find "${ROOT}/tests/${suite}" -maxdepth 1 -name '*.cpp' -newer "${exe}" -print -quit)" ]; then
            (cd "${exe_dir}" && mingw32-make -B >/dev/null 2>&1) || {
                printf '%-32s %s\n' "${suite}" "源码较新但重建失败"
                fail=1
                continue
            }
        fi
        name="$(basename "$exe")"
        # Qt 6 在 Windows 下不一定把 QtTest 结果写到 stdout，显式落到文件再读。
        log="${name%.exe}.log"
        (cd "$(dirname "$exe")" && "./${name}" -o "${log},txt" >/dev/null 2>&1)
        out="$(cat "$(dirname "$exe")/${log}" 2>/dev/null || true)"
        totals="$(printf '%s\n' "$out" | grep -E "^Totals:" | tail -1)"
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
    for script in check_layers.py check_mirror.py check_redaction.py check_headers.py check_config_writes.py check_session_scratch.py check_flow_strategy.py check_ui_boundary.py check_grab_mode.py check_selection_key.py selftest_redaction.py; do
        if "${PY}" "${ROOT}/scripts/${script}"; then :; else fail=1; fi
    done
fi

if [ "${fail}" -ne 0 ]; then
    printf '\n\033[31m失败\033[0m\n'
    exit 1
fi
printf '\n\033[32m全部通过\033[0m\n'
