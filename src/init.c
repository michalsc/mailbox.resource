
#include <exec/types.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <proto/expansion.h>
#include <proto/devicetree.h>
#include <resources/devicetree.h>

#include <libraries/configregs.h>
#include <libraries/configvars.h>

#include <common/compiler.h>

#include "mailbox.h"

/* The buffer for requests, in bytes */
#define REQUEST_SIZE    (512 * 4)

extern UBYTE rom_end;
extern const char deviceName[];
extern const char deviceIdString[];

APTR Init(REGARG(struct ExecBase *SysBase, "a6"))
{
    struct MailboxBase *MailboxBase = NULL;
    struct ExpansionBase *ExpansionBase = NULL;
    struct CurrentBinding binding;

    APTR base_pointer = NULL;
    
    ExpansionBase = (struct ExpansionBase *)OpenLibrary("expansion.library", 0);
    GetCurrentBinding(&binding, sizeof(binding));

    base_pointer = AllocMem(BASE_NEG_SIZE + BASE_POS_SIZE, MEMF_PUBLIC | MEMF_CLEAR);

    bug("[mailbox] Init\n");

    if (base_pointer)
    {
        ULONG relFuncTable[NUMBER_OF_FUNCTIONS + 1];

        relFuncTable[0] = (ULONG)&L_RawCommand;
        relFuncTable[1] = (ULONG)&L_StringCommand;
        relFuncTable[2] = (ULONG)&L_GetClockRate;
        relFuncTable[3] = (ULONG)&L_SetClockRate;
        relFuncTable[4] = (ULONG)&L_GetClockState;
        relFuncTable[5] = (ULONG)&L_SetClockState;
        relFuncTable[6] = (ULONG)&L_GetPowerState;
        relFuncTable[7] = (ULONG)&L_SetPowerState;
        relFuncTable[8] = (ULONG)&L_GetGPIOState;
        relFuncTable[9] = (ULONG)&L_SetGPIOState;
        relFuncTable[10] = (ULONG)&L_ObtainLock;
        relFuncTable[11] = (ULONG)&L_ReleaseLock;
        relFuncTable[12] = (ULONG)&L_GetMaxClockRate;
        relFuncTable[13] = (ULONG)&L_GetConfiguredClockRate;
        relFuncTable[NUMBER_OF_FUNCTIONS] = (ULONG)-1;

        MailboxBase = (struct MailboxBase *)((UBYTE *)base_pointer + BASE_NEG_SIZE);
        MakeFunctions(MailboxBase, relFuncTable, 0);
        
        MailboxBase->mb_Node.lib_Node.ln_Type = NT_RESOURCE;
        MailboxBase->mb_Node.lib_Node.ln_Pri = 120;
        MailboxBase->mb_Node.lib_Node.ln_Name = (STRPTR)deviceName;

        MailboxBase->mb_Node.lib_NegSize = BASE_NEG_SIZE;
        MailboxBase->mb_Node.lib_PosSize = BASE_POS_SIZE;
        MailboxBase->mb_Node.lib_Version = MB_VERSION;
        MailboxBase->mb_Node.lib_Revision = MB_REVISION;
        MailboxBase->mb_Node.lib_IdString = (STRPTR)deviceIdString;

        MailboxBase->mb_RequestBase = AllocMem(REQUEST_SIZE, MEMF_FAST);
        MailboxBase->mb_Request = (ULONG *)(((ULONG)MailboxBase->mb_RequestBase + 127) & ~127);

        bug("[mailbox] Request buffer @ %08lx\n", (ULONG)MailboxBase->mb_Request);

        MailboxBase->mb_ExecBase = SysBase;

        InitSemaphore(&MailboxBase->mb_Lock);

        APTR DeviceTreeBase = OpenResource("devicetree.resource");

        /* The functions which translate addresses came with version 2 */
        if (MailboxBase->mb_RequestBase != NULL &&
            DeviceTreeBase != NULL && ((struct Library *)DeviceTreeBase)->lib_Version >= 2)
        {
            APTR mailbox = DT_FindKeyByCompatible(NULL, "brcm,bcm2835-mbox");
            struct DTDMARange range;

            /* On an error the address stays NULL */
            DT_GetRegAddress(mailbox, 0, &MailboxBase->mb_MailBox, NULL);
            DT_GetRegAddress(DT_FindKeyByCompatible(NULL, "brcm,bcm2835-system-timer"), 0, &MailboxBase->mb_TimerBase, NULL);

            bug("[mailbox] Pi system timer @ %08lx\n", (ULONG)MailboxBase->mb_TimerBase);
            bug("[mailbox] Pi mailbox @ %08lx\n", (ULONG)MailboxBase->mb_MailBox);

            /*
                Without the registers the resource would read from an unmapped address, do not register it. The same for a
                buffer that the firmware does not reach by DMA: on BCM2711 it reaches only the first GB. The offset of the
                range is not needed, it only chooses how VideoCore caches the memory.
            */
            if (MailboxBase->mb_MailBox == NULL || MailboxBase->mb_TimerBase == NULL ||
                DT_FindDMARange(mailbox, MailboxBase->mb_RequestBase, REQUEST_SIZE, 32, &range) != DTERR_OK)
            {
                bug("[mailbox] No registers, or the firmware does not reach the request buffer\n");

                FreeMem(MailboxBase->mb_RequestBase, REQUEST_SIZE);
                FreeMem(base_pointer, BASE_NEG_SIZE + BASE_POS_SIZE);
                CloseLibrary((struct Library*)ExpansionBase);

                return NULL;
            }

            SumLibrary((struct Library*)MailboxBase);
            AddResource(MailboxBase);

            binding.cb_ConfigDev->cd_Flags &= ~CDF_CONFIGME;
            binding.cb_ConfigDev->cd_Driver = MailboxBase;
        }
        else
        {
            if (MailboxBase->mb_RequestBase != NULL)
                FreeMem(MailboxBase->mb_RequestBase, REQUEST_SIZE);
            FreeMem(base_pointer, BASE_NEG_SIZE + BASE_POS_SIZE);
            MailboxBase = NULL;
        }
    }

    CloseLibrary((struct Library*)ExpansionBase);

    return MailboxBase;
}

struct PutCharData {
    int position;
    char buffer[256];
};

static void putch(REGARG(UBYTE data, "d0"), REGARG(struct PutCharData* chdata, "a3"))
{
    chdata->buffer[chdata->position++] = data;
    /*
        Emu68 prints the string up to its NUL. A full buffer is handed over one
        byte early and terminated, otherwise the output ran past the buffer into
        whatever followed it on the stack (garbage every 256 characters).
    */
    if (data == 0 || chdata->position == sizeof(chdata->buffer) - 1) {
        chdata->buffer[chdata->position] = 0;
        *(char**)0xbfff04 = chdata->buffer;
        chdata->position = 0;
    }

#if USE_RAWPUTCHAR
    asm volatile("move.l 4.w, a6; jsr -516(a6)"::"d"(data):"a6");
#endif
}

void kprintf(REGARG(const char * msg, "a0"), REGARG(void * args, "a1")) 
{
    struct ExecBase *SysBase = *(struct ExecBase **)4UL;
    struct PutCharData data;
    data.position = 0;
    RawDoFmt(msg, args, (APTR)putch, (APTR)&data);
}
