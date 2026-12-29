#ifndef _MAILBOX_H
#define _MAILBOX_H

#include <exec/types.h>
#include <exec/libraries.h>
#include <exec/semaphores.h>
#include <common/compiler.h>

#define MB_PRIORITY     119
/* The version comes from project() in CMakeLists.txt, which defines MB_VERSION and MB_REVISION: the id string, lib_Version and lib_Revision cannot differ.
   These are only for a build that does not go through CMake, keep them equal to project() */
#ifndef MB_VERSION
#define MB_VERSION      1
#endif

#ifndef MB_REVISION
#define MB_REVISION     3
#endif

struct MailboxBase {
    struct Library          mb_Node;
    struct ExecBase *       mb_ExecBase;
    struct SignalSemaphore  mb_Lock;
    APTR                    mb_TimerBase;
    APTR                    mb_MailBox;
    APTR                    mb_RequestBase;
    ULONG *                 mb_Request;
};

#define NUMBER_OF_FUNCTIONS 14
#define BASE_NEG_SIZE (NUMBER_OF_FUNCTIONS * 6)
#define BASE_POS_SIZE ((sizeof(struct MailboxBase)))

void mbox_send(ULONG channel, ULONG data, struct MailboxBase * Base);
ULONG mbox_recv(ULONG channel, struct MailboxBase * Base);
BOOL mbox_answered(ULONG response, const ULONG *FBReq);
BOOL mbox_answered_gpio(ULONG response, const ULONG *FBReq);

static inline ULONG LE32(ULONG x) { return __builtin_bswap32(x); }

static inline void wr32le(volatile ULONG *addr, ULONG value) {
    *addr = LE32(value);
    asm volatile("nop");
}

void kprintf(REGARG(const char * msg, "a0"), REGARG(void * args, "a1"));

#define bug(string, ...) \
    do { ULONG args[] = {0, __VA_ARGS__}; kprintf(string, &args[1]); } while(0)

VOID L_RawCommand(REGARG(ULONG * command, "a0"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_StringCommand(REGARG(STRPTR command, "a0"), REGARG(STRPTR reply, "a1"), REGARG(ULONG reply_capacity, "d0"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_GetClockRate(REGARG(ULONG clock_id, "d0"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_SetClockRate(REGARG(ULONG clock_id, "d0"), REGARG(ULONG speed, "d1"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_GetClockState(REGARG(ULONG clock_id, "d0"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_SetClockState(REGARG(ULONG clock_id, "d0"), REGARG(ULONG state, "d1"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_GetPowerState(REGARG(ULONG id, "d0"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_SetPowerState(REGARG(ULONG id, "d0"), REGARG(ULONG state, "d1"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_GetGPIOState(REGARG(ULONG gpio, "d0"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_SetGPIOState(REGARG(ULONG gpio, "d0"), REGARG(ULONG state, "d1"), REGARG(struct MailboxBase *MBBase, "a6"));
VOID L_ObtainLock(REGARG(struct MailboxBase *MBBase, "a6"));
VOID L_ReleaseLock(REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_GetMaxClockRate(REGARG(ULONG clock_id, "d0"), REGARG(struct MailboxBase *MBBase, "a6"));
ULONG L_GetConfiguredClockRate(REGARG(ULONG clock_id, "d0"), REGARG(struct MailboxBase *MBBase, "a6"));



#endif /* _MAILBOX_H */
