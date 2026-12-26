# Unit tests, built by the top-level SUBDIRS project and run in CI (make check).
TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = core/parser core/protocol core/orderflow core/payflow core/loginfsm core/description core/requestparams \
          core/config core/configrules core/analysis core/sm4 core/update core/updateinstall core/ed25519 \
          core/clock \
          net/net net/endpoints net/cdn net/download net/stun app app/secret app/rollback app/notify app/smtp app/completer \
          app/widgets app/shell
