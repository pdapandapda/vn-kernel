#ifndef PATCH_H
#define PATCH_H

#include <stddef.h>

/* Patch-folder resource override.
   Files in <game>/patch/<name> take priority over the same-named resource
   in <game>/<name>; when no patch file exists the normal game file is used. */
void patch_init(const char *pac_path);
const char *patch_game_dir(void);
int patch_resolve(const char *name, char *out, size_t outsz);
int patch_config_source(char *out, size_t outsz);

#endif
