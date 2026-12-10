cmake_minimum_required(VERSION 3.10.0)

set(VER_FILE ${PROJECT_SOURCE_DIR}/psi_version)
unset(APP_VERSION)
unset(PSI_REVISION)
unset(PSI_PLUS_REVISION)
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

if(NOT PSI_VERSION)
  if(EXISTS "${VER_FILE}")
    # A source package records its exact version here. Do not add a build
    # date or consult Git (even when unpacked inside another checkout).
    file(READ "${VER_FILE}" PSI_VERSION)
    string(STRIP "${PSI_VERSION}" PSI_VERSION)
    if(NOT PSI_VERSION MATCHES "^[0-9]+\\.[0-9]+" OR PSI_VERSION MATCHES "[\r\n;]")
      message(FATAL_ERROR "Invalid Psi version file: ${VER_FILE}")
    endif()
    if(PSI_VERSION MATCHES ", ([a-fA-F0-9]+)\\)")
      set(PSI_REVISION "${CMAKE_MATCH_1}")
    endif()
  else()
    # A checkout without a version file can still derive a development version.
    if(NOT Git_FOUND)
      find_package(Git QUIET)
    endif()
    obtain_git_version(PSIVER GITVER)
    if(NOT PSIVER OR NOT GITVER)
      message(FATAL_ERROR "Cannot determine Psi version: provide ${VER_FILE}, a tagged Git checkout, or PSI_VERSION")
    endif()
    if(PRODUCTION AND (NOT PSI_PLUS))
      set(PSI_VERSION "${PSIVER}")
      set(APP_VERSION "${PSIVER}")
    else()
      set(PSI_VERSION "${GITVER}")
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
