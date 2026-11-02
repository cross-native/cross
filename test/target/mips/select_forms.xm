# An R3000 whose branches cost more than a select without one: its selects
# and the conditional assignments that if-conversion turns into selects are
# arithmetic.
cpu "r3000-costly-branches" {
    architecture = "mips";
    inherits = "r3000";
    instruction "b" { latency = 4; issue = 4; }
    instruction "beq" { latency = 4; issue = 4; }
    instruction "bne" { latency = 4; issue = 4; }
    instruction "beqz" { latency = 4; issue = 4; }
    instruction "bnez" { latency = 4; issue = 4; }
    instruction "bltz" { latency = 4; issue = 4; }
    instruction "bgez" { latency = 4; issue = 4; }
    instruction "blez" { latency = 4; issue = 4; }
    instruction "bgtz" { latency = 4; issue = 4; }
}
