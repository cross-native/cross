instruction "stack_word" {
    architecture = "mips";
    isa_mode = "micromips";
    operands = ["rt:gpr", "address:mem(sp,u5x4)"];
    excludes = ["mips32r6", "mips64r6"];
    encoding = "010010 rt:5 address.offset:5";
}

instruction "small_constant" {
    architecture = "mips";
    isa_mode = "mips16";
    extend = true;
    operands = ["rx:compact", "imm:u16"];
    encoding = "11110 imm[10:5] imm[15:11] 01101 rx:3 000 imm[4:0]";
}
