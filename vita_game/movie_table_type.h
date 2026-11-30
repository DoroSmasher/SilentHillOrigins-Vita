/* builder (2026-11-25): the movie table's type. The table itself (movie_table.c, generated from the player's image
 * by builder/make_movie_table.py through assets.py) is built on the player's PC; movie-port.c, which uses it, ships
 * prebuilt. The field layout must match make_movie_table.py's rows: hash, frames, audio_frames, name, path, audio. */
#ifndef SHO_MOVIE_TABLE_TYPE_H
#define SHO_MOVIE_TABLE_TYPE_H
#include <stdint.h>
struct sho_movie_asset { uint32_t hash, frames, audio_frames; const char *name, *path, *audio; };
extern const struct sho_movie_asset movie_assets[];
extern const unsigned sho_movie_asset_count;
#endif
