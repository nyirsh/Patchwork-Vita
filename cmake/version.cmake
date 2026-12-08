# Writes OUTPUT, a header defining:
# - PATCHWORK_VERSION: git describe's name for the source, for the log: the latest tag, how many
#   commits after it and the commit (v1.1-3-ga5b744d), or the commit alone before any tag, with
#   -dirty when there are uncommitted changes
# - PATCHWORK_RELEASE: what the source is, for the user agent: the tag on its commit, without the
#   v of a version tag (2.0-beta for v2.0-beta), or else its branch (main). Unlike the log's, it
#   has no commit or -dirty, so every build of a release or branch looks the same to a server.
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

# The tag on this very commit, without the v of a version tag (v2.0-beta gives 2.0-beta)
execute_process(
  COMMAND git describe --tags --exact-match HEAD
  WORKING_DIRECTORY "${SOURCE_DIR}"
  OUTPUT_VARIABLE release
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET
)
if(release MATCHES "^v([0-9].*)$")
  set(release "${CMAKE_MATCH_1}")
endif()
# Else the branch checked out
if(NOT release)
  execute_process(
    COMMAND git symbolic-ref --short -q HEAD
    WORKING_DIRECTORY "${SOURCE_DIR}"
    OUTPUT_VARIABLE release
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
  )
endif()
# Else, in GitHub Actions, which checks out a commit rather than a branch: the pull request's branch,
# or the branch pushed to
if(NOT release)
  if(DEFINED ENV{GITHUB_HEAD_REF} AND NOT "$ENV{GITHUB_HEAD_REF}" STREQUAL "")
    set(release "$ENV{GITHUB_HEAD_REF}")
  elseif(DEFINED ENV{GITHUB_REF_NAME})
    set(release "$ENV{GITHUB_REF_NAME}")
  endif()
endif()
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
