// The NVENC encoder built against SDK 11.1, for drivers older than the current SDK
// (NVIDIA driver 471.41 and newer: Kepler cards like the GT 730 on their last driver,
// GTX 900/1000 on theirs, any card not updated recently). Same code as the current build.
#define DM_NVENC_COMPAT 1
#include "nvenc_encoder.cpp"
