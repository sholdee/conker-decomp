/* The owner checks of two message handlers that get the message address in an s32 (docs/building.md, "The 64-bit
   build"): beam_trailEmitterMessage (message 0x43) and effect_boneBurstMessage (message 0x3B). When the message
   actor is not the stored owner, each compares the owner IDs through a pointer to the parameter. At 64 bits the
   original form loads 8 bytes from the 4-byte parameter, and a nonzero stack word next to it makes a wrong address.
   On x86-64 each call fills the stack below it first, so the old form faults here at 64 bits. The 32-bit builds
   pass either way. */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "conker/beam.h"
#include "conker/effect.h"
#include "effects.h"

static void *destroyed;
static unsigned destroyCalls;
static const char *running = "start";

void effect_destroyObject(void *obj) {
    destroyed = obj;
    destroyCalls++;
}

void effect_handleTimedEffectOwnerEvent(s32 event, u8 eventType, Actor **owner, u8 *ownerId, void *obj) {
    (void)event;
    (void)eventType;
    (void)owner;
    (void)ownerId;
    (void)obj;
}

void effect_handleOwnerActorEvent(s32 event, u8 eventType, Actor **owner, u8 *ownerId, void *obj) {
    (void)event;
    (void)eventType;
    (void)owner;
    (void)ownerId;
    (void)obj;
}

static void onFault(int sig) {
    static const char text[] = ": the owner ID read faulted (an 8-byte read of the s32 message)\n";
    ssize_t written = write(2, running, strlen(running));

    written = write(2, text, sizeof(text) - 1);
    (void)sig;
    (void)written;
    _exit(1);
}

/* Statics: the test program is linked without PIE (port/CMakeLists.txt), so each address fits in an s32. */
static Actor actors[2];
static ActorTrailEmitter emitter;
static BurstEffect burst;
static ActorMsg message;

/* On x86-64 each call goes through a trampoline that writes 1 to each word of the 256 bytes below the stack pointer,
   then jumps to the handler. The handler starts with the same stack pointer, so the words next to its slot for the
   parameter are nonzero, and an 8-byte read of that slot gives an address above 4 GB. */
#if defined(__x86_64__) && defined(__ELF__)
#define DIRTY_CALL(name, target)                                                                                     \
    ".text\n.p2align 4\n.type " #name ", @function\n" #name ":\n"                                                    \
    "    lea -256(%rsp), %rax\n"                                                                                     \
    "1:  movl $1, (%rax)\n"                                                                                          \
    "    add $4, %rax\n"                                                                                             \
    "    cmp %rsp, %rax\n"                                                                                           \
    "    jne 1b\n"                                                                                                   \
    "    jmp " #target "\n"                                                                                          \
    ".size " #name ", . - " #name "\n"
__asm__(DIRTY_CALL(dirtyTrail, beam_trailEmitterMessage) DIRTY_CALL(dirtyBurst, effect_boneBurstMessage));
void dirtyTrail(ActorTrailEmitter *emitter, s32 data, u8 type);
void dirtyBurst(void *effect, s32 msg, u8 msgId);
#else
#define dirtyTrail beam_trailEmitterMessage
#define dirtyBurst effect_boneBurstMessage
#endif

static void sendTrail(u8 id) {
    dirtyTrail(&emitter, (s32)(size_t)&message, id);
}

static void sendBurst(u8 id) {
    dirtyBurst(&burst, (s32)(size_t)&message, id);
}

static int check(void *wanted, unsigned calls) {
    if (destroyCalls != calls || (calls != 0 && destroyed != wanted)) {
        fprintf(stderr, "%s: %u destroy calls of %p, expected %u of %p\n", running, destroyCalls, destroyed, calls,
                wanted);
        return 0;
    }
    return 1;
}

int main(void) {
    signal(SIGSEGV, onFault);
    signal(SIGBUS, onFault);
    if ((size_t)(u32)(size_t)&message != (size_t)&message) {
        fprintf(stderr, "message_owner_ids: the message address %p does not fit in 32 bits\n", (void *)&message);
        return 1;
    }
    memset(&message, 0, sizeof(message));
    message.ref.actor = &actors[1];

    emitter.link.actor = &actors[0];
    emitter.link.actorId = 7;
    burst.data.owner = &actors[0];
    burst.data.ownerId = 7;

    /* Another actor with the owner's ID: the handler destroys its object. */
    message.ref.uniqueId = 7;
    running = "trail, same ID";
    destroyCalls = 0;
    sendTrail(MSG_43);
    if (!check(&emitter.base.header, 1)) {
        return 1;
    }
    running = "burst, same ID";
    destroyCalls = 0;
    sendBurst(MSG_3B);
    if (!check(&burst, 1)) {
        return 1;
    }

    /* Another actor with another ID: the object stays. */
    message.ref.uniqueId = 8;
    running = "trail, other ID";
    destroyCalls = 0;
    sendTrail(MSG_43);
    if (!check(NULL, 0)) {
        return 1;
    }
    running = "burst, other ID";
    destroyCalls = 0;
    sendBurst(MSG_3B);
    if (!check(NULL, 0)) {
        return 1;
    }

    /* The owner itself: destroyed before any ID read. */
    message.ref.actor = &actors[0];
    running = "trail, owner";
    destroyCalls = 0;
    sendTrail(MSG_43);
    if (!check(&emitter.base.header, 1)) {
        return 1;
    }
    running = "burst, owner";
    destroyCalls = 0;
    sendBurst(MSG_3B);
    if (!check(&burst, 1)) {
        return 1;
    }
    return 0;
}
