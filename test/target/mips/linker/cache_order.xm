# Instruction caches of 256 bytes in 32-byte lines: direct mapped, and two
# ways.
cpu "tiny-direct" {
    architecture = "mips";
    inherits = "mips3";
    cache "l1i" { level = 1; kind = "instruction"; size = 256; line = 32; ways = 1; }
}
cpu "tiny-twoway" {
    architecture = "mips";
    inherits = "mips3";
    cache "l1i" { level = 1; kind = "instruction"; size = 256; line = 32; ways = 2; }
}
