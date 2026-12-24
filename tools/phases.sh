# SPDX-License-Identifier: MIT
# Sourced by the build scripts. Marks when a phase of the build begins; the one before ends there.
begin_phase()
{
    [ -z "${FEZBEKY_PHASES:-}" ] || printf '%s\t%s\n' "${EPOCHREALTIME/,/.}" "$1" >> "$FEZBEKY_PHASES"
}
