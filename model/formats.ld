/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Image format definitions embedded in ld.
 */

format pe(base = __ImageBase, section_align = 0x1000, file_align = 0x200,
          subsystem = 3, dynamic_base = 1, high_entropy_va = 1, nx_compat = 1,
          stack_reserve = 0x200000, stack_commit = 0x1000,
          heap_reserve = 0x100000, heap_commit = 0x1000,
          major_os_version = 4, minor_os_version = 0,
          major_subsystem_version = 5, minor_subsystem_version = 2, timestamp = 0) {
    fixups rebase [[from(image), where(dynamic_base)]];
    sections all [[from(image), where(size != 0)]];
    sections code [[from(image), where(size && executable)]];
    sections init [[from(image), where(loaded && !executable)]];
    sections uninit [[from(image), where(!loaded)]];
    sections pdata [[from(image), where(size && matches(".pdata"))]];

    // Each page block ends on a four-byte boundary. A zero entry is ABSOLUTE.
    [[name(".reloc"), align(section_align)]] reloc {
        records(rebase, group(address >> 12)) {
            mark(block);
            u32le((address & ~0xfff) - base);
            u32le(block_end[index] - block[index]);
            records(group) {
                assert(kind == abs64, "a 32-bit absolute address cannot be rebased");
                u16le(0xa000 | (address & 0xfff));
            }
            pad(align(., 4));
            mark(block_end);
        }
    };

    assert(image.machine == 0x8664, "PE32+ requires AMD64 COFF input");
    assert((base & 0xffff) == 0, "PE image base must be 64 KiB aligned");
    assert(file_align >= 512 && file_align <= 65536 && !(file_align & (file_align - 1)),
           "invalid PE file alignment");
    assert(section_align >= 4096 && section_align >= file_align, "invalid PE section alignment");
    assert(all.count && all.count <= 96, "invalid PE section count");
    assert(pdata.count <= 1 && sum(pdata, size) % 12 == 0, "invalid PE exception table");
    assert(stack_commit <= stack_reserve && heap_commit <= heap_reserve, "PE commit exceeds reserve");

    text("MZ"); pad(0x3c); u32le(nt);
    mark(nt); text("PE\0\0");
    u16le(image.machine); u16le(all.count); u32le(timestamp); fill(8);
    u16le(opt_end - opt); u16le(dynamic_base ? 0x22 : 0x23);

    mark(opt);
    u16le(0x20b); u8(1); u8(0);
    u32le(sum(code, align(size, file_align)));
    u32le(sum(init, align(size, file_align)));
    u32le(sum(uninit, align(size, file_align)));
    mark(entry_rva, image.entry - base);
    assert(entry_rva < align(image.v, section_align) - base, "PE entry outside the image");
    u32le(entry_rva); u32le(code.count ? code.first - base : 0);
    u64le(base); u32le(section_align); u32le(file_align);
    u16le(major_os_version); u16le(minor_os_version); u32le(0);
    u16le(major_subsystem_version); u16le(minor_subsystem_version); u32le(0);
    u32le(align(image.v, section_align) - base); u32le(headers);
    u32le(0); u16le(subsystem);
    u16le(0x8000 | (nx_compat ? 0x100 : 0) | (dynamic_base ? 0x40 : 0) |
          (dynamic_base && high_entropy_va ? 0x20 : 0));
    u64le(stack_reserve); u64le(stack_commit);
    u64le(heap_reserve); u64le(heap_commit);
    u32le(0); u32le(16);

    fill(8);                                             // export
    u32le(DEFINED(__pe_imports) ? __pe_imports - base : 0);
    u32le(DEFINED(__pe_imports) ? __pe_imports_end - __pe_imports : 0);
    fill(8);                                             // resource
    u32le(pdata.count ? pdata.first - base : 0); u32le(sum(pdata, size));
    fill(8);                                             // certificate
    u32le(image.reloc.size ? image.reloc.v - base : 0); u32le(image.reloc.size);
    fill(24);                                            // debug, architecture, global pointer
    u32le(DEFINED(_tls_used) ? _tls_used - base : 0);
    u32le(DEFINED(_tls_used) ? 0x28 : 0);
    fill(16);                                            // load config, bound import
    u32le(DEFINED(__pe_iat) && __pe_iat_end != __pe_iat ? __pe_iat - base : 0);
    u32le(DEFINED(__pe_iat) ? __pe_iat_end - __pe_iat : 0);
    fill(24);                                            // delay import, CLR, reserved
    mark(opt_end);

    records(all) {
        assert(!index || address == next[index - 1], "PE sections must be adjacent");
        mark(next, align(address + size, section_align));
        mark(field); text(name);
        assert(.p - field[index] <= 8, "PE section name exceeds eight bytes");
        pad(field[index] + 8);
        u32le(size); u32le(address - base);
        u32le(loaded ? align(size, file_align) : 0); u32le(loaded ? raw[index] : 0);
        fill(12);
        u32le((executable ? 0x60000020 : loaded ? 0x40000040 : 0x40000080) |
              (writable ? 0x80000000 : 0) | (matches(".reloc") ? 0x02000000 : 0));
    }
    pad(align(.p, file_align)); mark(headers);
    assert(all.first == base + align(headers, section_align), "PE sections must follow the headers");
    records(all) { mark(raw); contents(); pad(align(.p, file_align)); }
}

// Nintendo executable. Partition each directory into consecutive runs,
// coalescing sections separated only by alignment padding.
format dol() {
    sections code [[from(image), where(size && loaded && executable)]];
    sections data [[from(image), where(size && loaded && !executable)]];
    sections zero [[from(image), where(size && !loaded)]];
    assert(image.machine == 20, "DOL requires PowerPC input");

    records(zero) {
        assert(!index || address >= zend[index - 1], "DOL zero sections must be in address order");
        mark(zend, address + size);
    }
    mark(zlimit, zero.count ? zend[zero.count - 1] : 0);
    records(code) {
        mark(cend, address + size);
        mark(cgroup, index && address >= cend[index - 1] && address <= align(cend[index - 1], 32)
                     ? cgroup[index - 1] : index);
        mark(cgap, cgroup[index] == index ? 0 : address - cend[index - 1]);
    }
    records(data) {
        mark(dend, address + size);
        mark(dgroup, index && address >= dend[index - 1] && address <= align(dend[index - 1], 32)
                     ? dgroup[index - 1] : index);
        mark(dgap, dgroup[index] == index ? 0 : address - dend[index - 1]);
    }

    records(code, group(cgroup[index])) {
        assert(index < 7, "DOL has more than 7 code segments");
        u32be(coff[index]);
    }
    pad(0x1c);
    records(data, group(dgroup[index])) {
        assert(index < 11, "DOL has more than 11 data segments");
        u32be(doff[index]);
    }
    pad(0x48);
    records(code, group(cgroup[index])) { u32be(address); }
    pad(0x64);
    records(data, group(dgroup[index])) { u32be(address); }
    pad(0x90);
    records(code, group(cgroup[index])) { u32be(csize[index]); }
    pad(0xac);
    records(data, group(dgroup[index])) { u32be(dsize[index]); }
    pad(0xd8);
    u32be(zero.first); u32be(zlimit - zero.first); u32be(image.entry);
    pad(0x100);

    records(code, group(cgroup[index])) {
        mark(coff);
        records(group) { fill(cgap[index]); contents(); }
        pad(align(.p, 32));
        mark(csize, .p - coff[index]);
        assert(!(address & 31), "unaligned DOL code segment");
        assert(address >= zlimit || address + csize[index] <= zero.first, "DOL zero range overlaps code");
    }
    records(data, group(dgroup[index])) {
        mark(doff);
        records(group) { fill(dgap[index]); contents(); }
        pad(align(.p, 32));
        mark(dsize, .p - doff[index]);
        assert(!(address & 31), "unaligned DOL data segment");
        assert(address >= zlimit || address + dsize[index] <= zero.first, "DOL zero range overlaps data");
    }
}
