# Unit tests, built by the top-level SUBDIRS project and run in CI (make check).
# 测试可执行文件之间互不依赖，库依赖由顶层 tests.depends 与各 .pro 的
# PRE_TARGETDEPS 保证：不加 ordered，jom 并行构建时可并发编链全部套件（nmake 仍串行）。
TEMPLATE = subdirs

SUBDIRS = core/parser core/protocol core/orderflow core/payflow core/loginfsm core/description core/requestparams \
          core/config core/configrules core/analysis core/sm4 core/update core/updateinstall core/ed25519 \
          core/clock \
          net/net net/endpoints net/cdn net/download net/stun app app/secret app/rollback app/notify app/smtp app/completer \
          app/widgets app/shell
