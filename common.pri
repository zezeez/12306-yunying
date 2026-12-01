# Compiler settings shared by every subproject.
# Warnings that already burned us (unused leftovers after a refactor, missing return
# on a non-void path, self-initialised member) are errors on GCC/Clang.

*-g++*|*-clang* {
    # The review of build-config drift asked for -Wall -Wextra everywhere: before
    # this the only flags were the three -Werror= ones below, so unused parameters,
    # shadowing and sign-compare problems were invisible.
    QMAKE_CXXFLAGS += -Wall -Wextra
    QMAKE_CXXFLAGS += -Werror=unused-variable -Werror=return-type -Werror=init-self
}

# MSVC keeps /W4 (its default level is /W3 and hid truncation/shadowing bugs on the
# one platform CI actually builds).  /WX is deliberately not enabled yet: the
# existing sources still produce warnings at /W4 and there is no MSVC toolchain on
# the machine where this cleanup was done, so turning warnings into errors here
# would trade an invisible risk for a certain broken Windows build.  Flip it on
# after the /W4 warning count reaches zero.
msvc {
    QMAKE_CXXFLAGS += /W4
}

# Release builds compile qDebug() out entirely; request/response bodies and SMTP
# sessions must not reach a user's console or CI log.  Keep the debug builds
# verbose, and keep qWarning/qCritical (they are diagnostics, not payload dumps).
CONFIG(release, debug|release) {
    DEFINES += QT_NO_DEBUG_OUTPUT
}
