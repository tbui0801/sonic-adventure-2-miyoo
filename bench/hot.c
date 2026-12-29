/* hot.c: a qemu plugin that counts instructions by block, for hot.sh. Counts from several threads may lose a few. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "qemu-plugin.h"
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
struct block { uint64_t at, runs; uint32_t n; struct block *next; };
static struct block *all;
static void ran(unsigned int cpu, void *p) { (void)cpu; ((struct block *)p)->runs++; }
static void translate(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
    struct block *b = calloc(1, sizeof *b);
    b->at = qemu_plugin_tb_vaddr(tb); b->n = (uint32_t)qemu_plugin_tb_n_insns(tb);
    do b->next = __atomic_load_n(&all, __ATOMIC_ACQUIRE); while (!__sync_bool_compare_and_swap(&all, b->next, b));
    qemu_plugin_register_vcpu_tb_exec_cb(tb, ran, QEMU_PLUGIN_CB_NO_REGS, b);
}
static void done(qemu_plugin_id_t id, void *p)
{
    FILE *f = fopen("/tmp/hot", "w");
    for (struct block *b = all; b; b = b->next) if (b->runs) fprintf(f, "%llx %llu\n", (unsigned long long)b->at, (unsigned long long)(b->runs * b->n));
    fclose(f);
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
    qemu_plugin_register_vcpu_tb_trans_cb(id, translate);
    qemu_plugin_register_atexit_cb(id, done, NULL);
    return 0;
}
