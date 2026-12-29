/* shinobi.h: the game's own; there is no cache to flush through the console's uncached addresses. */
#ifndef MIYOO_SHINOBI_H
#define MIYOO_SHINOBI_H
#include_next <shinobi.h>
#undef syCacheICI
#undef syCacheInit
#define syCacheICI() ((void)0)
#define syCacheInit(form) ((void)0)
#endif
