# Force floating operands, including short-lived constants and call results,
# through homes while retaining the normal integer palette and ABI transport.
profile "floating-spill" {
    target = "mips-unknown-elf";
    abi = "o32";
    mangling = "cross";
    m.arch = "vr4300";
    reserved_registers = [
        "f6", "f7", "f8", "f9", "f10", "f11", "f12", "f13",
        "f14", "f15", "f16", "f17", "f18", "f19", "f20", "f21",
        "f22", "f23", "f24", "f25", "f26", "f27", "f28", "f29",
        "f30", "f31"
    ];
}
