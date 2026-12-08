# Writes OUTPUT, a header defining PATCHWORK_VERSION as the source's git commit, with -dirty when
# there are uncommitted changes. Run at every build, so the version is never a stale one; the
# header is only rewritten when it changes, so nothing rebuilds for nothing.
execute_process(
  COMMAND git describe --tags --always --dirty
  WORKING_DIRECTORY "${SOURCE_DIR}"
  OUTPUT_VARIABLE version
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)
if(NOT version)
  set(version "unknown")
endif()

set(header "#define PATCHWORK_VERSION \"${version}\"\n")
if(EXISTS "${OUTPUT}")
  file(READ "${OUTPUT}" old)
endif()
if(NOT "${old}" STREQUAL "${header}")
  file(WRITE "${OUTPUT}" "${header}")
endif()
