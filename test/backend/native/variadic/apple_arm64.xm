# Exercise Apple arm64's stack-only unnamed arguments on an ELF target.
abi "apple-varargs" {
    inherits = "aapcs64";
    variadic_save_banks = [];
    variadic_va_list_bytes = 8;
    remove variadic_state "__stack";
    remove variadic_state "__gr_top";
    remove variadic_state "__vr_top";
    remove variadic_state "__gr_offs";
    remove variadic_state "__vr_offs";

    variadic_state "va_list" {
        type = "void*";
        kind = "stack_address";
        alignment = 8;
    }

    rule "unnamed" {
        before = "integer";
        match = ["any"];
        action = "stack";
        applies_to = ["variadic_arguments"];
    }
}
