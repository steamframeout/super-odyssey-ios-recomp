// A ZIP archive written front to back (zipwrite.c): the IPA with the game code inside. ZIP64 where a size asks for it.
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct ZipOut ZipOut;
ZipOut *zip_create(const char *path);
// The file at `src` as `name` (deflated unless `store`); mode: its Unix permissions. progress (may be NULL): bytes read.
bool zip_add(ZipOut *z, const char *name, const char *src, unsigned mode, bool store, void (*progress)(uint64_t bytes));
bool zip_add_link(ZipOut *z, const char *name, const char *target);
bool zip_finish(ZipOut *z);  // frees it; false: something wasn't written (the file is removed)
