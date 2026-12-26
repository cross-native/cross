# A stack-only child can replace the list and remove the original x32
# areas without inheriting a dependency on saved registers.
abi "stack-list" {
    inherits = "x32";
    remove variadic_save_banks;
    remove variadic_save_alignment;
    remove variadic_state "overflow_arg_area";
    remove variadic_state "gp_arg_area";
    remove variadic_state "fp_arg_area";
    variadic_va_list_bytes = 4;
    variadic_state "va_list" { type = "void*"; kind = "stack_address"; }
    rule "on-stack" {
        after = "zero";
        match = ["any"];
        action = "stack";
        applies_to = ["variadic_arguments"];
    }
}
