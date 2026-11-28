# Top level: corelib (static lib) <- app (desktop client) <- tests
TEMPLATE = subdirs
CONFIG += ordered

SUBDIRS = corelib app tests

corelib.file = src/core/corelib.pro
app.file = src/app/app.pro
app.depends = corelib
tests.file = tests/tests.pro
tests.depends = corelib
