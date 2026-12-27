# Top level: corelib (static lib) <- netlib <- app (desktop client) <- tests
# cdnproxy is a standalone helper executable built before app and shipped beside it.
TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = corelib netlib cdnproxy applib app tests

corelib.file = src/core/corelib.pro
netlib.file = src/net/netlib.pro
cdnproxy.file = cdnproxy/cdnproxy.pro
applib.file = src/applib/applib.pro
app.file = src/app/app.pro
netlib.depends = corelib
applib.depends = netlib corelib
app.depends = netlib applib cdnproxy
tests.file = tests/tests.pro
tests.depends = corelib netlib applib
