# PowerPC ABI, CPU, and profile definitions for 32-bit big-endian systems. The
# compiled target registry holds the registers and features; this model owns
# the calling conventions, the CPUs, and the profiles.

# The Cross ABI. More arguments and results travel in registers than under the
# C ABIs: records of up to four members of one floating type take a register
# for each, and other records of up to 16 bytes take general registers. The
# frame keeps no chain, so nothing lies below the stack arguments. r11 and
# r12, which linker thunks may change, carry nothing.
abi "x" {
    architecture = "powerpc";
    address_bits = 32;
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    compilation_selectable = true;
    function_selectable = true;
    argument_register_failure = "partial";
    result_register_failure = "error";
    stack_layout = "packed";
    writable_stack_arguments = true;
    argument_stack_base = 0;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_save_banks = ["integer", "floating"];
    variadic_save_alignment = 8;
    reserved_registers = ["r2", "r13"];
    call_clobbers = [
        "r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10",
        "f11", "f12", "f13", "cr0", "cr1", "cr5", "cr6", "cr7", "lr", "ctr",
        "xer", "ca", "fpscr", "memory"
    ];
    call_preserved_views = [
        "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23",
        "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31"
    ];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = [
            "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10"
        ];
        results = ["r3", "r4", "r5", "r6"];
    }

    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = [
            "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10",
            "f11", "f12", "f13"
        ];
        results = ["f1", "f2", "f3", "f4"];
    }

    variadic_state "overflow_arg_area" {
        type = "void*";
        kind = "stack_address";
        alignment = 4;
    }

    variadic_state "gp_arg_area" {
        type = "u32*";
        kind = "register_save_address";
        cursor = "integer";
        stride = 4;
    }

    variadic_state "fp_arg_area" {
        type = "f64*";
        kind = "register_save_address";
        cursor = "floating";
        base = 32;
        stride = 8;
    }

    variadic_state "gp_offset" {
        type = "u32";
        kind = "cursor_offset";
        cursor = "integer";
        stride = 1;
    }

    variadic_state "fp_offset" {
        type = "u32";
        kind = "cursor_offset";
        cursor = "floating";
        stride = 1;
    }

    variadic_state "va_list" {
        type = "void*";
        kind = "record_address";
        fields = ["gp_offset", "fp_offset", "overflow_arg_area",
                  "gp_arg_area", "fp_arg_area"];
    }

    rule "zero" {
        match = ["zero"];
        action = "ignore";
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 32;
        carrier_bits = 32;
    }

    rule "integer-wide" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 128;
        unit_bits = 32;
    }

    rule "floating" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 64;
        requires_features = ["hard-float"];
    }

    # Without floating-point registers, and for f128, floating values travel
    # as integers.
    rule "floating-soft" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 32;
        max_bits = 128;
        unit_bits = 32;
    }

    rule "paired" {
        match = ["vector"];
        action = "split";
        bank = "floating";
        min_bits = 64;
        max_bits = 256;
        unit_bits = 64;
        requires_features = ["paired"];
    }

    rule "homogeneous" {
        match = ["aggregate", "array"];
        action = "flatten";
        uniform_members = true;
        max_members = 4;
        member_banks = ["floating"];
    }

    rule "record" {
        match = ["aggregate", "array", "vector"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 128;
        unit_bits = 32;
    }

    rule "result-memory" {
        match = ["any"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "argument-memory" {
        match = ["any"];
        action = "stack";
        applies_to = ["arguments"];
    }
}

abi "srr" {
    architecture = "powerpc";
    interrupt = ["irq"];
    interrupt_return = ["rfi"];
    stack_alignment = 16;
    stack_slot_bytes = 4;
    reserved_registers = ["r2", "r13"];
    call_clobbers = ["memory"];
}

abi "srr_nested" {
    inherits = "srr";
    interrupt = ["irq_nested"];
    save_exception_state = true;
}

# The System V ABI of 32-bit GNU/Linux. The two words at the stack pointer
# belong to the frame chain and to the callee's return address. A 64-bit
# integer takes a pair of registers that starts at an odd-numbered one, and
# after one that finds no pair no later integer takes a register. Records
# travel by reference and return through a hidden pointer. CR1's EQ bit tells
# a variadic function whether a floating-point register holds an argument.
abi "sysv_ppc" {
    architecture = "powerpc";
    address_bits = 32;
    aliases = ["ppc-sysv"];
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    # The C types, for $::meta::abi_type and the format checkers. Plain char
    # is unsigned.
    type.char = "u8";
    type.short = "i16";
    type.int = "i32";
    type.long = "i32";
    type.long_long = "i64";
    type.size_t = "u32";
    type.ptrdiff_t = "i32";
    type.intmax_t = "i64";
    type.wchar_t = "i32";
    type.wint_t = "u32";
    type.float = "f32";
    type.double = "f64";
    compilation_selectable = true;
    function_selectable = true;
    argument_register_failure = "stack";
    result_register_failure = "error";
    stack_layout = "packed";
    writable_stack_arguments = true;
    argument_stack_base = 8;
    back_chain = 0;
    link_word = 4;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_count_cursor = "floating";
    variadic_count_register = "cr1eq";
    variadic_count_bits = 1;
    variadic_save_banks = ["integer", "floating"];
    variadic_save_alignment = 8;
    # r2 is the thread pointer, and r13 the base of small data.
    reserved_registers = ["r2", "r13"];
    call_clobbers = [
        "r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10",
        "f11", "f12", "f13", "cr0", "cr1", "cr5", "cr6", "cr7", "lr", "ctr",
        "xer", "ca", "fpscr", "memory"
    ];
    call_preserved_views = [
        "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23",
        "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31"
    ];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = [
            "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10"
        ];
        results = ["r3", "r4"];
    }

    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = [
            "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8"
        ];
        results = ["f1"];
    }

    variadic_state "gpr" {
        type = "u8";
        kind = "cursor_offset";
        cursor = "integer";
        stride = 1;
        limit = 8;
    }

    variadic_state "fpr" {
        type = "u8";
        kind = "cursor_offset";
        cursor = "floating";
        stride = 1;
        limit = 8;
    }

    variadic_state "overflow_arg_area" {
        type = "void*";
        kind = "stack_address";
        alignment = 4;
    }

    variadic_state "reg_save_area" {
        type = "void*";
        kind = "register_save_address";
    }

    variadic_state "va_list" {
        type = "void*";
        kind = "record_address";
        fields = ["gpr", "fpr", "overflow_arg_area", "reg_save_area"];
    }

    rule "zero" {
        match = ["zero"];
        action = "ignore";
    }

    rule "integer" {
        match = ["integer", "pointer"];
        action = "direct";
        bank = "integer";
        min_bits = 1;
        max_bits = 32;
        carrier_bits = 32;
        promotion = "type";
    }

    rule "integer-wide-argument" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 64;
        unit_bits = 32;
        cursor_alignment = 2;
        stack_alignment = 8;
        register_failure = "exhaust";
        applies_to = ["arguments"];
    }

    rule "integer-wide-result" {
        match = ["integer"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 64;
        unit_bits = 32;
        applies_to = ["results"];
    }

    rule "floating" {
        match = ["floating"];
        action = "direct";
        bank = "floating";
        min_bits = 32;
        max_bits = 64;
        requires_features = ["hard-float"];
    }

    # Without floating-point registers, floating values travel as integers.
    rule "floating-soft" {
        match = ["floating"];
        action = "direct";
        bank = "integer";
        min_bits = 32;
        max_bits = 32;
        forbids_features = ["hard-float"];
    }

    rule "floating-soft-wide-argument" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 64;
        unit_bits = 32;
        cursor_alignment = 2;
        stack_alignment = 8;
        register_failure = "exhaust";
        applies_to = ["arguments"];
        forbids_features = ["hard-float"];
    }

    rule "floating-soft-wide-result" {
        match = ["floating"];
        action = "split";
        bank = "integer";
        min_bits = 33;
        max_bits = 64;
        unit_bits = 32;
        applies_to = ["results"];
        forbids_features = ["hard-float"];
    }

    rule "result-memory" {
        match = ["integer", "pointer", "floating", "pair", "aggregate", "array", "zero"];
        action = "indirect";
        bank = "integer";
        applies_to = ["results"];
    }

    rule "argument-memory" {
        match = ["integer", "pointer", "floating", "pair", "aggregate", "array", "zero"];
        action = "indirect";
        bank = "integer";
        applies_to = ["arguments"];
    }
}

# The embedded ABI of devkitPPC and other bare-metal toolchains: records of up
# to eight bytes return in r3 and r4, the stack is aligned to eight bytes, and
# r2 holds the base of constant small data.
abi "eabi_ppc" {
    inherits = "sysv_ppc";
    aliases = ["ppc-eabi"];
    stack_alignment = 8;
    type.long_double = "f64";

    rule "record-result" {
        match = ["aggregate", "array"];
        action = "coerce";
        bank = "integer";
        min_bits = 1;
        max_bits = 64;
        unit_bits = 32;
        short_unit_first = true;
        applies_to = ["results"];
        before = "result-memory";
    }
}

# The 6xx and 7xx families. The instruction table states the costs of the
# generic core. Every core here has a floating-point unit.
cpu "generic" { architecture = "powerpc"; features = ["hard-float"]; }
cpu "601" { architecture = "powerpc"; inherits = "generic"; }
cpu "603" { architecture = "powerpc"; inherits = "generic"; features = ["fp-graphics"]; issue_width = 2; }
cpu "603e" { architecture = "powerpc"; inherits = "603"; }
cpu "604" { architecture = "powerpc"; inherits = "generic"; features = ["fp-graphics"]; issue_width = 4; }
cpu "604e" { architecture = "powerpc"; inherits = "604"; }

cpu "750" {
    architecture = "powerpc";
    inherits = "generic";
    features = ["fp-graphics"];
    issue_width = 2;
    in_order = true;
    # Broadway timings. The second completion slot takes an integer
    # operation or a load. Floating results forward before retirement.
    schedule = ["integer-units=2", "alu=1", "load=2", "store=2",
                "store-entries=3", "store-data=2", "store-readback=1", "divide=20",
                "multiply=5", "multiply-high-unsigned=6", "multiply-immediate=2", "multiply-bits=8",
                "float=3", "double-multiply=4", "double-interval=2", "convert-interval=2",
                "float-divide=18", "double-divide=32", "special=2", "carry=2", "to-counter=2",
                "completion-entries=6", "completion-width=2", "float-completion=2",
                "second.integer=1", "second.load=1", "branch-lookahead=5"];
    instruction "adde" { latency = 2; issue = 2; }
    instruction "adde." { latency = 2; issue = 2; }
    instruction "addeo" { latency = 2; issue = 2; }
    instruction "addeo." { latency = 2; issue = 2; }
    instruction "addme" { latency = 2; issue = 2; }
    instruction "addme." { latency = 2; issue = 2; }
    instruction "addmeo" { latency = 2; issue = 2; }
    instruction "addmeo." { latency = 2; issue = 2; }
    instruction "addze" { latency = 2; issue = 2; }
    instruction "addze." { latency = 2; issue = 2; }
    instruction "addzeo" { latency = 2; issue = 2; }
    instruction "addzeo." { latency = 2; issue = 2; }
    instruction "subfe" { latency = 2; issue = 2; }
    instruction "subfe." { latency = 2; issue = 2; }
    instruction "subfeo" { latency = 2; issue = 2; }
    instruction "subfeo." { latency = 2; issue = 2; }
    instruction "subfme" { latency = 2; issue = 2; }
    instruction "subfme." { latency = 2; issue = 2; }
    instruction "subfmeo" { latency = 2; issue = 2; }
    instruction "subfmeo." { latency = 2; issue = 2; }
    instruction "subfze" { latency = 2; issue = 2; }
    instruction "subfze." { latency = 2; issue = 2; }
    instruction "subfzeo" { latency = 2; issue = 2; }
    instruction "subfzeo." { latency = 2; issue = 2; }
    instruction "mulli" { latency = 3; issue = 3; minimum_latency = 2; minimum_issue = 2; }
    instruction "mullw" { latency = 5; issue = 5; minimum_latency = 2; minimum_issue = 2; }
    instruction "mullw." { latency = 5; issue = 5; minimum_latency = 2; minimum_issue = 2; }
    instruction "mullwo" { latency = 5; issue = 5; minimum_latency = 2; minimum_issue = 2; }
    instruction "mullwo." { latency = 5; issue = 5; minimum_latency = 2; minimum_issue = 2; }
    instruction "divw" { latency = 20; issue = 20; }
    instruction "divw." { latency = 20; issue = 20; }
    instruction "divwo" { latency = 20; issue = 20; }
    instruction "divwo." { latency = 20; issue = 20; }
    instruction "divwu" { latency = 20; issue = 20; }
    instruction "divwu." { latency = 20; issue = 20; }
    instruction "divwuo" { latency = 20; issue = 20; }
    instruction "divwuo." { latency = 20; issue = 20; }
    instruction "mulhw" { latency = 5; issue = 5; minimum_latency = 2; minimum_issue = 2; }
    instruction "mulhw." { latency = 5; issue = 5; minimum_latency = 2; minimum_issue = 2; }
    instruction "mulhwu" { latency = 6; issue = 6; minimum_latency = 2; minimum_issue = 2; }
    instruction "mulhwu." { latency = 6; issue = 6; minimum_latency = 2; minimum_issue = 2; }
    instruction "fdiv" { latency = 32; issue = 32; }
    instruction "fdiv." { latency = 32; issue = 32; }
    instruction "fdivs" { latency = 18; issue = 18; }
    instruction "fdivs." { latency = 18; issue = 18; }
    instruction "fctiwz" { issue = 2; }
    instruction "fctiwz." { issue = 2; }
    instruction "fcmpu" { issue = 2; }
    instruction "fcmpo" { issue = 2; }
    instruction "ps_div" { latency = 18; issue = 18; }
    instruction "ps_div." { latency = 18; issue = 18; }
    instruction "crand" { latency = 2; issue = 2; }
    instruction "crandc" { latency = 2; issue = 2; }
    instruction "creqv" { latency = 2; issue = 2; }
    instruction "crnand" { latency = 2; issue = 2; }
    instruction "crnor" { latency = 2; issue = 2; }
    instruction "cror" { latency = 2; issue = 2; }
    instruction "crorc" { latency = 2; issue = 2; }
    instruction "crxor" { latency = 2; issue = 2; }
    instruction "crset" { latency = 2; issue = 2; }
    instruction "crclr" { latency = 2; issue = 2; }
    instruction "crmove" { latency = 2; issue = 2; }
    instruction "crnot" { latency = 2; issue = 2; }
    instruction "mcrf" { latency = 2; issue = 2; }
    instruction "mfcr" { latency = 2; issue = 2; }
    instruction "mtcrf" { latency = 2; issue = 2; }
    instruction "mflr" { latency = 2; issue = 2; }
    instruction "mtlr" { latency = 2; issue = 2; }
    instruction "mfctr" { latency = 2; issue = 2; }
    instruction "mtctr" { latency = 2; issue = 2; }
    cache "l1i" { level = 1; kind = "instruction"; size = 32768; line = 32; ways = 8; replacement = "pseudo-lru"; }
    cache "l1d" { level = 1; kind = "data"; size = 32768; line = 32; ways = 8; replacement = "pseudo-lru"; }
}
cpu "740" { architecture = "powerpc"; inherits = "750"; }
cpu "g3" { architecture = "powerpc"; inherits = "750"; }

# The 750CL adds paired singles; Gekko (Nintendo GameCube) introduced them,
# and Broadway (Wii) and the three cores of Espresso (Wii U) keep them.
cpu "750cl" { architecture = "powerpc"; inherits = "750"; features = ["fp-graphics", "paired"]; }
cpu "gekko" { architecture = "powerpc"; inherits = "750cl"; }
cpu "broadway" { architecture = "powerpc"; inherits = "750cl"; }
cpu "espresso" {
    architecture = "powerpc";
    inherits = "750cl";
    features = ["fp-graphics", "paired", "dcbst-before-stwcx"];
}

# Small data. The program sets r13 to _SDA_BASE_ and r2 to _SDA2_BASE_.
data_base "ppc-sda" {
    base = "r13";
    sections = [".sdata", ".sbss"];
    max_size = 8;
    kinds = ["writable"];
    external = true;
}

data_base "ppc-sda2" {
    base = "r2";
    sections = [".sdata2", ".sbss2"];
    max_size = 8;
    kinds = ["readonly", "literal"];
    external = true;
}

# The ELF initializer tables, whose entries C startup code calls.
init_table "powerpc-elf-init" {
    section = ".init_array";
    priority_section = ".init_array.";
    abi = "sysv_ppc";
}

init_table "powerpc-elf-fini" {
    section = ".fini_array";
    priority_section = ".fini_array.";
    abi = "sysv_ppc";
}

# PowerPC GNU/Linux. C interfaces select sysv_ppc explicitly.
profile "powerpc-linux" {
    minimum_protection_unit = 4096;
    default_for = ["powerpc-*-linux*", "powerpc-linux*"];
    target = "powerpc-unknown-linux-gnu";
    abi = "x";
    mangling = "cross";
    constructors = "powerpc-elf-init";
    destructors = "powerpc-elf-fini";
    m.arch = "750";
    m.risc-cisc-balance = 0;
}

# Bare-metal PowerPC ELF.
profile "powerpc-eabi" {
    inherits = "powerpc-linux";
    remove minimum_protection_unit;
    default_for = ["powerpc-*"];
    target = "powerpc-none-eabi";
}

profile "gamecube" {
    inherits = "powerpc-eabi";
    minimum_protection_unit = 4096;
    default_for = [];
    data_bases = ["ppc-sda", "ppc-sda2"];
    known_registers = ["gqr0=0", "gqr2=0x00040004", "gqr3=0x00050005", "gqr4=0x00060006", "gqr5=0x00070007"];
    fp_denormal_result = "flush";
    m.arch = "gekko";
}

profile "wii" {
    inherits = "gamecube";
    m.arch = "broadway";
}

profile "wiiu" {
    inherits = "powerpc-eabi";
    minimum_protection_unit = 4096;
    default_for = [];
    data_bases = ["ppc-sda", "ppc-sda2"];
    known_registers = ["gqr0=0"];
    m.arch = "espresso";
}

abi "linux-start" {
    architecture = "powerpc";
    address_bits = 32;
    no_caller = true;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    variadic_supported = true;
    variadic_va_list_bytes = 4;
    variadic_va_list_alignment = 4;
    variadic_state "va_list" {
        type = "void*";
        kind = "stack_address";
        alignment = 4;
    }
    rule "word" {
        match = ["integer", "pointer"];
        min_bits = 32;
        max_bits = 32;
        applies_to = ["arguments"];
        action = "stack";
    }
}
