/* nj_km.h: the game's own, with the store queues taken away. The drawing loops then write the graphics chip's
 * list straight into memory, inside one 64 MB window (port/os/os.h), and port/os/pvr.c draws from it. */
#ifndef MIYOO_NJ_KM_H
#define MIYOO_NJ_KM_H
#include_next <nj_km.h>
#undef SQ_AREA
#undef SQ_MAP
#undef QACR0
#undef QACR1
extern unsigned sh_nowhere;
#define QACR0 sh_nowhere
#define QACR1 sh_nowhere
#define SQ_AREA 0x90000000
#define SQ_MAP(address) ((void)(address))
/* The models' point buffers are written through the queues too, so an address stays what it is: list or RAM. */
#undef SQ_ADDRESS
#define SQ_ADDRESS(address) ((Uint32 *)(address))
#endif
