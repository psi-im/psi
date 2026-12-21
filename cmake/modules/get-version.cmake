cmake_minimum_required(VERSION 3.10.0)

set(VER_FILE "${PROJECT_SOURCE_DIR}/.archive-version")
unset(APP_VERSION)
unset(PSI_REVISION)
unset(PSI_PLUS_REVISION)
unset(PSIVER)
unset(GITVER)
function(run_git RESULT)
  if(GIT_EXECUTABLE)
    execute_process(
      COMMAND ${GIT_EXECUTABLE} ${ARGN}
      WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
      OUTPUT_VARIABLE RES
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE EXEC_RESULT
      ERROR_VARIABLE ERROR_1)
    if(EXEC_RESULT EQUAL 0)
      if(NOT RES STREQUAL "")
        set(${RESULT}
            "${RES}"
            PARENT_SCOPE)
      endif()
    else()
      string(JOIN " " GIT_ARGS ${ARGN})
      message(WARNING "Can't execute ${GIT_EXECUTABLE} ${GIT_ARGS}: ${ERROR_1}")
    endif()
  endif()
endfunction()

function(obtain_git_version GIT_VERSION GIT_FULL_VERSION)
  if(EXISTS "${PROJECT_SOURCE_DIR}/.git")
    # Filter the reachable tags before passing exact names to git describe.
    run_git(TAGS tag --merged HEAD)
    string(REPLACE "\n" ";" TAGS "${TAGS}")
    set(matches)
    foreach(tag IN LISTS TAGS)
      if(tag MATCHES "^([0-9]+\\.[0-9]+(\\.[0-9]+)?|1\\.6_(b|rc)[0-9]+)$")
        list(APPEND matches --match "${tag}")
      endif()
    endforeach()
    if(matches)
      run_git(MAIN_VER describe --tags --abbrev=0 ${matches})
    endif()
    if(MAIN_VER)
      set(APP_VERSION
          "${MAIN_VER}"
          PARENT_SCOPE)
      set(${GIT_VERSION}
          ${MAIN_VER}
          PARENT_SCOPE)
      run_git(COMMITS rev-list --count "${MAIN_VER}\.\.HEAD")
      if(NOT COMMITS STREQUAL "")
        run_git(VER_HASH rev-parse --short HEAD)
        if(NOT VER_HASH STREQUAL "")
          set(PSI_REVISION
              ${VER_HASH}
              PARENT_SCOPE)
          set(APP_VERSION
              "${MAIN_VER}.${COMMITS}"
              PARENT_SCOPE)
          set(${GIT_FULL_VERSION}
              "${MAIN_VER}.${COMMITS} \(${PSI_COMPILATION_DATE}, ${VER_HASH}${PSI_VER_SUFFIX}\)"
              PARENT_SCOPE)
        endif()
      endif()
    endif()
  endif()
endfunction()

# Snapshot generation uses the upstream Psi history, not the history of the
# assembled source repository. Keep tag selection and commit counting shared.
if(DEFINED PSI_SNAPSHOT_VERSION_OUTPUT)
  if(NOT CMAKE_SCRIPT_MODE_FILE OR NOT DEFINED PROJECT_SOURCE_DIR)
    message(FATAL_ERROR "Snapshot version generation requires script mode and PROJECT_SOURCE_DIR")
  endif()
  find_package(Git REQUIRED)
  if(NOT PSI_COMPILATION_DATE)
    run_git(PSI_COMPILATION_DATE show -s --date=short --format=%cd HEAD)
  endif()
  if(NOT PSI_COMPILATION_DATE)
    message(FATAL_ERROR "Cannot determine upstream Psi revision date")
  endif()
  obtain_git_version(PSIVER GITVER)
  if(NOT PSIVER OR NOT GITVER)
    message(FATAL_ERROR "Cannot generate Psi+ version from upstream Psi Git history")
  endif()
  file(WRITE "${PSI_SNAPSHOT_VERSION_OUTPUT}" "${GITVER}\n")
  return()
endif()

set(is_snapshot OFF)
if(EXISTS "${PROJECT_SOURCE_DIR}/generate-single-repo.sh")
  set(is_snapshot ON)
endif()
# Release metadata remains strict. Rolling versions can include a commit
# count after a legacy prerelease or a historical three-component tag.
set(metadata_pattern "^([0-9]+\\.[0-9]+(\\.[0-9]+)?|1\\.6_(b|rc)[0-9]+)$")
if(PSI_PLUS OR is_snapshot)
  set(metadata_pattern "^([0-9]+\\.[0-9]+(\\.[0-9]+)?(\\.[0-9]+)?|1\\.6_(b|rc)[0-9]+(\\.[0-9]+)?)$")
endif()

if(NOT PSI_VERSION)
  # Optional metadata supplied by an external packaging tool for a shallow
  # checkout, following the QCA/Iris convention. Tracked only in snapshots.
  if(EXISTS "${PROJECT_SOURCE_DIR}/.version")
    file(READ "${PROJECT_SOURCE_DIR}/.version" generated_version)
    # A UTF-8 BOM is a file signature only at byte zero. Do not change the
    # version token or the descriptive suffix by removing embedded U+FEFF.
    string(ASCII 239 187 191 _utf8_bom)
    string(FIND "${generated_version}" "${_utf8_bom}" _bom_offset)
    if(_bom_offset EQUAL 0)
      string(SUBSTRING "${generated_version}" 3 -1 generated_version)
    endif()
    string(STRIP "${generated_version}" generated_version)
    # The first whitespace-delimited token is the package version. Preserve
    # the whole line as the client version, including any descriptive suffix.
    if(generated_version MATCHES "[\r\n]")
      message(FATAL_ERROR "Expected a single line in .version")
    endif()
    string(REGEX MATCH "^[^ \t]+" metadata_version "${generated_version}")
    if(NOT metadata_version MATCHES "${metadata_pattern}")
      message(FATAL_ERROR "Invalid Psi version in .version")
    endif()
    set(APP_VERSION "${metadata_version}")
    set(PSI_VERSION "${generated_version}")
    if(generated_version MATCHES " \\([0-9]+-[0-9]+-[0-9]+, ([0-9a-fA-F]+)\\)$")
      set(PSI_REVISION "${CMAKE_MATCH_1}")
    endif()
  elseif(is_snapshot)
    message(FATAL_ERROR "Psi+ snapshot is missing .version; regenerate the snapshot or supply PSI_VERSION")
  elseif(EXISTS "${VER_FILE}")
    # git archive expands the tracked template; a normal checkout keeps
    # the literal placeholder. Do not mistake it for a version.
    file(READ "${VER_FILE}" archive_version)
    string(STRIP "${archive_version}" archive_version)
    if(archive_version MATCHES "^([0-9]+\\.[0-9]+(\\.[0-9]+)?|1\\.6_(b|rc)[0-9]+)$")
      set(PSI_VERSION "${archive_version}")
    elseif(NOT archive_version MATCHES "^[$]Format:" AND NOT archive_version STREQUAL "")
      message(FATAL_ERROR "Invalid Psi archive version: ${VER_FILE}")
    endif()
  endif()
  if(NOT PSI_VERSION)
    # A checkout with the unexpanded template derives its version from Git.
    if(NOT Git_FOUND)
      find_package(Git QUIET)
    endif()
    obtain_git_version(PSIVER GITVER)
    if(PSIVER AND GITVER)
      message(STATUS "Git Version ${PSIVER}")
      if(PRODUCTION AND (NOT PSI_PLUS))
        set(PSI_VERSION "${PSIVER}")
        set(APP_VERSION "${PSIVER}")
      else()
        set(PSI_VERSION "${GITVER}")
      endif()
    elseif(PRODUCTION)
      message(FATAL_ERROR "Cannot determine Psi version: provide .version, an expanded .archive-version, a tagged Git checkout (git fetch --unshallow), or PSI_VERSION")
    else()
      # A shallow clone may have no reachable release tag. Do not fetch,
      # modify the checkout or pretend to know a commit count.
      set(APP_VERSION "1.5.99")
      set(PSI_VERSION "${APP_VERSION}")
      if(EXISTS "${PROJECT_SOURCE_DIR}/.git")
        run_git(PSI_REVISION rev-parse --short HEAD)
        if(PSI_REVISION)
          string(APPEND PSI_VERSION " (git: ${PSI_REVISION})")
        endif()
      endif()
      message(WARNING "Cannot determine Psi version from local metadata or Git tags; using development fallback ${PSI_VERSION}. Fetch the release history or provide .version or PSI_VERSION for an exact version.")
    endif()
  endif()
endif()

# Preserve the display version. Numeric platform metadata is derived separately.
if(NOT APP_VERSION AND PSI_VERSION)
  string(REGEX MATCH "^[0-9]+(\\.[0-9a-bA-BrRcC_]+)+" APP_VERSION "${PSI_VERSION}")
  if(NOT APP_VERSION)
    message(FATAL_ERROR "Cannot derive APP_VERSION from PSI_VERSION='${PSI_VERSION}'")
  endif()
endif()

message(STATUS "${CLIENT_NAME} version set: ${PSI_VERSION}")
message(STATUS "APP_VERSION: ${APP_VERSION}")
