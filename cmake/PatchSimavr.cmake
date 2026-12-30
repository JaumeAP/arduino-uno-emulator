# Run by FetchContent inside simavr's folder: applies patches/simavr-*.patch,
# also when some of them, or an older version of them, are already there.
#   cmake -DPATCHES=<folder> -P PatchSimavr.cmake
find_package(Git REQUIRED)
execute_process(COMMAND ${GIT_EXECUTABLE} checkout -- . COMMAND_ERROR_IS_FATAL ANY)
file(GLOB patches ${PATCHES}/simavr-*.patch)
foreach(patch ${patches})
    execute_process(COMMAND ${GIT_EXECUTABLE} apply --whitespace=nowarn ${patch} COMMAND_ERROR_IS_FATAL ANY)
endforeach()
