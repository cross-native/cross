address_space "bank" {
    bits = 32;
    base_object = "bank_base";
    byte_order = "big";
}

address_space "fixed" {
    bits = 16;
    base = 4096;
    byte_order = "little";
}

address_space "code32" {
    bits = 32;
    base = 4096;
}

address_space "code64" {
    bits = 64;
    base = 4096;
}
