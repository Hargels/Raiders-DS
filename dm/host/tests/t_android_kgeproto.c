// The KGSL calls whose EPROTO means "done, and there was a GPU fault before" (vka_kgeproto.h), against the kernel's own argument layouts
#include <assert.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include "vka_kgeproto.h"
struct cmd { uint64_t flags, cmdlist; unsigned cmdsize, numcmds; uint64_t objlist; unsigned objsize, numobjs; uint64_t synclist; unsigned syncsize, numsyncs, context_id, timestamp; };
struct aux { uint64_t flags, cmdlist; uint32_t cmdsize, numcmds; uint64_t synclist; uint32_t syncsize, numsyncs, context_id, timestamp; };
struct wait { unsigned context_id, timestamp, timeout; };
struct rts { unsigned context_id, type, timestamp; };
int main(void) {
    assert(vkkg_eproto_ids((unsigned)_IOWR(0x09, 0x4A, struct cmd)) == offsetof(struct cmd, context_id) && offsetof(struct cmd, timestamp) == offsetof(struct cmd, context_id) + 4);
    assert(vkkg_eproto_ids((unsigned)_IOWR(0x09, 0x57, struct aux)) == offsetof(struct aux, context_id) && offsetof(struct aux, timestamp) == offsetof(struct aux, context_id) + 4);
    assert(vkkg_eproto_ids((unsigned)_IOW(0x09, 0x7, struct wait)) == VKKG_WAIT);
    assert(!vkkg_eproto_ids((unsigned)_IOWR(0x09, 0x16, struct rts)));
    return 0;
}
