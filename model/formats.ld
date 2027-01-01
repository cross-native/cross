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
    exports slots [[from(image), sort(ordinal)]];
    exports named [[from(image), where(!noname)]];
    fixups rebase [[from(image), where(dynamic_base)]];
    sections all [[from(image), where(size != 0)]];
    symbols syms [[from(image), files, where(!image.strip_all && (type == 4 || section_index))]];
    sections code [[from(image), where(size && executable)]];
    sections init [[from(image), where(loaded && !executable)]];
    sections uninit [[from(image), where(!loaded)]];
    sections pdata [[from(image), where(size && matches(".pdata"))]];

    [[name(".edata"), align(section_align), readonly]] edata {
        when(slots.count) {
            mark(directory);
            records(slots) { mark(number, ordinal); }
            u32le(0); u32le(timestamp); u32le(0);
            u32le(module - base); u32le(number[0]);
            u32le(number[slots.count - 1] - number[0] + 1); u32le(named.count);
            u32le(functions - base); u32le(names - base); u32le(ordinals - base);
            mark(functions);
            records(slots) {
                pad(functions + (ordinal - number[0]) * 4);
                u32le((length(forwarder) ? redirect[index] : address) - base);
            }
            mark(names);
            records(named) { u32le(spelling[index] - base); }
            mark(ordinals);
            records(named) { u16le(ordinal - number[0]); }
            mark(module); text(image.module); u8(0);
            records(named) { mark(spelling); text(name); u8(0); }
            records(slots) {
                when(length(forwarder)) { mark(redirect); text(forwarder); u8(0); }
            }
        }
    };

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

    [[by_name, align(section_align), readonly]] debug { *:*(.debug_*) };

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
    u16le(image.machine); u16le(all.count); u32le(timestamp);
    u32le(end != symtab ? symtab : 0); u32le((strings - symtab) / 18);
    u16le(opt_end - opt); u16le((dynamic_base ? 0x22 : 0x23) | (image.shared ? 0x2000 : 0));

    mark(opt);
    u16le(0x20b); u8(1); u8(0);
    u32le(sum(code, align(size, file_align)));
    u32le(sum(init, align(size, file_align)));
    u32le(sum(uninit, align(size, file_align)));
    mark(entry_rva, image.entry ? image.entry - base : 0);
    assert(entry_rva < align(image.v, section_align) - base, "PE entry outside the image");
    u32le(entry_rva); u32le(code.count ? code.first - base : 0);
    u64le(base); u32le(section_align); u32le(file_align);
    u16le(major_os_version); u16le(minor_os_version); u32le(0);
    u16le(major_subsystem_version); u16le(minor_subsystem_version); u32le(0);
    u32le(align(image.v, section_align) - base); u32le(headers);
    u32le(checksum(sum16le, 0, end) + end); u16le(subsystem);
    u16le(0x8000 | (nx_compat ? 0x100 : 0) | (dynamic_base ? 0x40 : 0) |
          (dynamic_base && high_entropy_va ? 0x20 : 0));
    u64le(stack_reserve); u64le(stack_commit);
    u64le(heap_reserve); u64le(heap_commit);
    u32le(0); u32le(16);

    u32le(image.edata.size ? image.edata.v - base : 0); u32le(image.edata.size);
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
        mark(field);
        mark(strpos, index ? strend[index - 1] : 4);
        mark(strend, strpos[index] + (length(name) > 8 ? length(name) + 1 : 0));
        when(length(name) > 8) { text("/"); decimal(strpos[index]); }
        when(length(name) <= 8) { text(name); }
        pad(field[index] + 8);
        u32le(size); u32le(address - base);
        u32le(loaded ? align(size, file_align) : 0); u32le(loaded ? raw[index] : 0);
        fill(12);
        u32le((executable ? 0x60000020 : loaded ? 0x40000040 : 0x40000080) |
              (writable ? 0x80000000 : 0) | ((matches(".reloc") || matches(".debug_*")) ? 0x02000000 : 0));
    }
    pad(align(.p, file_align)); mark(headers);
    assert(all.first == base + align(headers, section_align), "PE sections must follow the headers");
    records(all) { mark(raw); contents(); pad(align(.p, file_align)); }

    mark(symtab);
    records(syms) {
        mark(sym);
        when(type == 4) {
            text(".file"); fill(7); u16le(0xfffe); u16le(0); u8(103);
            u8((length(name) + 17) / 18); text(name);
            pad(sym[index] + 18 * (1 + (length(name) + 17) / 18));
        }
        when(type != 4) {
            when(length(name) <= 8) { text(name); pad(sym[index] + 8); }
            when(length(name) > 8) { u32le(0); u32le(symname[index] - strings); }
            u32le(section_offset & 0xffffffff); u16le(section_index);
            u16le(type == 2 ? 0x20 : 0); u8(binding ? 2 : 3); u8(0);
        }
    }
    mark(strings);
    when(syms.count || strend[all.count - 1] > 4) {
        u32le(end - strings);
        records(all) { when(length(name) > 8) { text(name); u8(0); } }
        records(syms) {
            when(type != 4 && length(name) > 8) { mark(symname); text(name); u8(0); }
        }
    }
    mark(end);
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

// Cafe OS executable. Section addresses are relative to one of the text,
// data and loader areas. The file starts with the directory and checksums.
format rpx(stack_size = 65536, heap_size = 32768) {
    assert(image.machine == 20, "RPX requires PowerPC input");
    sections parts [[from(image), where(size && address < 0xc0000000)]];
    sections modules [[from(image), section("*.imports"), inputs, where(size)]];
    symbols imports [[from(image), section("*.imports"), sort(address), where(binding != 0)]];
    relocations moves [[from(image)]];
    mark(codebase, 0x02000000);
    mark(database, 0x10000000);
    mark(loadbase, 0xc0000000);
    assert(image.entry >= codebase && image.entry < codebase + image.code.size, "RPX entry is outside code");
    assert(image.code.v == codebase && image.code.size <= database - codebase, "invalid RPX code area");
    assert(image.bss.v + image.bss.size <= loadbase, "RPX data overlaps loader area");

    u32be(0x7f454c46); u32be(0x010201ca); u8(0xfe); fill(7);
    u16be(0xfe01); u16be(image.machine); u32be(1); u32be(image.entry);
    u32be(0); u32be(64); u32be(0); u16be(52); fill(4);
    u16be(40); u16be(nsections); u16be(symindex + 2);
    pad(64); fill(40);

    // ELF32 section headers. All the data pages, including constants,
    // are writable so that the loader can relocate them.
    records(parts) {
        assert(address >= database || matches(".text"), "unexpected section in RPX code area");
        assert(align <= (address < database ? 32 : 4096), "unsupported RPX section alignment");
        u32be(partname[index]); u32be(loaded ? 1 : 8);
        u32be((loaded ? 0x08000000 : 0) | (address < database ? 6 : 3));
        u32be(address); u32be(loaded ? raw[index] : 0);
        u32be(loaded ? rawend[index] - raw[index] : size);
        fill(8); u32be(align); u32be(0);
    }
    records(modules) {
        assert(matches(".fimport_?*") || matches(".dimport_?*"), "invalid RPX import section name");
        assert(!(size & 7), "RPX import slots must be eight bytes");
        mark(slotbase, address);
        mark(fimport, matches(".fimport_*"));
        u32be(modname[index]); u32be(0x80000002); u32be(matches(".fimport_*") ? 6 : 2);
        u32be(modaddr[index]); u32be(modfile[index]); u32be(modsize[index]);
        fill(8); u32be(16); u32be(0);
    }
    mark(relheaders);
    records(moves, group(locate(parts, address))) {
        u32be(partname[locate(parts, address)] - 5); u32be(4); fill(8);
        u32be(reloff[index]); u32be(relsize[index]); u32be(symindex);
        u32be(1 + locate(parts, address)); u32be(4); u32be(12);
    }
    mark(nrela, (.p - relheaders) / 40);
    mark(symindex, 1 + parts.count + modules.count + nrela);
    mark(nsections, symindex + 5);
    u32be(symname); u32be(2); u32be(2); u32be(symaddr); u32be(symfile); u32be(symsize);
    u32be(symindex + 1); u32be(1 + parts.count); u32be(4); u32be(16);
    u32be(strname); u32be(3); u32be(2); u32be(symaddr + symsize); u32be(strfile); u32be(strsize);
    fill(8); u32be(1); u32be(0);
    u32be(shname); u32be(3); u32be(2); u32be(symaddr + symsize + strsize); u32be(shfile); u32be(shsize);
    fill(8); u32be(1); u32be(0);
    u32be(crcname); u32be(0x80000003); fill(8); u32be(crcfile); u32be(nsections * 4);
    fill(8); u32be(4); u32be(4);
    u32be(infoname); u32be(0x80000004); fill(8); u32be(infofile); u32be(96);
    fill(8); u32be(4); u32be(0);

    pad(align(.p, 64)); mark(crcfile);
    u32be(0);
    records(parts) { u32be(crc32); }
    records(modules) { u32be(checksum(crc32, modfile[index], modfile[index] + modsize[index])); }
    records(moves, group(locate(parts, address))) {
        u32be(checksum(crc32, reloff[index], reloff[index] + relsize[index]));
    }
    u32be(checksum(crc32, symfile, symfile + symsize));
    u32be(checksum(crc32, strfile, strfile + strsize));
    u32be(checksum(crc32, shfile, shfile + shsize));
    u32be(0); u32be(checksum(crc32, infofile, infofile + 96));

    mark(infofile);
    u32be(0xcafe0402);
    u32be(align(image.code.size, 32)); u32be(32);
    u32be(align(image.bss.v + image.bss.size - database, 4096)); u32be(4096);
    u32be(align(symaddr + symsize + strsize + shsize - loadbase, 32)); u32be(32);
    u32be(relend - relfile + 128 * (nrela + 1)); u32be(0);
    u32be(image.sdata.v - database + 0x8000); u32be(image.sdata2.v - database + 0x8000);
    u32be(stack_size); u32be(0); u32be(2); u32be(heap_size); u32be(0);
    u32be(20600); u32be(0); fill(24);

    records(parts) {
        when(loaded && address >= database) {
            mark(raw); u32be(size); contents(zlib_store); mark(rawend);
        }
    }
    assert(imports.count * 8 == sum(modules, size), "RPX needs one global symbol per import slot");
    records(modules) {
        mark(modfile);
        u32be(size / 8); u32be(0); text(substr(name, 9)); u8(0);
        pad(modfile[index] + align(.p - modfile[index], 8));
        mark(header, .p - modfile[index]); fill(size);
        mark(modsize, .p - modfile[index]);
        mark(modaddr, index ? align(modend[index - 1], 16) : loadbase);
        mark(modend, modaddr[index] + modsize[index]);
    }
    mark(symaddr, modules.count ? align(modend[modules.count - 1], 16) : loadbase);
    mark(symfile);
    fill(16);
    records(parts) { u32be(0); u32be(address); u32be(0); u8(3); u8(0); u16be(1 + index); }
    records(imports) {
        mark(lib, locate(modules, address));
        mark(slot, address - slotbase[lib[index]]);
        assert(!(slot[index] & 7) && (!index || address != previous[index - 1]), "invalid RPX import slot");
        mark(previous, address);
        u32be(impname[index]); u32be(modaddr[lib[index]] + header[lib[index]] + slot[index]);
        assert(!type || type == (fimport[lib[index]] ? 2 : 1), "RPX import has the wrong symbol type");
        u32be(0); u8(fimport[lib[index]] ? 0x12 : 0x11); u8(0); u16be(1 + parts.count + lib[index]);
    }
    mark(symsize, .p - symfile);
    mark(strfile); u8(0);
    records(imports) { mark(impname, .p - strfile); text(name); u8(0); }
    mark(strsize, .p - strfile);
    mark(shfile); u8(0);
    records(parts) { text(".rela"); mark(partname, .p - shfile); text(name); u8(0); }
    records(modules) { mark(modname, .p - shfile); text(name); u8(0); }
    mark(symname, .p - shfile); text(".symtab"); u8(0);
    mark(strname, .p - shfile); text(".strtab"); u8(0);
    mark(shname, .p - shfile); text(".shstrtab"); u8(0);
    mark(crcname, .p - shfile); text(".rplcrcs"); u8(0);
    mark(infoname, .p - shfile); text(".rplfileinfo"); u8(0);
    mark(shsize, .p - shfile);
    records(parts) {
        when(loaded && address < database) {
            mark(raw); u32be(size); contents(zlib_store); mark(rawend);
        }
    }

    // REL32 becomes two Green Hills PC-relative halves. The second
    // half's place is two bytes higher, so adjust its addend too.
    mark(relfile);
    records(moves, group(locate(parts, address))) {
        mark(reloff);
        records(group) {
            assert(relocation == 1 || (relocation >= 4 && relocation <= 6) || relocation == 24 ||
                   relocation == 26, "unsupported RPX relocation");
            mark(symbol, 1 + (destination >= loadbase ? parts.count + locate(imports, target)
                                                     : locate(parts, destination)));
            mark(addend, destination >= loadbase ? 0 : (target - destination) & 0xffffffff);
            u32be(address);
            u32be((symbol[index] << 8) | (relocation == 26 ? 252 : relocation == 24 ? 1 : relocation));
            u32be(addend[index]);
            when(relocation == 26) {
                u32be(address + 2); u32be((symbol[index] << 8) | 253); u32be((addend[index] + 2) & 0xffffffff);
            }
        }
        mark(relsize, .p - reloff[index]);
    }
    mark(relend);
}

format gba(title = "CROSS", code = "XCRE", maker = "00", version = 0) {
    sections body [[from(image), where(size && loaded && !matches("logo"))]];
    assert(image.machine == 40, "GBA requires ARM input");
    assert(image.entry >= 0x080000c0 && image.entry < 0x08000000 + image.size + 4 &&
           !(image.entry & 3), "GBA entry must be an A32 address in ROM");
    assert(image.logo.size == 0 || image.logo.size == 156, "expected 156 bytes in .gba.logo");
    u32le(0xea000000 | ((image.entry - 0x08000008) >> 2));
    when(!image.logo.size) {
        note("missing .gba.logo, using zeros (a console needs the 156-byte boot logo)");
    }
    sections(image, "*.logo");
    pad(0xa0);
    text(title); pad(0xac); text(code); pad(0xb0); text(maker); pad(0xb2); u8(0x96);
    pad(0xbc); u8(version); u8((0 - 0x19 - checksum(sum32, 0xa0, 0xbd)) & 255);
    pad(0xc0);
    records(body) {
        assert(load >= 0x080000c0 && load + size <= 0x0a000000, "GBA ROM overflow");
        pad(load - 0x08000000);
        contents();
    }
}

format nds7() {
    assert(image.machine == 40, "DS requires ARM input");
    assert(image.entry == 0x03800000 && image.program.size, "DS ARM7 entry must be at 0x03800000");
    sections(image);
}

format nds(title = "CROSS", code = "####", maker = "00", version = 0) {
    assert(image.machine == 40, "DS requires ARM input");
    assert(image.arm7.size && !(image.arm7.size & 3) && image.arm7.size <= 0xfd80,
           "expected a word-aligned ARM7 program in .nds.arm7");
    assert(image.entry >= image.program.v && image.entry < image.program.v + image.program.size &&
           !(image.entry & 3), "DS ARM9 entry must be an A32 address in the program");

    text(title); pad(12); text(code); pad(16); text(maker);
    pad(0x14); u8(capacity);
    pad(0x1e); u8(version); pad(0x20);
    u32le(file9); u32le(image.entry); u32le(image.program.v); u32le(end9 - file9);
    u32le(file7); u32le(image.arm7.v); u32le(image.arm7.v); u32le(image.arm7.size);
    pad(0x80); u32le(end7); u32le(file9);
    pad(0x15c);
    u16le(checksum(crc16_modbus, 0xc0, 0x15c));
    u16le(checksum(crc16_modbus, 0, 0x15e));
    pad(0x200);
    mark(file9); sections(image, "*.program", "*.itcm", "*.dtcm"); mark(end9);
    pad(align(.p, 512));
    mark(file7); sections(image, "*.arm7"); mark(end7);
    mark(capacity, end7 <= 0x20000 ? 0 : end7 <= 0x40000 ? 1 : end7 <= 0x80000 ? 2 :
                   end7 <= 0x100000 ? 3 : end7 <= 0x200000 ? 4 : end7 <= 0x400000 ? 5 : 6);
    pad(0x20000 << capacity, 255);
}

// The loader walks two streams per segment, each starting at word zero.
format 3dsx() {
    assert(image.machine == 40, "3DSX requires ARM input");
    assert(image.entry == 0 && image.code.size, "3DSX entry must be the first A32 instruction");
    sections parts [[from(image)]];
    records(parts) {
        assert(align <= 4096 && !((address | size) & 4095), "invalid 3DSX page alignment");
    }
    assert(image.code.v == 0 && image.rodata.v == image.code.size &&
           image.data.v == image.rodata.v + image.rodata.size &&
           image.bss.v == image.data.v + image.data.size && image.v < 0x10000000,
           "invalid 3DSX segment layout");
    relocations words [[from(image),
        sort(2 * ((address >= image.rodata.v) + (address >= image.data.v)) +
             (relocation == 3 || relocation == 41 || relocation == 42 || relocation == 56))]];

    text("3DSX"); u16le(32); u16le(8); fill(8);
    u32le(image.code.size); u32le(image.rodata.size);
    u32le(image.data.size + image.bss.size); u32le(image.bss.size);
    mark(headers); fill(24);
    mark(body); sections(image);
    records(words) {
        mark(relative, relocation == 3 || relocation == 41 || relocation == 42 || relocation == 56);
        assert(relative[index] || relocation == 2 || relocation == 38 || relocation == 55,
               "unsupported 3DSX relocation");
        assert(!(address & 3) && target <= image.v, "invalid 3DSX address field");
        mark(segment, (address >= image.rodata.v) + (address >= image.data.v));
        mark(stream, 2 * segment[index] + relative[index]);
        mark(base, segment[index] == 2 ? image.data.v : segment[index] ? image.rodata.v : 0);
        mark(word, (address - base[index]) / 4);
        // PREL31 uses relative sub-type 1. All positions hold image offsets.
        patch32le(body + address, target | (relocation == 42 ? 0x10000000 : 0));
    }
    records(words) {
        mark(first, !index || stream[index] != stream[index - 1]);
        mark(start, first[index] ? .p : start[index - 1]);
        mark(skip, word[index] - (first[index] ? 0 : word[index - 1] + 1));
        assert(skip[index] < 0x4000000, "overlapping 3DSX relocations");
        mark(run, first[index] || skip[index] || !(index % 65535) ? index : run[index - 1]);
        mark(last, index + 1 == words.count || stream[index + 1] != stream[index]);
        when(last[index] || word[index + 1] != word[index] + 1 || !((index + 1) % 65535)) {
            fill32le(skip[run[index]] / 65535, 65535);
            u16le(skip[run[index]] % 65535);
            u16le(index - run[index] + 1);
        }
        when(last[index]) { patch32le(headers + 4 * stream[index], (.p - start[index]) / 4); }
    }
}

fold sum32(u8) {
    state total = 0;
    step { total = total + word; }
    return total & 0xffffffff;
}

fold n64_6102(u32be, 0x100000) {
    state sum = 0xf8ca4ddc;
    state carry = sum;
    state bits = sum;
    state rotated = sum;
    state mix = sum;
    state total = sum;
    state rotation = 0;
    step {
        sum = (sum + word) & 0xffffffff;
        carry = carry + (sum < word);
        bits = bits ^ word;
        rotation = ((word << (word & 31)) | (word >> (32 - (word & 31)))) & 0xffffffff;
        rotated = (rotated + rotation) & 0xffffffff;
        mix = mix ^ (mix > word ? rotation : sum ^ word);
        total = total + (rotated ^ word);
    }
    return ((sum ^ carry ^ bits) << 32) | ((rotated ^ mix ^ total) & 0xffffffff);
}

format z64(timing = 0x80371240, clock = 15, release = 0,
           title = "CROSS", code = "NXCE", version = 0) {
    assert(image.machine == 8 && image.big_endian && image.bits == 32,
           "Z64 requires big-endian ELF32 MIPS input");
    assert(image.ipl3.size == 0 || image.ipl3.size == 4032, "expected 4032 bytes in .n64.ipl3");
    assert(image.program.p == 0x1000 && image.entry == image.program.v && !(image.entry & 3) &&
           image.program.size && image.program.size <= 0x100000, "invalid Z64 boot block");
    u32be(timing); u32be(clock); u32be(image.entry); u32be(release);
    u64be(checksum(n64_6102, 0x1000, 0x101000));
    pad(0x20); text(title); pad(0x34, 32);
    pad(0x3b); text(code); pad(0x3f); u8(version);
    when(!image.ipl3.size) {
        note("missing .n64.ipl3, using zeros (boot requires 4032 bytes of user-supplied IPL3)");
    }
    sections(image, "*.ipl3");
    pad(0x1000);
    sections body [[from(image), where(loaded && size && !matches("ipl3"))]];
    records(body) {
        assert(load + size <= 0x4000000, "Z64 ROM exceeds 64 MiB");
        pad(load); contents();
    }
    pad(.p <= 0x200000 ? 0x200000 : .p <= 0x400000 ? 0x400000 :
        .p <= 0x800000 ? 0x800000 : .p <= 0x1000000 ? 0x1000000 :
        .p <= 0x2000000 ? 0x2000000 : 0x4000000);
}

format psexe(stack = __stack_top, gp = _gp) {
    assert(image.machine == 8 && !image.big_endian && image.bits == 32,
           "PS-X EXE requires little-endian ELF32 MIPS input");
    assert(!(image.program.v & 3) && !(image.program.size & 2047) &&
           !(image.entry & 3) && image.entry >= image.program.v &&
           image.entry < image.program.v + image.program.size, "invalid PS-X EXE program");
    assert(image.bss.v >= image.program.v + image.program.size &&
           !((image.bss.v | image.bss.size) & 3), "invalid PS-X EXE zero range");
    text("PS-X EXE"); fill(8);
    u32le(image.entry); u32le(gp); u32le(image.program.v); u32le(image.program.size);
    fill(8);
    u32le(image.bss.v); u32le(image.bss.size); u32le(stack); u32le(0);
    pad(2048);
    sections(image, "*.program");
}

// An uncompressed PSP module. The first load segment contains the entry,
// module record and read-only data. The second includes zero-filled BSS.
format prx() {
    assert(image.machine == 8 && !image.big_endian && image.bits == 32,
           "PRX requires little-endian ELF32 MIPS input");
    assert(image.code.v == 0 && image.entry == _start && image.entry < image.code.size &&
           !(image.entry & 3), "invalid PRX entry");
    assert(image.module.size == 52 && image.imports.size % 20 == 0, "invalid PSP module or import size");
    mark(rw, image.data.v);
    assert(rw && !(rw & 63) && image.bss.v >= rw && image.v <= 0x1800000, "invalid PRX segments");

    u32be(0x7f454c46); u8(1); u8(1); u8(1); fill(9);
    u16le(0xffa0); u16le(8); u32le(1); u32le(image.entry);
    u32le(52); u32le(0); u32le(image.flags);
    u16le(52); u16le(32); u16le(3); u16le(40); fill(4);
    u32le(1); u32le(raw); u32le(0); u32le(raw + image.module.v);
    u32le(rw); u32le(rw); u32le(5); u32le(64);
    u32le(1); u32le(raw + rw); u32le(rw); u32le(0);
    u32le(image.bss.v - rw); u32le(image.bss.v + image.bss.size - rw);
    u32le(6); u32le(64);
    u32le(0x700000a0); u32le(rel); fill(8); u32le(last - rel);
    fill(8); u32le(4);
    pad(align(.p, 64)); mark(raw);
    sections parts [[from(image), where(size && loaded)]];
    records(parts) { pad(raw + address); contents(); }
    pad(raw + image.bss.v); mark(rel);

    // Generated module, export and resident pointers have no input fixups.
    // The gp field holds an offset into segment one.
    u32le(image.module.v + 32); u32le(0x10002);
    u32le(image.module.v + 36); u32le(2);
    u32le(image.module.v + 40); u32le(2);
    u32le(image.module.v + 44); u32le(2);
    u32le(image.module.v + 48); u32le(2);
    u32le(image.exports.v + 12); u32le(2);
    u32le(image.names.v + 8); u32le(2);
    u32le(image.names.v + 12); u32le(2);

    // Put all high halves immediately before their corresponding low.
    relocations moves [[from(image), sort(2 * partner + (relocation != 5))]];
    records(moves) {
        assert(relocation == 2 || relocation == 4 || relocation == 5 || relocation == 6,
               "unsupported PRX relocation");
        assert(relocation != 5 || partner != address, "unpaired PRX high half");
        assert(!(address & 3) && address + 4 <= image.bss.v, "invalid PRX relocation site");
        mark(site, address >= rw);
        mark(segment, destination >= rw);
        mark(offset, (target - (segment[index] ? rw : 0)) & 0xffffffff);
        u32le(address - (site[index] ? rw : 0));
        u32le(relocation | (site[index] << 8) | (segment[index] << 16));
        when(segment[index]) {
            when(relocation == 2) { patch32le(raw + address, offset[index]); }
            when(relocation == 4) {
                // A module fits in 24 MiB. The top byte retains the opcode.
                assert(offset[index] < 0x4000000, "PRX jump outside module");
                patch16le(raw + address, (offset[index] >> 2) & 0xffff);
                patch8(raw + address + 2, offset[index] >> 18);
            }
            when(relocation == 5) { patch16le(raw + address, ((offset[index] + 0x8000) >> 16) & 0xffff); }
            when(relocation == 6) { patch16le(raw + address, offset[index] & 0xffff); }
        }
    }
    mark(last);
}

format pbp(title = "Cross", category = "MG", version = "1.00") {
    assert(image.machine == 8 && !image.big_endian && image.bits == 32,
           "PBP requires little-endian ELF32 MIPS input");
    assert(image.entry == _start && image.entry >= image.code.v &&
           image.entry < image.code.v + image.code.size, "invalid PBP entry");
    assert(image.module.size == 52 && image.imports.size % 20 == 0, "invalid PSP module or import size");

    text("\0PBP"); u32le(0x10000);
    u32le(sfo); u32le(icon0); u32le(icon1); u32le(pic0); u32le(pic1);
    u32le(elf); u32le(elf); u32le(end);
    mark(sfo);
    text("\0PSF"); u32le(0x101);
    u32le(keys - sfo); u32le(values - sfo); u32le(3);
    u16le(0); u16le(0x204); u32le(catend - values); u32le(4); u32le(0);
    u16le(vkey - keys); u16le(0x204); u32le(vend - ver); u32le(8); u32le(ver - values);
    u16le(tkey - keys); u16le(0x204); u32le(tend - namepos); u32le(128); u32le(namepos - values);
    mark(keys); text("CATEGORY\0"); mark(vkey); text("DISC_VERSION\0"); mark(tkey); text("TITLE\0");
    pad(align(.p, 4));
    mark(values); text(category); u8(0); mark(catend); pad(values + 4);
    mark(ver); text(version); u8(0); mark(vend); pad(ver + 8);
    mark(namepos); text(title); u8(0); mark(tend); pad(namepos + 128);
    mark(icon0); sections(image, "*.icon0");
    mark(icon1); sections(image, "*.icon1");
    mark(pic0); sections(image, "*.pic0");
    mark(pic1); sections(image, "*.pic1");

    // Fixed-address ELF32. The segment's physical address identifies
    // the module info by file offset relative to DATA.PSP.
    sections parts [[from(image), where(size && matches(".*"))]];
    mark(elf); mark(base, image.code.v);
    u32be(0x7f454c46); u8(1); u8(1); u8(1); fill(9);
    u16le(2); u16le(image.machine); u32le(1); u32le(image.entry);
    u32le(52); u32le(directory - elf); u32le(image.flags);
    u16le(52); u16le(32); u16le(1); u16le(40);
    u16le(parts.count + 2); u16le(parts.count + 1);
    u32le(1); u32le(raw - elf); u32le(base); u32le(raw - elf + image.module.v - base);
    u32le(image.bss.v - base); u32le(image.bss.v + image.bss.size - base);
    u32le(7); u32le(4096);
    pad(elf + 4096); mark(raw);
    records(parts) {
        when(loaded) { pad(raw + address - base); contents(); }
    }
    pad(raw + image.bss.v - base);
    mark(strings); u8(0);
    records(parts) { mark(key, .p - strings); text(name); u8(0); }
    mark(shstr); text(".shstrtab\0"); mark(last);
    pad(elf + align(.p - elf, 4)); mark(directory); fill(40);
    records(parts) {
        u32le(key[index]); u32le(loaded ? 1 : 8);
        u32le(2 | writable | (executable ? 4 : 0));
        u32le(address); u32le(raw - elf + address - base); u32le(size);
        fill(8); u32le(align); u32le(0);
    }
    u32le(shstr - strings); u32le(3); fill(8);
    u32le(strings - elf); u32le(last - strings); fill(8); u32le(1); u32le(0);
    mark(end);
}

fold fnv1a64(u8) {
    state hash = 0xcbf29ce484222325;
    step { hash = (hash ^ word) * 0x100000001b3; }
    return hash;
}

format nro(title = "Cross", author = "", version = "1.0.0", assets = 0) [[pie]] {
    assert(image.machine == 183 && image.bits == 64 && !image.big_endian,
           "NRO requires little-endian AArch64 input");
    assert(image.code.v == 0xc0 && !(image.entry & 3) && image.entry >= image.code.v &&
           image.entry < image.rodata.v && image.entry < 0x8000000, "invalid NRO entry");
    assert(image.rodata.v < image.data.v && image.data.v < image.bss.v &&
           !((image.rodata.v | image.data.v | image.bss.v | image.bss.size) & 4095),
           "invalid NRO pages");
    mark(module, 0x80);
    u32le(0x14000000 | (image.entry >> 2)); u32le(module); text("HOMEBREW");
    text("NRO0"); u32le(0); u32le(image.bss.v); u32le(0);
    u32le(0); u32le(image.rodata.v);
    u32le(image.rodata.v); u32le(image.data.v - image.rodata.v);
    u32le(image.data.v); u32le(image.bss.v - image.data.v);
    u32le(image.bss.size); u32le(0);
    u64le(checksum(fnv1a64, 0, image.bss.v)); pad(0x70);
    u32le(image.dynstr.v); u32le(image.dynstr.size);
    u32le(image.dynsym.v); u32le(image.dynsym.size);
    text("MOD0"); u32le(_DYNAMIC - module);
    u32le(image.bss.v - module); u32le(image.bss.v + image.bss.size - module);
    fill(8); u32le(image.bss.v - module);
    pad(image.code.v);
    sections(image, "*.code", "*.rodata", "*.dynsym", "*.dynstr", "*.data");
    assert(.p == image.bss.v, "NRO file extent does not match the mapped data");

    when(assets || image.icon.size) {
        mark(aset); text("ASET"); u32le(0);
        u64le(image.icon.size ? 56 : 0); u64le(image.icon.size);
        u64le(nacp - aset); u64le(0x4000); fill(16);
        sections(image, "*.icon");
        mark(nacp); text(title); u8(0); pad(nacp + 0x200);
        text(author); u8(0); pad(nacp + 0x300);
        pad(nacp + 0x302c); u32le(1);
        pad(nacp + 0x3060); text(version); u8(0); pad(nacp + 0x3070);
        pad(nacp + 0x4000);
    }
}
