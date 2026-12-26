/*
 * mach_host.c -- real Mach for Cheetah-on-Mac (the host test harness on Apple Silicon / 64-bit macOS).
 *
 * Several translated 10.0 processes (WindowServer, pbs, Dock, apps) talk to each other through REAL macOS Mach
 * ports. Guest port names are host port names. The guest builds messages big-endian with the 32-bit layout; this
 * file converts header and descriptors (OOL descriptors are 12 bytes in 32-bit, 16 on the host) and leaves message
 * bodies big-endian -- the other end is a translated process too. Kernel-originated notifications (ids 64-72)
 * get their body words swapped. The task/thread/host ports stay emulated in bridge_posix.c (fake names 0x7fxxxxxx);
 * mach_port_* requests to the task port (subsystem 3200) are carried out on the real port space here.
 * Bootstrap: the native cheetah-boot daemon (cheetah/host/cheetah-boot.c), found via launchd under
 * "com.tenlives.cheetah.bootstrap" (override with CHEETAH_BOOTSTRAP).
 */
#include "rt.h"
#include "rt_internal.h"
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <mach/mach_vm.h>
extern mach_port_t mach_reply_port(void);
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>

#define FAKE(p) (((p) & 0xff000000u) == 0x7f000000u)
#define MSGH_COMPLEX 0x80000000u

static mach_port_t boot_port, task_p, thread_p;
/* fork: Mach port names are not inherited (10.0 libc re-fetches its special ports in the child; so do we) */
static void forked_child(void) { boot_port = task_p = thread_p = MACH_PORT_NULL; }
uint32_t rt_host_bootstrap_port(void) {
    static int atfork; if (!atfork) { atfork = 1; pthread_atfork(0, 0, forked_child); }
    if (!boot_port) {
        const char *n = getenv("CHEETAH_BOOTSTRAP");
        if (bootstrap_look_up(bootstrap_port, n ? n : "com.tenlives.cheetah.bootstrap", &boot_port) != KERN_SUCCESS) {
            rt_log("[mach] no cheetah-boot daemon (start cheetah/host/cheetah-boot first)\n");
            boot_port = MACH_PORT_NULL;
        }
    }
    /* 10.0 code deallocates the bootstrap port more often than it got it from the kernel (libc keeps it forever):
     * keep a deep pool of user references so it never dies */
    if (boot_port) {
        mach_port_urefs_t r = 0;
        mach_port_get_refs(mach_task_self(), boot_port, MACH_PORT_RIGHT_SEND, &r);
        if (r < 1000) mach_port_mod_refs(mach_task_self(), boot_port, MACH_PORT_RIGHT_SEND, 10000);
    }
    return boot_port;
}

/* the emulated task/thread ports, sent to another process (ATS keeps clients' task ports to notice their death):
 * a real per-process port stands in for each, so dead-name notifications still work */
static void *task_server(void *);
static mach_port_t stand_in(uint32_t fake) {
    mach_port_t *p = fake == 0x7f000203u ? &thread_p : &task_p;
    if (!*p) {
        mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, p);
        mach_port_insert_right(mach_task_self(), *p, *p, MACH_MSG_TYPE_MAKE_SEND);
        if (p == &task_p) { pthread_t t; pthread_create(&t, 0, task_server, (void *)(uintptr_t)task_p); pthread_detach(t); }
    }
    return *p;
}

uint32_t rt_host_reply_port(void) { return mach_reply_port(); }

static __thread uint8_t *hbuf; static __thread size_t hcap;
static uint8_t *hb(size_t need) {
    if (need > hcap) { free(hbuf); hcap = need + 4096; hbuf = malloc(hcap); }
    return hbuf;
}

/* guest (BE, 32-bit layout) -> host message; returns host size */
static size_t to_host(uint32_t msg, uint32_t size, uint8_t *h) {
    uint32_t bits = L32(msg), nd = 0, gp = msg + 24;
    mach_msg_header_t *hh = (mach_msg_header_t *)h;
    hh->msgh_bits = bits; hh->msgh_remote_port = L32(msg + 8); hh->msgh_local_port = L32(msg + 12);
    hh->msgh_voucher_port = 0; hh->msgh_id = (mach_msg_id_t)L32(msg + 20);
    uint8_t *hp = h + sizeof(mach_msg_header_t);
    if (bits & MSGH_COMPLEX) {
        nd = L32(gp); *(uint32_t *)hp = nd; hp += 4; gp += 4;
        for (uint32_t i = 0; i < nd; i++) {
            uint32_t w0 = L32(gp), w1 = L32(gp + 4), w2 = L32(gp + 8);
            /* 32-bit layouts (xnu-124 message.h, big-endian bitfields in the last word):
             * port {name, pad, [pad2:16 disp:8 type:8]}; OOL {addr, size, [dealloc:8 copy:8 pad:8 type:8]};
             * OOL ports {addr, count, [dealloc:8 copy:8 disp:8 type:8]} */
            uint32_t type = w2 & 0xff;
            if (type == MACH_MSG_PORT_DESCRIPTOR) {
                mach_msg_port_descriptor_t *d = (mach_msg_port_descriptor_t *)hp;
                d->name = w0; d->pad1 = 0; d->pad2 = 0; d->disposition = (w2 >> 8) & 0xff; d->type = MACH_MSG_PORT_DESCRIPTOR;
                if (FAKE(w0)) {
                    if (w0 == 0x7f000103u || w0 == 0x7f000203u) { d->name = stand_in(w0); d->disposition = MACH_MSG_TYPE_COPY_SEND; }
                    else { rt_log("[mach] dropping emulated port %08x from a message\n", w0); d->name = MACH_PORT_NULL; }
                }
                hp += sizeof *d;
            } else if (type == MACH_MSG_OOL_PORTS_DESCRIPTOR) {
                mach_msg_ool_ports_descriptor_t *d = (mach_msg_ool_ports_descriptor_t *)hp;
                mach_port_t *names = 0;
                if (w0 && w1) {		/* names are big-endian in guest memory: native copy, freed by the kernel */
                    vm_allocate(mach_task_self(), (vm_address_t *)&names, w1 * 4, VM_FLAGS_ANYWHERE);
                    for (uint32_t k = 0; k < w1; k++) names[k] = L32(w0 + 4 * k);
                }
                d->address = names; d->count = w1; d->deallocate = names != 0; d->copy = MACH_MSG_VIRTUAL_COPY;
                d->disposition = (w2 >> 8) & 0xff; d->type = MACH_MSG_OOL_PORTS_DESCRIPTOR;
                hp += sizeof *d;
            } else {			/* OOL memory: guest memory stays in the guest window (sent as a virtual copy) */
                mach_msg_ool_descriptor_t *d = (mach_msg_ool_descriptor_t *)hp;
                d->address = w0 ? (void *)HP(w0) : 0; d->deallocate = 0;
                d->pad1 = 0; d->type = type ? type : MACH_MSG_OOL_DESCRIPTOR; d->size = w1;
                d->copy = MACH_MSG_VIRTUAL_COPY;
                hp += sizeof *d;
                if ((w2 >> 24) && w0 && w1) rt_guest_vm_deallocate(w0, w1);	/* dealloc: the guest gives it up */
            }
            gp += 12;
        }
    }
    uint32_t body = size > (gp - msg) ? size - (gp - msg) : 0;	/* the rest stays big-endian */
    memcpy(hp, HP(gp), body); hp += body;
    hh->msgh_size = (mach_msg_size_t)(hp - h);
    return hp - h;
}

/* host message -> guest buffer (BE, 32-bit layout); OOL data is copied into guest memory */
static uint32_t to_guest(uint8_t *h, uint32_t msg, uint32_t cap) {
    mach_msg_header_t *hh = (mach_msg_header_t *)h;
    uint32_t bits = hh->msgh_bits, gp = msg + 24, nd = 0;
    uint8_t *hp = h + sizeof(mach_msg_header_t), *end = h + hh->msgh_size;
    int kern = hh->msgh_id >= 64 && hh->msgh_id <= 72;		/* kernel notifications: native body words */
    if (bits & MSGH_COMPLEX) {
        nd = *(uint32_t *)hp; hp += 4; S32(gp, nd); gp += 4;
        for (uint32_t i = 0; i < nd; i++) {
            mach_msg_type_descriptor_t *t = (mach_msg_type_descriptor_t *)hp;
            if (t->type == MACH_MSG_PORT_DESCRIPTOR) {
                mach_msg_port_descriptor_t *d = (mach_msg_port_descriptor_t *)hp;
                S32(gp, d->name); S32(gp + 4, 0); S32(gp + 8, ((uint32_t)d->disposition << 8) | d->type);
                hp += sizeof *d; gp += 12;
            } else if (t->type == MACH_MSG_OOL_PORTS_DESCRIPTOR) {
                mach_msg_ool_ports_descriptor_t *d = (mach_msg_ool_ports_descriptor_t *)hp;
                uint32_t ga = 0; int err = 0;
                if (d->address && d->count) {
                    ga = rt_guest_vm_allocate(d->count * 4, 0, 1, &err);
                    if (!err) for (uint32_t k = 0; k < d->count; k++) S32(ga + 4 * k, ((mach_port_t *)d->address)[k]); else ga = 0;
                    vm_deallocate(mach_task_self(), (vm_address_t)d->address, d->count * sizeof(mach_port_t));
                }
                S32(gp, ga); S32(gp + 4, d->count); S32(gp + 8, (1u << 24) | ((uint32_t)d->disposition << 8) | d->type);
                hp += sizeof *d; gp += 12;
            } else {
                mach_msg_ool_descriptor_t *d = (mach_msg_ool_descriptor_t *)hp;
                uint32_t ga = 0; int err = 0;
                if (d->address && d->size) {
                    uint32_t hsize = (d->size + 0x3fff) & ~0x3fffu;
                    ga = rt_guest_vm_allocate(hsize, 0, 1, &err);
                    if (err) ga = 0;
                    else if (!((uintptr_t)d->address & 0x3fff) && d->size >= 0x4000) {	/* big: remap, no copy */
                        mach_vm_address_t dst = (mach_vm_address_t)(uintptr_t)HP(ga); vm_prot_t cur, max;
                        if (mach_vm_remap(mach_task_self(), &dst, hsize, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
                                          (mach_vm_address_t)(uintptr_t)d->address, FALSE, &cur, &max, VM_INHERIT_NONE) != KERN_SUCCESS)
                            memcpy(HP(ga), d->address, d->size);
                    } else memcpy(HP(ga), d->address, d->size);
                    vm_deallocate(mach_task_self(), (vm_address_t)d->address, d->size);
                }
                S32(gp, ga); S32(gp + 4, d->size); S32(gp + 8, (1u << 24) | ((uint32_t)d->copy << 16) | d->type);	/* the receiver owns it */
                hp += sizeof *d; gp += 12;
            }
        }
    }
    uint32_t body = (uint32_t)(end - hp);
    if (gp - msg + body > cap) body = cap > gp - msg ? cap - (gp - msg) : 0;
    memcpy(HP(gp), hp, body);
    if (kern) for (uint32_t k = 0; k + 4 <= body; k += 4) S32(gp + k, *(uint32_t *)(hp + k));	/* NDR + names */
    uint32_t gsize = (gp - msg) + body;
    S32(msg, bits); S32(msg + 4, gsize); S32(msg + 8, hh->msgh_remote_port); S32(msg + 12, hh->msgh_local_port);
    S32(msg + 16, 0); S32(msg + 20, (uint32_t)hh->msgh_id);
    if (gsize + 8 <= cap) { S32(msg + gsize, 0); S32(msg + gsize + 4, 8); }	/* minimal trailer */
    return gsize;
}

/* mach_port_* requests on the task port (xnu-124 mach_port.defs, subsystem 3200), on the real port space */
static int port_op(uint32_t msg, uint32_t id, uint32_t reply) {
    uint32_t b = msg + 32;		/* after header + NDR */
    mach_port_t me = mach_task_self(), name = L32(b);
    kern_return_t kr; uint32_t ex[4]; int n = 0;
    switch (id) {
    case 3204: { mach_port_t p = 0; kr = mach_port_allocate(me, L32(b), &p); ex[n++] = p; break; }	/* allocate(right) */
    case 3205: kr = mach_port_destroy(me, name); break;
    case 3206: kr = mach_port_deallocate(me, name); break;
    case 3207: { mach_port_urefs_t r = 0; kr = mach_port_get_refs(me, name, L32(b + 4), &r); ex[n++] = r; break; }
    case 3208: kr = mach_port_mod_refs(me, name, L32(b + 4), (int32_t)L32(b + 8)); break;
    case 3201: { mach_port_type_t t = 0; kr = mach_port_type(me, name, &t); ex[n++] = t; break; }
    case 3210: kr = mach_port_set_mscount(me, name, L32(b + 4)); break;
    case 3212: kr = mach_port_move_member(me, name, L32(b + 4)); break;
    case 3203: kr = mach_port_allocate_name(me, L32(b), L32(b + 4)); break;
    case 3216: kr = mach_port_set_seqno(me, name, L32(b + 4)); break;
    case 3218: kr = KERN_SUCCESS; break;			/* set_attributes (queue limits): accept */
    default: return 0;
    }
    S32(msg, 18); S32(msg + 4, 36 + 4 * n); S32(msg + 8, 0); S32(msg + 12, reply); S32(msg + 16, 0); S32(msg + 20, id + 100);
    memset(HP(msg + 24), 0, 8); S32(msg + 32, (uint32_t)kr);
    for (int i = 0; i < n; i++) S32(msg + 36 + 4 * i, ex[i]);
    return 1;
}

/* complex requests to the task port that carry ports: insert_right (3214), request_notification (3213) */
static int port_op_complex(uint32_t msg, uint32_t id, uint32_t reply) {
    mach_port_t me = mach_task_self();
    if (id == 3214) {	/* insert_right(task, name, poly) -- descriptor holds the right */
        uint32_t right = L32(msg + 28), disp = (L32(msg + 36) >> 8) & 0xff, name = L32(msg + 48);
        kern_return_t kr = mach_port_insert_right(me, name, right, disp);
        S32(msg, 18); S32(msg + 4, 36); S32(msg + 8, 0); S32(msg + 12, reply); S32(msg + 16, 0); S32(msg + 20, id + 100);
        memset(HP(msg + 24), 0, 8); S32(msg + 32, (uint32_t)kr);
        return 1;
    }
    if (id == 3213) {	/* request_notification(task, name, msgid, sync, notify) -> previous */
        uint32_t notify = L32(msg + 28), disp = (L32(msg + 36) >> 8) & 0xff, b = msg + 48;
        mach_port_t prev = MACH_PORT_NULL;
        kern_return_t kr = mach_port_request_notification(me, L32(b), (mach_msg_id_t)L32(b + 4), L32(b + 8), notify, disp, &prev);
        if (kr) {
            S32(msg, 18); S32(msg + 4, 36); S32(msg + 8, 0); S32(msg + 12, reply); S32(msg + 16, 0); S32(msg + 20, id + 100);
            memset(HP(msg + 24), 0, 8); S32(msg + 32, (uint32_t)kr);
            return 1;
        }
        S32(msg, MSGH_COMPLEX | 18); S32(msg + 4, 40); S32(msg + 8, 0); S32(msg + 12, reply); S32(msg + 16, 0); S32(msg + 20, id + 100);
        S32(msg + 24, 1); S32(msg + 28, prev); S32(msg + 32, 0); S32(msg + 36, (18u << 8) | 0);	/* MOVE_SEND_ONCE */
        return 1;
    }
    return 0;
}

/* shared memory between translated processes (ATS font cache, window backing store):
 * mach_make_memory_entry_64 (3825) and vm_map_64 (3826) / vm_map (3812) with a real memory entry */
static void simple_reply(uint32_t msg, uint32_t reply, uint32_t id, kern_return_t kr, int n, const uint32_t *ex) {
    S32(msg, 18); S32(msg + 4, 36 + 4 * n); S32(msg + 8, 0); S32(msg + 12, reply); S32(msg + 16, 0); S32(msg + 20, id + 100);
    memset(HP(msg + 24), 0, 8); S32(msg + 32, (uint32_t)kr);
    for (int i = 0; i < n; i++) S32(msg + 36 + 4 * i, ex[i]);
}
static int mem_op(uint32_t msg, uint32_t id, uint32_t reply) {
    mach_port_t me = mach_task_self();
    if (id == 3825) {	/* {desc parent} NDR size64 offset64 perm -> {desc handle} NDR size64 */
        mach_port_t parent = L32(msg + 28); uint32_t q = msg + 48;
        uint64_t size = L64(q), off = L64(q + 8); uint32_t perm = L32(q + 16);
        uint64_t hoff = parent ? off : (uint64_t)(uintptr_t)HP((uint32_t)off);
        uint64_t base = hoff & ~(uint64_t)0x3fff, hsize = ((hoff + size + 0x3fff) & ~(uint64_t)0x3fff) - base;
        memory_object_size_t ms = hsize; mach_port_t h = MACH_PORT_NULL;
        kern_return_t kr = mach_make_memory_entry_64(me, &ms, base, perm, &h, parent);
        if (rt_trace) rt_log("[mach] memory entry off=%llx size=%llx -> %x kr=%d\n", (unsigned long long)off, (unsigned long long)size, h, kr);
        if (kr) { simple_reply(msg, reply, id, kr, 0, 0); return 1; }
        S32(msg, MSGH_COMPLEX | 18); S32(msg + 4, 48); S32(msg + 8, 0); S32(msg + 12, reply); S32(msg + 16, 0); S32(msg + 20, id + 100);
        S32(msg + 24, 1); S32(msg + 28, h); S32(msg + 32, 0); S32(msg + 36, (17u << 8) | 0);	/* MOVE_SEND */
        memset(HP(msg + 40), 0, 8); S32(msg + 48, (uint32_t)(size >> 32)); S32(msg + 52, (uint32_t)size);
        return 1;
    }
    if (id == 3826 || id == 3812) {	/* {desc obj} NDR addr size mask flags offset(64|32) copy cur max inh */
        mach_port_t obj = L32(msg + 28); uint32_t q = msg + 48;
        if (!obj) return 0;			/* anonymous: the in-process allocator answers */
        uint32_t addr = L32(q), size = L32(q + 4), flags = L32(q + 12);
        uint64_t off; uint32_t r = q + 16;
        if (id == 3826) { off = L64(r); r += 8; } else { off = L32(r); r += 4; }
        uint32_t copy = L32(r), cur = L32(r + 4), max = L32(r + 8), inh = L32(r + 12);
        uint32_t hsize = (size + 0x3fff) & ~0x3fffu; int err = 0;
        uint32_t g = rt_guest_vm_allocate(hsize, addr, flags & 1, &err);
        if (err || (g & 0x3fff)) { simple_reply(msg, reply, id, err ? err : 4, 0, 0); return 1; }
        mach_vm_address_t ha = (mach_vm_address_t)(uintptr_t)HP(g);
        kern_return_t kr = mach_vm_map(me, &ha, hsize, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, obj, off, copy, cur, max, inh);
        if (rt_trace) rt_log("[mach] vm_map obj=%x off=%llx size=%x -> %08x kr=%d\n", obj, (unsigned long long)off, size, g, kr);
        uint32_t ex[1] = {g};
        simple_reply(msg, reply, id, kr, kr ? 0 : 1, ex);
        return 1;
    }
    return 0;
}

/* returns 1 when handled here (r = mach_msg result), 0 to let the in-process kernel emulation answer */
int rt_host_mach_msg(uint32_t msg, uint32_t option, uint32_t send_size, uint32_t rcv_size, uint32_t rcv_name, uint32_t timeout, uint32_t *r) {
    int send = option & MACH_SEND_MSG, rcv = option & MACH_RCV_MSG;
    if (send) {
        uint32_t remote = L32(msg + 8), id = L32(msg + 20), reply = L32(msg + 12);
        if (FAKE(remote)) {
            if (remote == 0x7f000103u && id >= 3200 && id < 3300) {	/* the task port: mach_port_* on real ports */
                int done = (L32(msg) & MSGH_COMPLEX) ? port_op_complex(msg, id, reply) : port_op(msg, id, reply);
                if (done) { *r = 0; return 1; }
            }
            if (remote == 0x7f000103u && (id == 3825 || id == 3826 || id == 3812) && mem_op(msg, id, reply)) { *r = 0; return 1; }
            return 0;
        }
    } else if (rcv && FAKE(rcv_name)) return 0;
    if (rt_trace) rt_log("[mach] real %s%s remote=%x id=%u rcv=%x timeout=%u\n", send ? "send" : "", rcv ? "+rcv" : "",
                         send ? L32(msg + 8) : 0, send ? L32(msg + 20) : 0, rcv ? rcv_name : 0,
                         (option & (MACH_SEND_TIMEOUT | MACH_RCV_TIMEOUT)) ? timeout : 0xffffffffu);
    uint8_t *h = hb((size_t)(send_size > rcv_size ? send_size : rcv_size) * 2 + 1024);
    mach_msg_size_t hs = 0;
    if (send) hs = (mach_msg_size_t)to_host(msg, send_size, h);
    mach_msg_size_t hrcv = rcv ? (mach_msg_size_t)(rcv_size * 2 + 256) : 0;
    kern_return_t kr = mach_msg((mach_msg_header_t *)h, (mach_msg_option_t)option, hs, hrcv, rcv_name,
                                (mach_msg_timeout_t)(option & (MACH_SEND_TIMEOUT | MACH_RCV_TIMEOUT) ? timeout : 0),
                                MACH_PORT_NULL);
    if (kr == KERN_SUCCESS && rcv) to_guest(h, msg, rcv_size);
    if (rt_trace) rt_log("[mach]   -> kr=%x%s id=%u\n", kr, rcv ? " got" : "", rcv && !kr ? L32(msg + 20) : 0);
    if (rt_trace && send && kr && kr != MACH_RCV_TIMED_OUT) {
        rt_log("[mach]   failed send, guest words:");
        for (uint32_t i = 0; i < 16 && i * 4 < send_size; i++) rt_log(" %08x", L32(msg + 4 * i));
        rt_log("\n");
    }
    *r = (uint32_t)kr;
    return 1;
}

/* The stand-in task port is live: other translated processes (ATSServer) send it vm_map_64 / vm_allocate /
 * vm_deallocate ... to place memory in this process. Requests are carried out on this process's guest window by
 * the same code that answers its own calls on the emulated task port. */
uint32_t rt_task_port_request(uint32_t msg, uint32_t size);	/* bridge_posix.c */
static size_t to_host(uint32_t msg, uint32_t size, uint8_t *h);
static uint32_t to_guest(uint8_t *h, uint32_t msg, uint32_t cap);
static void *task_server(void *arg) {
    mach_port_t port = (mach_port_t)(uintptr_t)arg;
    static uint8_t in[16384], out[16384];
    int err = 0;
    uint32_t g = rt_guest_vm_allocate(0x8000, 0, 1, &err);
    if (err) return 0;
    for (;;) {
        mach_msg_header_t *h = (mach_msg_header_t *)in;
        if (mach_msg(h, MACH_RCV_MSG, 0, sizeof in, port, 0, 0) != KERN_SUCCESS) continue;
        mach_port_t reply = h->msgh_remote_port; mach_msg_id_t id = h->msgh_id;
        uint32_t gs = to_guest(in, g, 0x4000);
        S32(g + 8, 0x7f000103u); S32(g + 12, reply);		/* as if sent by this process to its task port */
        rt_task_port_request(g, gs);
        if (rt_trace) rt_log("[mach] task port request %d from another process -> kr=%d\n", id, (int)L32(g + 32));
        if (!reply) continue;
        S32(g + 8, reply); S32(g + 12, 0);
        size_t hs = to_host(g, L32(g + 4), out);
        mach_msg_header_t *o = (mach_msg_header_t *)out;
        o->msgh_bits = (o->msgh_bits & MACH_MSGH_BITS_COMPLEX) | MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND_ONCE, 0);
        mach_msg(o, MACH_SEND_MSG, (mach_msg_size_t)hs, 0, 0, 0, 0);
    }
    return 0;
}

/* semaphores for guest threads: real Mach semaphores (op 100 create, 101 destroy, 33-39 the traps) */
int rt_hsem(int op, uint32_t sem, uint32_t v, const uint32_t *x, uint32_t *out) {
    mach_port_t me = mach_task_self();
    switch (op) {
    case 100: { semaphore_t s = 0; kern_return_t kr = semaphore_create(me, &s, (int)sem, (int)v); if (out) *out = s; return kr; }
    case 101: return semaphore_destroy(me, sem);
    case 33: return semaphore_signal(sem);
    case 34: return semaphore_signal_all(sem);
    case 35: return semaphore_signal_thread(sem, MACH_PORT_NULL);
    case 36: return semaphore_wait(sem);
    case 37: return semaphore_wait_signal(sem, x[0]);
    case 38: { mach_timespec_t ts = { x[0], (clock_res_t)x[1] }; return semaphore_timedwait(sem, ts); }
    case 39: { mach_timespec_t ts = { x[1], (clock_res_t)x[2] }; return semaphore_timedwait_signal(sem, x[0], ts); }
    }
    return KERN_INVALID_ARGUMENT;
}
