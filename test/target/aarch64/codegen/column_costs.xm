# Price each structure load independently. Only -march may remove LD4.
cpu "slow-columns" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "ld2" { latency = 8; }
    instruction "ld3" { issue = 10; }
    instruction "ld4" { available = false; }
}
