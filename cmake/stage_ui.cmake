# Stages ONLY runtime UI files into DEST with world-readable (0644/0755)
# permissions, excluding node_modules, tests, mock backend, and Playwright
# artifacts so macOS notarization and Windows installers stay clean.
#
# Invoked via:
#   cmake -DSRC=<repo>/ui -DDEST=<bundle>/ui [-DCLEAN_LEGACY=<old>] -P cmake/stage_ui.cmake

if (NOT DEFINED SRC OR NOT DEFINED DEST)
    message(FATAL_ERROR "stage_ui.cmake requires -DSRC=... and -DDEST=...")
endif()

if (DEFINED CLEAN_LEGACY AND EXISTS "${CLEAN_LEGACY}")
    file(REMOVE_RECURSE "${CLEAN_LEGACY}")
endif()

file(REMOVE_RECURSE "${DEST}")
file(MAKE_DIRECTORY "${DEST}")

set(_FILE_PERMS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)
set(_DIR_PERMS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE
    GROUP_READ GROUP_EXECUTE
    WORLD_READ WORLD_EXECUTE)

file(COPY "${SRC}/index.html"
    DESTINATION "${DEST}"
    FILE_PERMISSIONS ${_FILE_PERMS}
)

file(COPY "${SRC}/css" "${SRC}/assets"
    DESTINATION "${DEST}"
    FILE_PERMISSIONS ${_FILE_PERMS}
    DIRECTORY_PERMISSIONS ${_DIR_PERMS}
)

# The licences a binary has to carry travel with the UI on every platform.
get_filename_component(_ROOT "${SRC}" DIRECTORY)
file(COPY "${_ROOT}/LICENSE" "${_ROOT}/THIRD_PARTY_NOTICES.txt"
    "${_ROOT}/resources/GPL-3.0.txt"
    DESTINATION "${DEST}/licenses"
    FILE_PERMISSIONS ${_FILE_PERMS}
    DIRECTORY_PERMISSIONS ${_DIR_PERMS}
)

# Keep bridge_http.js: the Linux Browser UI uses it in production over loopback HTTP.
file(COPY "${SRC}/js"
    DESTINATION "${DEST}"
    FILE_PERMISSIONS ${_FILE_PERMS}
    DIRECTORY_PERMISSIONS ${_DIR_PERMS}
    PATTERN "tests" EXCLUDE
    PATTERN "mock" EXCLUDE
    PATTERN "mock_backend.js" EXCLUDE
    PATTERN "harness_sidebar.js" EXCLUDE
)
