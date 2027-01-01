/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Default AMD64 Windows executable layout.
 */
#ifndef PE_IMAGE_BASE
#ifdef PE_DLL
#define PE_IMAGE_BASE 0x180000000
#else
#define PE_IMAGE_BASE 0x140000000
#endif
#endif
#ifndef PE_SUBSYSTEM
#define PE_SUBSYSTEM 3
#endif
#ifndef PE_DYNAMIC_BASE
#define PE_DYNAMIC_BASE 1
#endif
#ifndef PE_HIGH_ENTROPY_VA
#define PE_HIGH_ENTROPY_VA 1
#endif
#ifndef PE_NX_COMPAT
#define PE_NX_COMPAT 1
#endif
#ifndef PE_STACK_RESERVE
#define PE_STACK_RESERVE 0x200000
#endif
#ifndef PE_STACK_COMMIT
#define PE_STACK_COMMIT 0x1000
#endif
#ifndef PE_HEAP_RESERVE
#define PE_HEAP_RESERVE 0x100000
#endif
#ifndef PE_HEAP_COMMIT
#define PE_HEAP_COMMIT 0x1000
#endif
#ifndef PE_MAJOR_OS_VERSION
#define PE_MAJOR_OS_VERSION 4
#endif
#ifndef PE_MINOR_OS_VERSION
#define PE_MINOR_OS_VERSION 0
#endif
#ifndef PE_MAJOR_SUBSYSTEM_VERSION
#define PE_MAJOR_SUBSYSTEM_VERSION 5
#endif
#ifndef PE_MINOR_SUBSYSTEM_VERSION
#define PE_MINOR_SUBSYSTEM_VERSION 2
#endif
#ifndef PE_TIMESTAMP
#define PE_TIMESTAMP 0
#endif

assert((PE_IMAGE_BASE & 0xffff) == 0, "PE image base must be 64 KiB aligned");
fixups imports [[from("app"), where(indirect)]];
image app [[format(pe, subsystem = PE_SUBSYSTEM, dynamic_base = PE_DYNAMIC_BASE,
                   high_entropy_va = PE_HIGH_ENTROPY_VA, nx_compat = PE_NX_COMPAT,
                   stack_reserve = PE_STACK_RESERVE, stack_commit = PE_STACK_COMMIT,
                   heap_reserve = PE_HEAP_RESERVE, heap_commit = PE_HEAP_COMMIT,
                   major_os_version = PE_MAJOR_OS_VERSION, minor_os_version = PE_MINOR_OS_VERSION,
                   major_subsystem_version = PE_MAJOR_SUBSYSTEM_VERSION,
                   minor_subsystem_version = PE_MINOR_SUBSYSTEM_VERSION, timestamp = PE_TIMESTAMP)]]
          (.v = PE_IMAGE_BASE + 0x1000) {
    [[name(".text"), align(0x1000)]] text {
        // References to the image base itself also move when rebased.
        global __ImageBase = . - 0x1000;
        KEEP(*:*(.init))
        *:*(.text) *:*(SORT(.text$*)) *:*(.text.* .gnu.linkonce.t.*)
        KEEP(*:*(.fini))
    };
    [[name(".data"), align(0x1000)]] data {
        global __data_start__ = .;
        *:*(.data .data2) *:*(SORT(.data$*)) *:*(.data.*)
        global __data_end__ = .;
    };
    [[name(".rdata"), align(0x1000), readonly]] rdata {
        KEEP(*:*(optional(source("_tls_used"))))
        *:*(.rdata .rodata) *:*(SORT(.rdata$*)) *:*(.rdata.* .rodata.*)
        . = align(., 8);
        global __CTOR_LIST__ = .;
        global ___CTOR_LIST__ = .;
        u64(-1);
        KEEP(*:*(.ctors .ctor)) KEEP(*:*(SORT(.ctors.*)))
        u64(0);
        global __DTOR_LIST__ = .;
        global ___DTOR_LIST__ = .;
        u64(-1);
        KEEP(*:*(.dtors .dtor)) KEEP(*:*(SORT(.dtors.*)))
        u64(0);
    };
    [[name(".rdata$R"), align(0x1000), readonly]] pseudo {
        global __RUNTIME_PSEUDO_RELOC_LIST__ = .;
        global ___RUNTIME_PSEUDO_RELOC_LIST__ = .;
        when(imports.count) {
            u32le(0); u32le(0); u32le(1);
            records(imports) {
                u32le(cell - __ImageBase); u32le(address - __ImageBase); u32le(width * 8);
            }
        }
        global __RUNTIME_PSEUDO_RELOC_LIST_END__ = .;
        global ___RUNTIME_PSEUDO_RELOC_LIST_END__ = .;
    };
    [[name(".pdata"), align(0x1000), sort_entries(12, read32(0))]] pdata { *:*(.pdata*) };
    [[name(".xdata"), align(0x1000)]] xdata { *:*(.xdata*) };
    [[name(".bss"), align(0x1000), noload]] bss {
        global __bss_start__ = .;
        *:*(.bss) *:*(SORT(.bss$*)) *:*(.bss.*) *:*(COMMON)
        global __bss_end__ = .;
    };
    [[name(".idata"), align(0x1000), keep, readonly]] idata {
        __pe_imports = .;
        SORT(*:*)(.idata$2) SORT(*:*)(.idata$3)
        fill(20);
        __pe_imports_end = .;
        . = align(., 8);
        SORT(*:*)(.idata$4)
        __pe_iat = .;
        SORT(*:*)(.idata$5)
        __pe_iat_end = .;
        SORT(*:*)(.idata$6) SORT(*:*)(.idata$7)
    };
    [[name(".CRT"), align(0x1000), keep, readonly]] crt {
        global ___crt_xc_start__ = .;
        *:*(SORT(.CRT$XC*))
        global ___crt_xc_end__ = .;
        global ___crt_xi_start__ = .;
        *:*(SORT(.CRT$XI*))
        global ___crt_xi_end__ = .;
        global ___crt_xl_start__ = .;
        *:*(SORT(.CRT$XL*))
        global ___crt_xp_start__ = .;
        *:*(SORT(.CRT$XP*))
        global ___crt_xp_end__ = .;
        global ___crt_xt_start__ = .;
        *:*(SORT(.CRT$XT*))
        global ___crt_xt_end__ = .;
        global ___crt_xd_start__ = .;
        *:*(SORT(.CRT$XD*))
        global ___crt_xd_end__ = .;
        *:*(SORT(.CRT$*)) *:*(.CRT)
    };
    [[name(".tls"), align(0x1000), keep]] tls {
        global ___tls_start__ = .;
        // SECREL offsets count from the start of the output section.
        *:*(optional(source("_tls_start")))
        *:*(.tls$AAA) *:*(.tls) *:*(.tls$)
        // Sort all remaining suffixes except the exact end marker ZZZ.
        *:*(SORT(.tls$? .tls$?? .tls$[!Z]* .tls$Z[!Z]* .tls$ZZ[!Z]* .tls$????*))
        *:*(.tls$ZZZ)
        global ___tls_end__ = .;
    };
}
