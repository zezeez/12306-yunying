# Top level: corelib (static lib) <- app (desktop client) <- tests
TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = corelib netlib app tests

corelib.file = src/core/corelib.pro
netlib.file = src/net/netlib.pro
app.file = src/app/app.pro
netlib.depends = corelib
app.depends = netlib
tests.file = tests/tests.pro
tests.depends = corelib netlib
