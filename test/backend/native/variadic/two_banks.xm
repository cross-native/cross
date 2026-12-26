# The order of the saved banks differs from the order of the cursor fields.
abi "two-banks" {
    inherits = "sysv_abi";
    variadic_save_banks = ["wide", "integer", "floating"];
    bank "integer" {
        class = "integer";
        register_bits = 64;
        arguments = ["rsi", "rdi", "rdx"];
        results = ["rax"];
    }
    bank "wide" {
        class = "integer";
        register_bits = 64;
        arguments = ["r8", "r9"];
        results = ["rax"];
    }
    rule "wide" {
        before = "integer";
        match = ["integer"];
        min_bits = 64;
        max_bits = 64;
        action = "direct";
        bank = "wide";
        applies_to = ["variadic_arguments"];
    }
    variadic_state "remaining" {
        kind = "cursor_offset";
        cursor = "wide";
        base = 2;
        stride = -1;
        type = "u8";
    }
    variadic_state "va_list" {
        kind = "record_address";
        type = "void*";
        fields = ["gp_offset", "remaining", "overflow_arg_area", "reg_save_area"];
    }
}
