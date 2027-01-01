# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# RISC-V ELF psABI, integer and hardware floating-point calling conventions.

abi "ilp32" {
    architecture = "riscv";
    address_bits = 32;
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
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
    type.long_double = "f128";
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
    variadic_home_bank = "integer";
    variadic_home_base = -32;
    variadic_home_stride = 4;
    variadic_va_list_bytes = 4;
    variadic_va_list_alignment = 4;
    reserved_registers = ["x0", "x2", "x3", "x4"];
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31", "memory"];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17"];
        results = ["x10", "x11"];
    }
    bank "reference" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17"];
    }
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -32;
        stride = 4;
        llvm_va_list_offset = 0;
    }
    rule "zero" { match = ["zero"]; action = "ignore"; }
    rule "small" {
        match = ["integer"];
        members = "none";
        action = "direct";
        bank = "integer";
        max_bits = 32;
        carrier_bits = 32;
        promotion = "type";
        extension = "sign";
    }
    rule "unnamed" {
        applies_to = ["variadic_arguments"];
        match = ["any"];
        members = "none";
        max_bits = 64;
        action = "coerce";
        bank = "integer";
        unit_bits = 32;
        cursor_alignment = "value";
        stack_alignment = "value";
    }
    rule "words" {
        match = ["any"];
        members = "none";
        action = "coerce";
        max_bits = 64;
        bank = "integer";
        unit_bits = 32;
        stack_alignment = "value";
    }
    # Pointers to arguments are part of the ordinary register save area.
    # The hidden result pointer has no corresponding return register.
    rule "large-argument" {
        applies_to = ["fixed_arguments", "variadic_arguments"];
        match = ["any"];
        members = "none";
        action = "indirect";
        bank = "integer";
    }
    rule "large" {
        match = ["any"];
        members = "none";
        action = "indirect";
        bank = "reference";
    }
}

abi "rvx32" {
    architecture = "riscv";
    inherits = "ilp32";
    aliases = ["x", "auto"];
    private_carrier_bits = 32;
}

abi "ilp32e" {
    architecture = "riscv";
    inherits = "ilp32";
    elf_abi_tag = "embedded";
    stack_alignment = 4;
    variadic_home_base = -24;
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31", "memory"];
    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15"];
        results = ["x10", "x11"];
    }
    bank "reference" {
        class = "integer";
        cursor = "integer";
        register_bits = 32;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15"];
    }
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -24;
        stride = 4;
        llvm_va_list_offset = 0;
    }
    remove rule "unnamed";
}

abi "ilp32f" {
    architecture = "riscv";
    inherits = "ilp32";
    elf_abi_tag = "single";
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f28", "f29", "f30", "f31", "memory"];
    call_preserved_views = ["single8", "single9", "single18", "single19", "single20", "single21", "single22", "single23", "single24", "single25", "single26", "single27"];
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 32;
        arguments = ["f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17"];
        results = ["f10", "f11"];
    }
    rule "fp" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["floating"];
        action = "direct";
        max_bits = 32;
        bank = "floating";
        require_argument_bank_capacity = true;
    }
    rule "integer-member" {
        before = "small";
        members = "only";
        match = ["integer", "pointer"];
        action = "direct";
        max_bits = 32;
        bank = "integer";
    }
    rule "fp-record" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["structure", "array"];
        action = "flatten";
        max_members = 2;
        member_banks = ["integer", "floating"];
        required_member_bank = "floating";
        require_argument_bank_capacity = true;
    }
}

abi "ilp32d" {
    architecture = "riscv";
    inherits = "ilp32";
    elf_abi_tag = "double";
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f28", "f29", "f30", "f31", "memory"];
    call_preserved_views = ["f8", "f9", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27"];
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = ["f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17"];
        results = ["f10", "f11"];
    }
    rule "fp" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["floating"];
        action = "direct";
        max_bits = 64;
        bank = "floating";
        require_argument_bank_capacity = true;
    }
    rule "integer-member" {
        before = "small";
        members = "only";
        match = ["integer", "pointer"];
        action = "direct";
        max_bits = 32;
        bank = "integer";
    }
    rule "fp-record" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["structure", "array"];
        action = "flatten";
        max_members = 2;
        member_banks = ["integer", "floating"];
        required_member_bank = "floating";
        require_argument_bank_capacity = true;
    }
}

abi "lp64" {
    architecture = "riscv";
    address_bits = 64;
    llvm_calling_convention = "";
    gcc_calling_attribute = "";
    type.char = "u8";
    type.short = "i16";
    type.int = "i32";
    type.long = "i64";
    type.long_long = "i64";
    type.size_t = "u64";
    type.ptrdiff_t = "i64";
    type.intmax_t = "i64";
    type.wchar_t = "i32";
    type.wint_t = "u32";
    type.float = "f32";
    type.double = "f64";
    type.long_double = "f128";
    compilation_selectable = true;
    function_selectable = true;
    argument_register_failure = "partial";
    result_register_failure = "error";
    stack_layout = "packed";
    writable_stack_arguments = true;
    argument_stack_base = 0;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    return_address_bytes = 0;
    stack_order = ["arguments"];
    variadic_supported = true;
    variadic_home_bank = "integer";
    variadic_home_base = -64;
    variadic_home_stride = 8;
    variadic_va_list_bytes = 8;
    variadic_va_list_alignment = 8;
    reserved_registers = ["x0", "x2", "x3", "x4"];
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31", "memory"];

    bank "integer" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17"];
        results = ["x10", "x11"];
    }
    bank "reference" {
        class = "integer";
        cursor = "integer";
        register_bits = 64;
        arguments = ["x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17"];
    }
    variadic_state "va_list" {
        type = "void*";
        kind = "cursor_address";
        cursor = "integer";
        base = -64;
        stride = 8;
        llvm_va_list_offset = 0;
    }
    rule "zero" { match = ["zero"]; action = "ignore"; }
    rule "small" {
        match = ["integer"];
        members = "none";
        action = "direct";
        bank = "integer";
        max_bits = 32;
        carrier_bits = 32;
        promotion = "type";
        extension = "sign";
    }
    rule "unnamed" {
        applies_to = ["variadic_arguments"];
        match = ["any"];
        members = "none";
        max_bits = 128;
        action = "coerce";
        bank = "integer";
        unit_bits = 64;
        cursor_alignment = "value";
        stack_alignment = "value";
    }
    rule "words" {
        match = ["any"];
        members = "none";
        action = "coerce";
        max_bits = 128;
        bank = "integer";
        unit_bits = 64;
        stack_alignment = "value";
    }
    # Pointers to arguments are part of the ordinary register save area.
    # The hidden result pointer has no corresponding return register.
    rule "large-argument" {
        applies_to = ["fixed_arguments", "variadic_arguments"];
        match = ["any"];
        members = "none";
        action = "indirect";
        bank = "integer";
    }
    rule "large" {
        match = ["any"];
        members = "none";
        action = "indirect";
        bank = "reference";
    }
}

abi "rvx64" {
    architecture = "riscv";
    inherits = "lp64";
    aliases = ["x", "auto"];
    private_carrier_bits = 64;
}

abi "lp64f" {
    architecture = "riscv";
    inherits = "lp64";
    elf_abi_tag = "single";
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f28", "f29", "f30", "f31", "memory"];
    call_preserved_views = ["single8", "single9", "single18", "single19", "single20", "single21", "single22", "single23", "single24", "single25", "single26", "single27"];
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 32;
        arguments = ["f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17"];
        results = ["f10", "f11"];
    }
    rule "fp" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["floating"];
        action = "direct";
        max_bits = 32;
        bank = "floating";
        require_argument_bank_capacity = true;
    }
    rule "integer-member" {
        before = "small";
        members = "only";
        match = ["integer", "pointer"];
        action = "direct";
        max_bits = 64;
        bank = "integer";
    }
    rule "fp-record" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["structure", "array"];
        action = "flatten";
        max_members = 2;
        member_banks = ["integer", "floating"];
        required_member_bank = "floating";
        require_argument_bank_capacity = true;
    }
}

abi "lp64d" {
    architecture = "riscv";
    inherits = "lp64";
    elf_abi_tag = "double";
    call_clobbers = ["x1", "x5", "x6", "x7", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x28", "x29", "x30", "x31", "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f28", "f29", "f30", "f31", "memory"];
    call_preserved_views = ["f8", "f9", "f18", "f19", "f20", "f21", "f22", "f23", "f24", "f25", "f26", "f27"];
    bank "floating" {
        class = "floating";
        cursor = "floating";
        register_bits = 64;
        arguments = ["f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17"];
        results = ["f10", "f11"];
    }
    rule "fp" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["floating"];
        action = "direct";
        max_bits = 64;
        bank = "floating";
        require_argument_bank_capacity = true;
    }
    rule "integer-member" {
        before = "small";
        members = "only";
        match = ["integer", "pointer"];
        action = "direct";
        max_bits = 64;
        bank = "integer";
    }
    rule "fp-record" {
        before = "small";
        applies_to = ["fixed_arguments", "results"];
        match = ["structure", "array"];
        action = "flatten";
        max_members = 2;
        member_banks = ["integer", "floating"];
        required_member_bank = "floating";
        require_argument_bank_capacity = true;
    }
}

cpu "generic" {
    architecture = "riscv";
    features = ["i"];
    # Conservative single-issue estimates for an unspecified core.
    issue_width = 1;
    in_order = true;
    schedule = ["load=2", "mul=3", "div-min=6", "div-max=66",
                "fadd-s=4", "fmul-s=4", "fma-s=4", "fadd-d=5", "fmul-d=5", "fma-d=5"];
    instruction "mul" { latency = 3; }
    instruction "mulh" { latency = 3; }
    instruction "mulhu" { latency = 3; }
    instruction "div" { latency = 6; }
    instruction "divu" { latency = 6; }
    instruction "lw" { latency = 2; }
    instruction "ld" { latency = 2; }
    operand_names = [
        "rm.rne=0", "rm.rtz=1", "rm.rdn=2", "rm.rup=3", "rm.rmm=4", "rm.dyn=7",
        "fence.w=1", "fence.r=2", "fence.rw=3", "fence.o=4", "fence.ow=5", "fence.or=6",
        "fence.orw=7", "fence.i=8", "fence.iw=9", "fence.ir=10", "fence.irw=11", "fence.io=12",
        "fence.iow=13", "fence.ior=14", "fence.iorw=15",
        # Privileged architecture, CSR address map.
        "csr.fflags=1", "csr.frm=2", "csr.fcsr=3", "csr.vstart=8", "csr.vxsat=9", "csr.vxrm=10",
        "csr.vcsr=15", "csr.ssp=17", "csr.seed=21", "csr.jvt=23", "csr.sstatus=256", "csr.sie=260",
        "csr.stvec=261", "csr.scounteren=262", "csr.senvcfg=266", "csr.sstateen0=268",
        "csr.sstateen1=269", "csr.sstateen2=270", "csr.sstateen3=271", "csr.sieh=276",
        "csr.scountinhibit=288", "csr.sscratch=320", "csr.sepc=321", "csr.scause=322",
        "csr.stval=323", "csr.sip=324", "csr.stimecmp=333", "csr.sctrctl=334", "csr.sctrstatus=335",
        "csr.siselect=336", "csr.sireg=337", "csr.sireg2=338", "csr.sireg3=339", "csr.siph=340",
        "csr.sireg4=341", "csr.sireg5=342", "csr.sireg6=343", "csr.stopei=348", "csr.stimecmph=349",
        "csr.sctrdepth=351", "csr.satp=384", "csr.srmcfg=385", "csr.vsstatus=512", "csr.vsie=516",
        "csr.vstvec=517", "csr.vsieh=532", "csr.vsscratch=576", "csr.vsepc=577", "csr.vscause=578",
        "csr.vstval=579", "csr.vsip=580", "csr.vstimecmp=589", "csr.vsctrctl=590",
        "csr.vsiselect=592", "csr.vsireg=593", "csr.vsireg2=594", "csr.vsireg3=595", "csr.vsiph=596",
        "csr.vsireg4=597", "csr.vsireg5=598", "csr.vsireg6=599", "csr.vstopei=604",
        "csr.vstimecmph=605", "csr.vsatp=640", "csr.mstatus=768", "csr.misa=769", "csr.medeleg=770",
        "csr.mideleg=771", "csr.mie=772", "csr.mtvec=773", "csr.mcounteren=774", "csr.mvien=776",
        "csr.mvip=777", "csr.menvcfg=778", "csr.mstateen0=780", "csr.mstateen1=781",
        "csr.mstateen2=782", "csr.mstateen3=783", "csr.mstatush=784", "csr.medelegh=786",
        "csr.midelegh=787", "csr.mieh=788", "csr.mvienh=792", "csr.mviph=793", "csr.menvcfgh=794",
        "csr.mstateen0h=796", "csr.mstateen1h=797", "csr.mstateen2h=798", "csr.mstateen3h=799",
        "csr.mcountinhibit=800", "csr.mcyclecfg=801", "csr.minstretcfg=802", "csr.mhpmevent3=803",
        "csr.mhpmevent4=804", "csr.mhpmevent5=805", "csr.mhpmevent6=806", "csr.mhpmevent7=807",
        "csr.mhpmevent8=808", "csr.mhpmevent9=809", "csr.mhpmevent10=810", "csr.mhpmevent11=811",
        "csr.mhpmevent12=812", "csr.mhpmevent13=813", "csr.mhpmevent14=814", "csr.mhpmevent15=815",
        "csr.mhpmevent16=816", "csr.mhpmevent17=817", "csr.mhpmevent18=818", "csr.mhpmevent19=819",
        "csr.mhpmevent20=820", "csr.mhpmevent21=821", "csr.mhpmevent22=822", "csr.mhpmevent23=823",
        "csr.mhpmevent24=824", "csr.mhpmevent25=825", "csr.mhpmevent26=826", "csr.mhpmevent27=827",
        "csr.mhpmevent28=828", "csr.mhpmevent29=829", "csr.mhpmevent30=830", "csr.mhpmevent31=831",
        "csr.mscratch=832", "csr.mepc=833", "csr.mcause=834", "csr.mtval=835", "csr.mip=836",
        "csr.mtinst=842", "csr.mtval2=843", "csr.mctrctl=846", "csr.miselect=848", "csr.mireg=849",
        "csr.mireg2=850", "csr.mireg3=851", "csr.miph=852", "csr.mireg4=853", "csr.mireg5=854",
        "csr.mireg6=855", "csr.mtopei=860", "csr.pmpcfg0=928", "csr.pmpcfg1=929", "csr.pmpcfg2=930",
        "csr.pmpcfg3=931", "csr.pmpcfg4=932", "csr.pmpcfg5=933", "csr.pmpcfg6=934", "csr.pmpcfg7=935",
        "csr.pmpcfg8=936", "csr.pmpcfg9=937", "csr.pmpcfg10=938", "csr.pmpcfg11=939",
        "csr.pmpcfg12=940", "csr.pmpcfg13=941", "csr.pmpcfg14=942", "csr.pmpcfg15=943",
        "csr.pmpaddr0=944", "csr.pmpaddr1=945", "csr.pmpaddr2=946", "csr.pmpaddr3=947",
        "csr.pmpaddr4=948", "csr.pmpaddr5=949", "csr.pmpaddr6=950", "csr.pmpaddr7=951",
        "csr.pmpaddr8=952", "csr.pmpaddr9=953", "csr.pmpaddr10=954", "csr.pmpaddr11=955",
        "csr.pmpaddr12=956", "csr.pmpaddr13=957", "csr.pmpaddr14=958", "csr.pmpaddr15=959",
        "csr.pmpaddr16=960", "csr.pmpaddr17=961", "csr.pmpaddr18=962", "csr.pmpaddr19=963",
        "csr.pmpaddr20=964", "csr.pmpaddr21=965", "csr.pmpaddr22=966", "csr.pmpaddr23=967",
        "csr.pmpaddr24=968", "csr.pmpaddr25=969", "csr.pmpaddr26=970", "csr.pmpaddr27=971",
        "csr.pmpaddr28=972", "csr.pmpaddr29=973", "csr.pmpaddr30=974", "csr.pmpaddr31=975",
        "csr.pmpaddr32=976", "csr.pmpaddr33=977", "csr.pmpaddr34=978", "csr.pmpaddr35=979",
        "csr.pmpaddr36=980", "csr.pmpaddr37=981", "csr.pmpaddr38=982", "csr.pmpaddr39=983",
        "csr.pmpaddr40=984", "csr.pmpaddr41=985", "csr.pmpaddr42=986", "csr.pmpaddr43=987",
        "csr.pmpaddr44=988", "csr.pmpaddr45=989", "csr.pmpaddr46=990", "csr.pmpaddr47=991",
        "csr.pmpaddr48=992", "csr.pmpaddr49=993", "csr.pmpaddr50=994", "csr.pmpaddr51=995",
        "csr.pmpaddr52=996", "csr.pmpaddr53=997", "csr.pmpaddr54=998", "csr.pmpaddr55=999",
        "csr.pmpaddr56=1000", "csr.pmpaddr57=1001", "csr.pmpaddr58=1002", "csr.pmpaddr59=1003",
        "csr.pmpaddr60=1004", "csr.pmpaddr61=1005", "csr.pmpaddr62=1006", "csr.pmpaddr63=1007",
        "csr.scontext=1448", "csr.hstatus=1536", "csr.hedeleg=1538", "csr.hideleg=1539",
        "csr.hie=1540", "csr.htimedelta=1541", "csr.hcounteren=1542", "csr.hgeie=1543",
        "csr.hvien=1544", "csr.hvictl=1545", "csr.henvcfg=1546", "csr.hstateen0=1548",
        "csr.hstateen1=1549", "csr.hstateen2=1550", "csr.hstateen3=1551", "csr.hedelegh=1554",
        "csr.hidelegh=1555", "csr.htimedeltah=1557", "csr.hvienh=1560", "csr.henvcfgh=1562",
        "csr.hstateen0h=1564", "csr.hstateen1h=1565", "csr.hstateen2h=1566", "csr.hstateen3h=1567",
        "csr.htval=1603", "csr.hip=1604", "csr.hvip=1605", "csr.hviprio1=1606", "csr.hviprio2=1607",
        "csr.htinst=1610", "csr.hviph=1621", "csr.hviprio1h=1622", "csr.hviprio2h=1623",
        "csr.hgatp=1664", "csr.hcontext=1704", "csr.mcyclecfgh=1825", "csr.minstretcfgh=1826",
        "csr.mhpmevent3h=1827", "csr.mhpmevent4h=1828", "csr.mhpmevent5h=1829",
        "csr.mhpmevent6h=1830", "csr.mhpmevent7h=1831", "csr.mhpmevent8h=1832",
        "csr.mhpmevent9h=1833", "csr.mhpmevent10h=1834", "csr.mhpmevent11h=1835",
        "csr.mhpmevent12h=1836", "csr.mhpmevent13h=1837", "csr.mhpmevent14h=1838",
        "csr.mhpmevent15h=1839", "csr.mhpmevent16h=1840", "csr.mhpmevent17h=1841",
        "csr.mhpmevent18h=1842", "csr.mhpmevent19h=1843", "csr.mhpmevent20h=1844",
        "csr.mhpmevent21h=1845", "csr.mhpmevent22h=1846", "csr.mhpmevent23h=1847",
        "csr.mhpmevent24h=1848", "csr.mhpmevent25h=1849", "csr.mhpmevent26h=1850",
        "csr.mhpmevent27h=1851", "csr.mhpmevent28h=1852", "csr.mhpmevent29h=1853",
        "csr.mhpmevent30h=1854", "csr.mhpmevent31h=1855", "csr.mnscratch=1856", "csr.mnepc=1857",
        "csr.mncause=1858", "csr.mnstatus=1860", "csr.mseccfg=1863", "csr.mseccfgh=1879",
        "csr.tselect=1952", "csr.tdata1=1953", "csr.tdata2=1954", "csr.tdata3=1955", "csr.tinfo=1956",
        "csr.tcontrol=1957", "csr.mcontext=1960", "csr.dcsr=1968", "csr.dpc=1969",
        "csr.dscratch0=1970", "csr.dscratch1=1971", "csr.mcycle=2816", "csr.minstret=2818",
        "csr.mhpmcounter3=2819", "csr.mhpmcounter4=2820", "csr.mhpmcounter5=2821",
        "csr.mhpmcounter6=2822", "csr.mhpmcounter7=2823", "csr.mhpmcounter8=2824",
        "csr.mhpmcounter9=2825", "csr.mhpmcounter10=2826", "csr.mhpmcounter11=2827",
        "csr.mhpmcounter12=2828", "csr.mhpmcounter13=2829", "csr.mhpmcounter14=2830",
        "csr.mhpmcounter15=2831", "csr.mhpmcounter16=2832", "csr.mhpmcounter17=2833",
        "csr.mhpmcounter18=2834", "csr.mhpmcounter19=2835", "csr.mhpmcounter20=2836",
        "csr.mhpmcounter21=2837", "csr.mhpmcounter22=2838", "csr.mhpmcounter23=2839",
        "csr.mhpmcounter24=2840", "csr.mhpmcounter25=2841", "csr.mhpmcounter26=2842",
        "csr.mhpmcounter27=2843", "csr.mhpmcounter28=2844", "csr.mhpmcounter29=2845",
        "csr.mhpmcounter30=2846", "csr.mhpmcounter31=2847", "csr.mcycleh=2944", "csr.minstreth=2946",
        "csr.mhpmcounter3h=2947", "csr.mhpmcounter4h=2948", "csr.mhpmcounter5h=2949",
        "csr.mhpmcounter6h=2950", "csr.mhpmcounter7h=2951", "csr.mhpmcounter8h=2952",
        "csr.mhpmcounter9h=2953", "csr.mhpmcounter10h=2954", "csr.mhpmcounter11h=2955",
        "csr.mhpmcounter12h=2956", "csr.mhpmcounter13h=2957", "csr.mhpmcounter14h=2958",
        "csr.mhpmcounter15h=2959", "csr.mhpmcounter16h=2960", "csr.mhpmcounter17h=2961",
        "csr.mhpmcounter18h=2962", "csr.mhpmcounter19h=2963", "csr.mhpmcounter20h=2964",
        "csr.mhpmcounter21h=2965", "csr.mhpmcounter22h=2966", "csr.mhpmcounter23h=2967",
        "csr.mhpmcounter24h=2968", "csr.mhpmcounter25h=2969", "csr.mhpmcounter26h=2970",
        "csr.mhpmcounter27h=2971", "csr.mhpmcounter28h=2972", "csr.mhpmcounter29h=2973",
        "csr.mhpmcounter30h=2974", "csr.mhpmcounter31h=2975", "csr.cycle=3072", "csr.time=3073",
        "csr.instret=3074", "csr.hpmcounter3=3075", "csr.hpmcounter4=3076", "csr.hpmcounter5=3077",
        "csr.hpmcounter6=3078", "csr.hpmcounter7=3079", "csr.hpmcounter8=3080",
        "csr.hpmcounter9=3081", "csr.hpmcounter10=3082", "csr.hpmcounter11=3083",
        "csr.hpmcounter12=3084", "csr.hpmcounter13=3085", "csr.hpmcounter14=3086",
        "csr.hpmcounter15=3087", "csr.hpmcounter16=3088", "csr.hpmcounter17=3089",
        "csr.hpmcounter18=3090", "csr.hpmcounter19=3091", "csr.hpmcounter20=3092",
        "csr.hpmcounter21=3093", "csr.hpmcounter22=3094", "csr.hpmcounter23=3095",
        "csr.hpmcounter24=3096", "csr.hpmcounter25=3097", "csr.hpmcounter26=3098",
        "csr.hpmcounter27=3099", "csr.hpmcounter28=3100", "csr.hpmcounter29=3101",
        "csr.hpmcounter30=3102", "csr.hpmcounter31=3103", "csr.vl=3104", "csr.vtype=3105",
        "csr.vlenb=3106", "csr.cycleh=3200", "csr.timeh=3201", "csr.instreth=3202",
        "csr.hpmcounter3h=3203", "csr.hpmcounter4h=3204", "csr.hpmcounter5h=3205",
        "csr.hpmcounter6h=3206", "csr.hpmcounter7h=3207", "csr.hpmcounter8h=3208",
        "csr.hpmcounter9h=3209", "csr.hpmcounter10h=3210", "csr.hpmcounter11h=3211",
        "csr.hpmcounter12h=3212", "csr.hpmcounter13h=3213", "csr.hpmcounter14h=3214",
        "csr.hpmcounter15h=3215", "csr.hpmcounter16h=3216", "csr.hpmcounter17h=3217",
        "csr.hpmcounter18h=3218", "csr.hpmcounter19h=3219", "csr.hpmcounter20h=3220",
        "csr.hpmcounter21h=3221", "csr.hpmcounter22h=3222", "csr.hpmcounter23h=3223",
        "csr.hpmcounter24h=3224", "csr.hpmcounter25h=3225", "csr.hpmcounter26h=3226",
        "csr.hpmcounter27h=3227", "csr.hpmcounter28h=3228", "csr.hpmcounter29h=3229",
        "csr.hpmcounter30h=3230", "csr.hpmcounter31h=3231", "csr.scountovf=3488", "csr.stopi=3504",
        "csr.hgeip=3602", "csr.vstopi=3760", "csr.mvendorid=3857", "csr.marchid=3858",
        "csr.mimpid=3859", "csr.mhartid=3860", "csr.mconfigptr=3861", "csr.mtopi=4016"
    ];
}

# Prefix CPUs name the bases and extension spellings of an ISA string.
cpu "rv32" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 32;
    features = ["rv32"];
    feature_spelling = ["!i:2p1:2p0", "!e:2p0:1p9", "!g", "m:2p0", "a:2p1:2p0", "f:2p2:2p0", "d:2p2:2p0",
                        "c:2p0", "b:1p0", "v:1p0", "h:1p0", "zicsr:2p0", "zifencei:2p0", "zicntr:2p0",
                        "zihpm:2p0", "zmmul:1p0", "zaamo:1p0", "zalrsc:1p0", "zba:1p0", "zbb:1p0", "zbc:1p0",
                        "zbs:1p0", "zbkb:1p0", "zbkc:1p0", "zicond:1p0", "zfa:1p0", "zfh:1p0", "zfhmin:1p0",
                        "zacas:1p0", "zabha:1p0", "zawrs:1p0", "zicbom:1p0", "zicboz:1p0", "zicbop:1p0", "zimop:1p0",
                        "zca:1p0", "zcb:1p0", "zcd:1p0", "zcf:1p0", "zcmp:1p0", "zcmt:1p0", "zcmop:1p0",
                        "zihintpause:1p0", "zihintntl:1p0", "ztso:1p0", "zkt:1p0", "ziccif:1p0", "ziccrse:1p0", "ziccamoa:1p0",
                        "zicclsm:1p0", "za64rs:1p0", "zic64b:1p0", "zvfhmin:1p0", "zvbb:1p0", "zvkt:1p0", "supm:1p0",
                        "svinval:1p0", "smstateen:1p0", "smrnmi:1p0", "smctr:1p0", "ssctr:1p0", "zvl128b:1p0"];
}

cpu "rv64" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 64;
    features = ["rv64"];
    feature_spelling = ["!i:2p1:2p0", "!e:2p0:1p9", "!g", "m:2p0", "a:2p1:2p0", "f:2p2:2p0", "d:2p2:2p0",
                        "c:2p0", "b:1p0", "v:1p0", "h:1p0", "zicsr:2p0", "zifencei:2p0", "zicntr:2p0",
                        "zihpm:2p0", "zmmul:1p0", "zaamo:1p0", "zalrsc:1p0", "zba:1p0", "zbb:1p0", "zbc:1p0",
                        "zbs:1p0", "zbkb:1p0", "zbkc:1p0", "zicond:1p0", "zfa:1p0", "zfh:1p0", "zfhmin:1p0",
                        "zacas:1p0", "zabha:1p0", "zawrs:1p0", "zicbom:1p0", "zicboz:1p0", "zicbop:1p0", "zimop:1p0",
                        "zca:1p0", "zcb:1p0", "zcd:1p0", "zcf:1p0", "zcmp:1p0", "zcmt:1p0", "zcmop:1p0",
                        "zihintpause:1p0", "zihintntl:1p0", "ztso:1p0", "zkt:1p0", "ziccif:1p0", "ziccrse:1p0", "ziccamoa:1p0",
                        "zicclsm:1p0", "za64rs:1p0", "zic64b:1p0", "zvfhmin:1p0", "zvbb:1p0", "zvkt:1p0", "supm:1p0",
                        "svinval:1p0", "smstateen:1p0", "smrnmi:1p0", "smctr:1p0", "ssctr:1p0", "zvl128b:1p0"];
}

cpu "generic-rv64" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zifencei"];
}

cpu "generic-rv32" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 32;
    features = ["rv32", "i", "m", "a", "c", "zicsr", "zifencei"];
}

# U74 Core Complex Manual 21G3, section 3.3 and tables 6, 179 and 180.
# Load assumes an L1 hit. Most ALU inputs can wait for M2.
cpu "sifive-u74" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zifencei", "zicntr"];
    issue_width = 2;
    in_order = true;
    schedule = ["load=3", "mul=3", "div-min=6", "div-max=68", "load-alu=1",
                "fadd-s=5", "fmul-s=5", "fma-s=5", "fadd-d=7", "fmul-d=7", "fma-d=7"];
    instruction "lw" { latency = 3; }
    instruction "ld" { latency = 3; }
}

# XuanTie C906 and C910 user manuals (2024-06-27), chapters 4 and 3.
# Use the shortest listed cached load and integer operation latencies.
cpu "thead-c906" {
    architecture = "riscv";
    inherits = "generic-rv64";
    issue_width = 1;
    in_order = true;
    schedule = ["load=2", "mul=3", "div-min=5", "div-max=36",
                "fadd-s=3", "fmul-s=3", "fma-s=4", "fadd-d=4", "fmul-d=4", "fma-d=5"];
    instruction "div" { latency = 5; }
    instruction "divu" { latency = 5; }
}

cpu "thead-c910" {
    architecture = "riscv";
    inherits = "generic-rv64";
    issue_width = 3;
    in_order = false;
    schedule = ["load=3", "mul=4", "div-min=3", "div-max=20",
                "fadd-s=3", "fmul-s=4", "fma-s=5", "fadd-d=3", "fmul-d=4", "fma-d=5"];
    instruction "mul" { latency = 4; }
    instruction "mulh" { latency = 4; }
    instruction "mulhu" { latency = 4; }
    instruction "div" { latency = 3; }
    instruction "divu" { latency = 3; }
    instruction "lw" { latency = 3; }
    instruction "ld" { latency = 3; }
}

# SiFive Performance P550 product description.
cpu "sifive-p550" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zifencei"];
    issue_width = 3;
    in_order = false;
}

# Hazard3 manual, appendix A, fast multiplier and two divide bits per cycle.
cpu "hazard3" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 32;
    features = ["rv32", "i", "m", "a", "c", "zicsr", "zifencei", "zba", "zbb", "zbs", "zcb", "zcmp"];
    issue_width = 1;
    in_order = true;
    schedule = ["load=2", "mul=1", "div-min=18", "div-max=19"];
    instruction "mul" { latency = 1; }
    instruction "mulh" { latency = 1; }
    instruction "mulhu" { latency = 1; }
    instruction "div" { latency = 18; }
    instruction "divu" { latency = 18; }
}

cpu "rva20u64" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zicntr", "ziccif", "ziccrse", "ziccamoa", "zicclsm"];
}

cpu "rva20" { architecture = "riscv"; address_bits = 64; inherits = "rva20u64"; }
cpu "rva22u64" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zicntr", "ziccif", "ziccrse", "ziccamoa", "zicclsm", "b", "zihpm", "za64rs", "zihintpause", "zic64b", "zicbom", "zicbop", "zicboz", "zfhmin", "zkt"];
}

cpu "rva22" { architecture = "riscv"; address_bits = 64; inherits = "rva22u64"; }
cpu "rva23u64" {
    architecture = "riscv";
    inherits = "generic";
    address_bits = 64;
    features = ["rv64", "i", "m", "a", "f", "d", "c", "zicsr", "zicntr", "ziccif", "ziccrse", "ziccamoa", "zicclsm", "b", "zihpm", "za64rs", "zihintpause", "zic64b", "zicbom", "zicbop", "zicboz", "zfhmin", "zkt", "v", "zvfhmin", "zvbb", "zvkt", "zihintntl", "zicond", "zimop", "zcmop", "zcb", "zfa", "zawrs", "supm"];
}

cpu "rva23" { architecture = "riscv"; address_bits = 64; inherits = "rva23u64"; }

profile "riscv32-elf" {
    target = "riscv32-unknown-elf";
    default_for = ["riscv32-*"];
    abi = "auto";
    mangling = "cross";
    m.arch = "generic-rv32";
}

profile "riscv32-linux" {
    target = "riscv32-unknown-linux-gnu";
    default_for = ["riscv32-*-linux*", "riscv32-linux*"];
    abi = "auto";
    mangling = "cross";
    m.arch = "generic-rv32";
}

profile "riscv64-elf" {
    target = "riscv64-unknown-elf";
    default_for = ["riscv64-*"];
    abi = "auto";
    mangling = "cross";
    m.arch = "generic-rv64";
}

profile "riscv64-linux" {
    target = "riscv64-unknown-linux-gnu";
    default_for = ["riscv64-*-linux*", "riscv64-linux*"];
    abi = "auto";
    mangling = "cross";
    m.arch = "generic-rv64";
}

abi "riscv_machine" {
    architecture = "riscv";
    interrupt = ["machine"];
    interrupt_return = ["mret"];
    entry_stack_residue = 0;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    call_clobbers = ["memory"];
}

abi "riscv_supervisor" {
    architecture = "riscv";
    interrupt = ["supervisor"];
    interrupt_return = ["sret"];
    entry_stack_residue = 0;
    stack_alignment = 16;
    stack_slot_bytes = 4;
    call_clobbers = ["memory"];
}

abi "linux-start32" {
    architecture = "riscv";
    address_bits = 32;
    aliases = ["linux-start"];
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

abi "linux-start64" {
    architecture = "riscv";
    address_bits = 64;
    aliases = ["linux-start"];
    no_caller = true;
    stack_alignment = 16;
    stack_slot_bytes = 8;
    variadic_supported = true;
    variadic_va_list_bytes = 8;
    variadic_va_list_alignment = 8;
    variadic_state "va_list" {
        type = "void*";
        kind = "stack_address";
        alignment = 8;
    }
    rule "word" {
        match = ["integer", "pointer"];
        min_bits = 64;
        max_bits = 64;
        applies_to = ["arguments"];
        action = "stack";
    }
}
