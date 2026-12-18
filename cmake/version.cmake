# Writes OUTPUT, a header defining:
# - PATCHWORK_VERSION: git describe's name for the source, for the log: the latest tag, how many
#   commits after it and the commit (v1.1-3-ga5b744d), or the commit alone before any tag, with
#   -dirty when there are uncommitted changes
# - PATCHWORK_RELEASE: the version in the VERSION file (1.0), for the user agent and the in-game
#   message, and for the app to read from the plugin. Unlike the log's, it has no commit or -dirty,
#   so every build of a version looks the same to a server.
# Run at every build, so neither is ever a stale one; the header is only rewritten when it changes,
# so nothing rebuilds for nothing.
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

# The version, from the VERSION file (passed as RELEASE)
set(release "${RELEASE}")
if(NOT release)
  set(release "unknown")
endif()

# Git allows " in tag and branch names, which would end the C string
string(REPLACE "\"" "\\\"" version "${version}")
string(REPLACE "\"" "\\\"" release "${release}")

set(header "#define PATCHWORK_VERSION \"${version}\"\n#define PATCHWORK_RELEASE \"${release}\"\n")
if(EXISTS "${OUTPUT}")
  file(READ "${OUTPUT}" old)
endif()
if(NOT "${old}" STREQUAL "${header}")
  file(WRITE "${OUTPUT}" "${header}")
endif()
