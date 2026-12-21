#ifndef CFG_H
#define CFG_H

/* Parser for the UI/layout config trailer appended to srp.pac
   (shift-jis length-prefixed lines starting at [GAMESYSTEM]). */

int cfg_init(const char *srp_path);
const char *cfg_get(const char *section, const char *key);
int cfg_int(const char *section, const char *key, int def);
float cfg_float(const char *section, const char *key, float def);

/* enumerate entries of a section (for tables like TWB_*) */
int cfg_count(const char *section);
const char *cfg_key_at(const char *section, int idx);
const char *cfg_val_at(const char *section, int idx);

/* 0xRRGGBB -> components */
void cfg_color(const char *section, const char *key, unsigned def,
               unsigned char *r, unsigned char *g, unsigned char *b);

#endif
