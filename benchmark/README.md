# Code-generation benchmarks

The [x86-64](x86_64/README.md), [AArch64](aarch64/README.md), and
[MIPS32](mips32/README.md) runners share the paired standalone Cross and C
templates under [x86_64/kernels](x86_64/kernels). Each harness describes its
target, compiler flags, and measurements.

The shared fixed-work inputs below start from the same seed on all targets.
The descriptors in [breadth_kernels.py](breadth_kernels.py) specify the round
counts and expected checksums. The x86-64 runner repeats whole invocations to
reach its timing interval. A bare-metal sample times one invocation.

| Kernel | Work in one round |
| --- | --- |
| `crc32_table` | Reflected CRC-32 over 4,096 bytes using a 256-entry table |
| `crc32_bitwise` | Reflected CRC-32 over 4,096 bytes using eight polynomial steps per byte |
| `adler32` | Two running sums over 4,096 bytes with a batch modulus |
| `fnv1a` | 32-bit FNV-1a over 4,096 bytes |
| `base64_encode` | Encode 1,538 bytes with final padding |
| `base64_decode` | Decode 2,052 characters with a reverse map and a padded final group |
| `utf8_decode` | Validate and decode mixed-width UTF-8 with malformed-byte recovery |
| `run_length` | Encode 2,048 bytes as count/value pairs |
| `lz_match` | Search a 64-byte window for matches of up to 16 bytes |
| `huffman_decode` | Read a packed 1 KiB bitstream using a six-symbol canonical code |
| `binary_heap` | Push and pop 512 keys through a binary min-heap |
| `hash_probe` | Insert 704 keys in a 1,024-slot table and probe hits and misses |
| `bst_lookup` | Insert 511 keys and look up 768 keys in an iterative binary search tree |
| `horspool` | Search 4,096 bytes using a nine-byte pattern and a byte-indexed skip table |
| `limb_add` | Add two 512-limb values with a carry chain |
| `limb_mul` | Multiply two 24-limb values with schoolbook partial products |
| `fir_q15` | Apply 16 signed fixed-point taps to 1,024 samples |
| `matmul_f32` | Multiply two 24-by-24 binary32 matrices |
| `csr_matvec` | Multiply a 256-row compressed sparse row matrix by a dense vector |

The results characterize these workloads at the declared inputs and targets.
