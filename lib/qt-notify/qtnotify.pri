# Paths are relative to this .pri file so the project can be included
# from any subdirectory project (src/app/app.pro, legacy yunying.pro).
HEADERS += \
    $$PWD/notify.h \
    $$PWD/notifymanager.h

SOURCES += \
    $$PWD/notify.cpp \
    $$PWD/notifymanager.cpp

RESOURCES += \
    $$PWD/res.qrc
