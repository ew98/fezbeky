# SPDX-License-Identifier: MIT
# Marks when a phase of the configure step begins, for tools/build_profile.py. The time is always
# shown, and also written to the file named by the environment variable FEZBEKY_PHASES if it is set.
function(fezbeky_begin_phase NAME)
    string(TIMESTAMP now "%s.%f")
    string(TIMESTAMP clock "%H:%M:%S")
    message(STATUS "[${clock}] Phase: ${NAME}")
    if(DEFINED ENV{FEZBEKY_PHASES})
        file(APPEND "$ENV{FEZBEKY_PHASES}" "${now}\t${NAME}\n")
    endif()
endfunction()
