#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Checks if an external HD movie (movies_hd/<stem>_jp.mp4 or movies_hd/<stem>.mp4)
// exists for the given PS1 .STR path (e.g. "MOVIE/S00.STR" or "MOVIE/OP.STR").
// Returns 1 if an external HD movie was found and launched, 0 to use built-in .STR.
int tapc_hd_fmv_try_play(const char* psx_str_path, int prefer_jp);

#ifdef __cplusplus
}
#endif
