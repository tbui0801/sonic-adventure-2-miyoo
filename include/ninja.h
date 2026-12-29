/* ninja.h: the game's own. Its plain build leaves out SH4ZAM's helpers, which the game's C calls all the same. */
#ifndef MIYOO_NINJA_H
#define MIYOO_NINJA_H
#include <zam.h>
#include_next <ninja.h>
#ifndef DREAMCAST
ZAM_INLINE shz_vec3_t zam_load_vec3(const NJS_POINT3 *p) { return shz_vec3_init(p->x, p->y, p->z); }
ZAM_INLINE void zam_store_vec3(NJS_POINT3 *p, shz_vec3_t v) { p->x = v.x; p->y = v.y; p->z = v.z; }
#endif
#endif
