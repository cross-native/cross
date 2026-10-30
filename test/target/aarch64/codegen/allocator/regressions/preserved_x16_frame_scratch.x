// An ABI that preserves x16 (fz-keep) and a frame whose incoming stack
// arguments need the x16 frame scratch.
global u64 sink[4];
[[abi("fz-keep"), noinline]] global u64 keep_far(in u64 a1, in u64 a2, in u64 a3, in u64 a4,
        in u8 a5, in u8 a6) {
    u64 big[700];
    for (u32 i = 0u32; i < 700u32; ++i) big[i] = (u64)i * a1;
    sink[0] = big[a2 % 700u64];
    return a5 + a6;
}

global u64 fz_out[1];
global u64 fz_count = 1u64;
[[abi("aapcs64")]] global u64 frame_canary();
[[abi("aapcs64")]] global void fz_run() { fz_out[0] = frame_canary(); }
