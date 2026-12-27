# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Self-checking programs usable with a standalone test_main entry."""
import re

OTHERS = {
    "vectors": """middle/packed_bytes middle/vector_identities middle/vector_limits middle/vector_loop_entry
        backend/native/vector/wide_integer_runtime""",
    "ABIs and models of other targets": """backend/abi/large_record_runtime backend/native/atomic/wide
        backend/native/record_argument_models backend/native/variadic/two_banks frontend/address_taken_statics
        language/address_space""",
    "a second file or macros": """backend/native/aggregate/bit_field_rules backend/native/merge_constants
        backend/native/merge_strings_second backend/native/range_designators/runtime backend/native/tail_returns/shared
        backend/native/variadic/unnamed_caller middle/replaceable_calls""",
    "identities that keep the bits of a NaN": "middle/floating_identities",
}
others = {name for names in OTHERS.values() for name in names.split()}


def programs(tests):
    return [
            path for area in ("middle", "backend", "frontend", "language") for path in sorted((tests / area).rglob("*.x"))
            if str(path.relative_to(tests).with_suffix("")) not in others
            and re.search(r"global\s+[iu]32\s+test_main\s*\(", path.read_text(errors="replace"))]
