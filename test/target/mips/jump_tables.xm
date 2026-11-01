# A data base that takes compiler constants, and with them jump tables,
# up to 256 bytes.
data_base "jump-table-pool" {
    base = "gp";
    sections = [".sdata"];
    max_size = 256;
    kinds = ["literal"];
}
