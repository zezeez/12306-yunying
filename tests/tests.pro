# Unit tests, built by the top-level SUBDIRS project and run in CI (make check).
TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = parser orderflow description requestparams config endpoints analysis sm4 net
