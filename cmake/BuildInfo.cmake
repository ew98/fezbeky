# SPDX-License-Identifier: MIT
# Run at every build: writes which commit this is and the date. The file is only touched when that
# changes, so nothing is compiled again without need.
# Needs SOURCE_DIR, TEMPLATE and OUTPUT.
set(BUILD_COMMIT "")
set(BUILD_MODIFIED false)
string(TIMESTAMP BUILD_DATE "%Y-%m-%d")
find_program(GIT git)
if(GIT AND EXISTS "${SOURCE_DIR}/.git")
    # Without this, git may lock the index while the user commits.
    set(ENV{GIT_OPTIONAL_LOCKS} 0)
    execute_process(COMMAND "${GIT}" rev-parse --short HEAD WORKING_DIRECTORY "${SOURCE_DIR}"
                    OUTPUT_VARIABLE BUILD_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    execute_process(COMMAND "${GIT}" status --porcelain WORKING_DIRECTORY "${SOURCE_DIR}"
                    OUTPUT_VARIABLE changes ERROR_QUIET)
    if(changes)
        set(BUILD_MODIFIED true)
    endif()
endif()
configure_file("${TEMPLATE}" "${OUTPUT}" @ONLY)
