# Target-independent optimization presets and debug entries. Every preset
# setting names a public typed option; target modules may add
# target-constrained presets under other names.

optimization "O0" {
    f.optimize-for = "debug";
    f.ccp-rounds = 1;
    f.if-conversion-limit = 6;
    f.if-conversion-memory-limit = 6;
    f.unroll-factor = 2;
    f.peel-limit = 0;
    f.thread-jumps-limit = 0;
    f.size-loop-growth = 0;
    f.vector-interleave = 2;
    f.tree-ccp = false;
    f.tree-bit-ccp = false;
    f.tree-copy-prop = false;
    f.tree-dce = false;
    f.tree-dse = false;
    f.tree-fre = false;
    f.tree-pre = false;
    f.tree-sra = false;
    f.tree-tail-merge = false;
    f.tree-sink = false;
    f.thread-jumps = false;
    f.tree-cfg-cleanup = false;
    f.ivopts = false;
    f.move-loop-invariants = false;
    f.unroll-loops = false;
    f.peel-loops = false;
    f.loop-bounds-from-extents = false;
    f.optimize-crc = false;
    f.tree-reassoc = false;
    f.tree-slsr = false;
    f.div-by-constant = false;
    f.share-operations = false;
    f.wide-digit-division = false;
    f.tree-loop-distribute-patterns = false;
    f.tree-loop-rotate = false;
    f.tree-loop-vectorize = false;
    f.tree-early-exit-vectorize = false;
    f.tree-slp-vectorize = false;
    f.if-conversion = false;
    f.expensive-optimizations = false;
    f.machine-combine = false;
    f.vector-combine = false;
    f.machine-cse = false;
    f.machine-load-cse = false;
    f.machine-dce = false;
    f.compare-branch-fusion = false;
    f.compare-select-fusion = false;
    f.jump-tables = false;
    f.store-merging = false;
    f.tree-switch-conversion = false;
    f.bit-tests = false;
    f.combine-addresses = false;
    f.fold-memory-operands = false;
    f.schedule-insns = false;
    f.schedule-insns2 = false;
    f.modulo-sched = false;
    f.delayed-branch = false;
    f.rename-registers = false;
    f.reorder-blocks = false;
    f.reorder-blocks-and-partition = false;
    f.crossjumping = false;
    f.merge-function-tails = false;
    f.merge-frames = false;
    f.register-allocation = false;
    f.rematerialize = false;
    f.spill-to-registers = false;
    f.optimize-sibling-calls = false;
    f.cprop-registers = false;
    f.peephole2 = false;
    f.inline-functions = false;
    f.inline-functions-called-once = false;
    f.inline-once-insns = 2700;
    f.inline-cold-ws-permille = 0;
    f.inline-once-growth = 10;
    f.inline-limit = 36;
    f.omit-frame-pointer = false;
    f.elide-noreturn-saves = false;
    f.shrink-wrap = false;
    f.shrink-wrap-separate = false;
    f.stack-reuse = "none";
    f.align-loops = false;
    f.ipa-ra = false;
    f.ipa-vrp = false;
    f.ipa-pure-const = false;
    f.ipa-modref = false;
    f.strict-aliasing = false;
    f.merge-constants = false;
    f.merge-functions = "off";
    f.code-hoisting = false;
    f.ipa-reference-addressable = false;
    f.private-abi = false;
    f.ipa-cp-clone = false;
}

# Og keeps values in registers and leaves out what moves code, removes
# stores, or removes frames: inlining, loop-invariant motion, dead-store
# elimination, sibling calls, and delay-slot filling.
optimization "Og" {
    inherits = "O0";
    f.share-operations = true;
    f.merge-constants = true;
    f.tree-ccp = true;
    f.tree-bit-ccp = true;
    f.tree-copy-prop = true;
    f.tree-dce = true;
    f.tree-fre = true;
    f.div-by-constant = true;
    f.tree-cfg-cleanup = true;
    f.machine-combine = true;
    f.machine-dce = true;
    f.compare-branch-fusion = true;
    f.combine-addresses = true;
    f.jump-tables = true;
    f.reorder-blocks = true;
    f.register-allocation = true;
    f.cprop-registers = true;
    f.omit-frame-pointer = true;
}

# O1 enables what Og enables, and more.
optimization "O1" {
    inherits = "Og";
    f.merge-functions = "proven";
    f.optimize-for = "speed";
    f.delayed-branch = true;
    f.loop-bounds-from-extents = true;
    f.tree-dse = true;
    f.tree-sink = true;
    f.inline-functions = true;
    f.inline-functions-called-once = true;
    f.inline-limit = 14;
    f.inline-large-function = 2700;
    f.elide-noreturn-saves = true;
    f.spill-to-registers = true;
    f.shrink-wrap = true;
    f.shrink-wrap-separate = true;
    f.stack-reuse = "all";
    f.align-loops = true;
    f.move-loop-invariants = true;
    f.ipa-modref = true;
    f.ipa-reference-addressable = true;
    f.optimize-sibling-calls = true;
    f.peephole2 = true;
}

optimization "O2" {
    inherits = "O1";
    f.store-merging = true;
    f.tree-switch-conversion = true;
    f.bit-tests = true;
    f.strict-aliasing = true;
    f.ccp-rounds = 2;
    f.if-conversion-memory-limit = 12;
    f.unroll-factor = 4;
    f.unroll-register-pressure = true;
    f.peel-limit = 72;
    f.peel-times = 16;
    f.thread-jumps-limit = 6;
    f.vector-interleave = 4;
    f.vector-loop-growth = 96;
    f.vector-max-alias-checks = 4;
    f.inline-limit = 48;
    f.partial-inlining = true;
    f.inline-growth-outside-loops = 40;
    f.inline-unit-growth = 30;
    f.inline-hot-limit = 72;
    f.crossjumping = true;
    f.merge-function-tails = true;
    f.reorder-blocks-and-partition = true;
    f.ipa-ra = true;
    f.ipa-vrp = true;
    f.ipa-pure-const = true;
    f.private-abi = true;
    f.tree-sra = true;
    f.tree-pre = true;
    f.code-hoisting = true;
    f.tree-tail-merge = true;
    f.thread-jumps = true;
    f.ivopts = true;
    f.if-conversion = true;
    f.tree-loop-vectorize = true;
    f.tree-early-exit-vectorize = true;
    f.tree-slp-vectorize = true;
    f.unroll-loops = true;
    f.peel-loops = true;
    f.optimize-crc = true;
    f.tree-reassoc = true;
    f.tree-slsr = true;
    f.tree-loop-distribute-patterns = true;
    f.tree-loop-rotate = true;
    f.vector-combine = true;
    f.machine-cse = true;
    f.machine-load-cse = true;
    f.compare-select-fusion = true;
    f.fold-memory-operands = true;
    f.schedule-insns = true;
    f.schedule-insns2 = true;
    f.modulo-sched = true;
    f.rename-registers = true;
    f.rematerialize = true;
    f.wide-digit-division = true;
}

optimization "O3" {
    inherits = "O2";
    f.expensive-optimizations = true;
    f.ccp-rounds = 3;
    f.if-conversion-limit = 12;
    f.unroll-factor = 4;
    f.peel-limit = 192;
    f.vector-interleave = 4;
    f.vector-loop-growth = 192;
    f.vector-max-alias-checks = 8;
    f.inline-unit-growth = 40;
    f.inline-hot-limit = 160;
    f.large-unit-insns = 4096;
    f.ipa-cp-clone = true;
    f.ipa-cp-unit-growth = 10;
    f.ipa-cp-function-growth = 100;
    f.unroll-loops = true;
}

optimization "Os" {
    inherits = "O2";
    f.tree-early-exit-vectorize = false;
    f.optimize-for = "size";
    f.merge-frames = true;
    f.unroll-factor = 2;
    f.vector-interleave = 2;
    f.thread-jumps-limit = 0;
    f.size-loop-growth = 2;
    f.if-conversion-limit = 2;
    f.partial-inlining = false;
    f.inline-limit = 10;
    f.inline-growth-outside-loops = 0;
    f.inline-unit-growth = false;
    f.inline-hot-limit = 0;
    f.tree-pre = false;
    f.modulo-sched = false;
    f.unroll-loops = false;
    f.peel-loops = false;
    f.if-conversion = true;
    f.align-loops = false;
    f.reorder-blocks-and-partition = false;
}

optimization "Oz" {
    inherits = "Os";
    f.optimize-for = "minimum-size";
    f.size-loop-growth = 0;
    f.inline-limit = 4;
}

# Platform unwind emitters.
unwind "cfi" { format = "cfi"; }
unwind "seh" { format = "seh"; }

# Debugging information that -g emits; profiles name one with `debug`.
debug "dwarf" {
    format = "dwarf";
    version = 5;
    frame_section = "debug_frame";
    lines = true;
    frames = true;
    variables = true;
    types = true;
}

debug "dwarf-lines" {
    format = "dwarf";
    version = 5;
    frame_section = "debug_frame";
    lines = true;
    frames = true;
    variables = false;
    types = false;
}

address_space "flat32" {
    bits = 32;
}
