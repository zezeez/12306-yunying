# Unit tests, built by the top-level SUBDIRS project and run in CI (make check).
TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = core/parser core/orderflow core/description core/requestparams \
          core/config core/analysis core/sm4 core/update core/clock \
          net/net net/endpoints app app/secret
