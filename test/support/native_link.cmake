# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Cross defaults to fixed-address ELF code. A Linux host driver may
# default to PIE even when linking a non-PIE object.
set(native_link_flags)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND NOT "${CC_FLAGS}" MATCHES "(^|;)-f(pic|pie|PIC|PIE)(;|$)")
    list(APPEND native_link_flags -no-pie)
endif()
