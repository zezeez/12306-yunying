# Compiler settings shared by every subproject.
# Warnings that already burned us (unused leftovers after a refactor, missing return
# on a non-void path, self-initialised member) are errors on GCC/Clang; MSVC keeps
# its default level so the Windows job does not depend on a flag set we don't test.
*-g++*|*-clang* {
    QMAKE_CXXFLAGS += -Werror=unused-variable -Werror=return-type -Werror=init-self
}
