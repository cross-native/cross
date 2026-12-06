"""Fixed inputs for the additional shared benchmark kernels."""

from dataclasses import dataclass


@dataclass(frozen=True)
class BreadthKernel:
    name: str
    category: str
    unit: str
    rounds: int
    checksum: int
    requires: tuple[str, ...] = ()


BREADTH_KERNELS = (
    BreadthKernel("crc32_table", "checksums", "checksums", 32, 0x8ffc5c46),
    BreadthKernel("crc32_bitwise", "checksums", "checksums", 12, 0x5b48c6fe),
    BreadthKernel("adler32", "checksums", "checksums", 32, 0x2fa309b4),
    BreadthKernel("fnv1a", "checksums", "checksums", 32, 0x29c83fc5),
    BreadthKernel("base64_encode", "codecs", "base64", 64, 0xc23c0ea6),
    BreadthKernel("base64_decode", "codecs", "base64", 64, 0xa711fbf8),
    BreadthKernel("utf8_decode", "codecs", "codecs", 32, 0x404326f7d8),
    BreadthKernel("run_length", "codecs", "codecs", 64, 0x4bec7e6),
    BreadthKernel("lz_match", "codecs", "codecs", 16, 0x78d35bcd),
    BreadthKernel("huffman_decode", "codecs", "codecs", 16, 0xf5c9d88d),
    BreadthKernel("binary_heap", "indexed-data", "structures", 16, 0xed58d9d6),
    BreadthKernel("hash_probe", "indexed-data", "structures", 16, 0x9452fd3c),
    BreadthKernel("bst_lookup", "indexed-data", "structures", 16, 0x51e2c83c),
    BreadthKernel("horspool", "indexed-data", "structures", 32, 0xc8e1e400),
    BreadthKernel("limb_add", "numeric", "numeric", 128, 0xbd1f6d6d),
    BreadthKernel("limb_mul", "numeric", "numeric", 128, 0x6c55cccc),
    BreadthKernel("fir_q15", "numeric", "numeric", 16, 0x367b52af),
    BreadthKernel("matmul_f32", "numeric", "numeric", 16, 0x10fe1474, ("float",)),
    BreadthKernel("csr_matvec", "numeric", "numeric", 64, 0xee434478),
)
