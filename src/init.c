
#include <exec/types.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <proto/expansion.h>
#include <proto/devicetree.h>

#include <libraries/configregs.h>
#include <libraries/configvars.h>

#include <common/compiler.h>

#include "mailbox.h"

extern UBYTE rom_end;
extern const char deviceName[];
extern const char deviceIdString[];

/*
    Some properties, like e.g. #size-cells, are not always available in a key, but in that case the properties
    should be searched for in the parent. The process repeats recursively until either root key is found
    or the property is found, whichever occurs first
*/
CONST_APTR GetPropValueRecursive(APTR key, CONST_STRPTR property, APTR DeviceTreeBase)
{
    do {
        /* Find the property first */
        APTR prop = DT_FindProperty(key, property);

        if (prop)
        {
            /* If property is found, get its value and exit */
            return DT_GetPropValue(prop);
        }
        
        /* Property was not found, go to the parent and repeat */
        key = DT_GetParent(key);
    } while (key);

    return NULL;
}

/*
    Return the m68k physical address of the VideoCore mailbox registers or NULL if it cannot be determined.

    1. Emu68 may export the address already translated for the m68k in the "mbox-reg" property (address and
       size, one cell each) of a node below /emu68. It is the only reliable source on the Pi 5 family, where the
       "ranges" of the soc node still hold the 64 bit CPU address of the peripherals and no m68k address.

    2. Otherwise take the "reg" of the node /aliases/mailbox points to and translate it with the "ranges" of the
       soc node it lives in. That node is not always called /soc (it is /soc@107c000000 on a CM5), therefore it
       is the parent of the mailbox node. The translation is refused if the CPU side of "ranges" does not fit
       into 32 bits, as the m68k could not address it anyway.
*/
static APTR FindMailbox(APTR DeviceTreeBase)
{
    APTR result = NULL;
    APTR key;

    /* Address provided by Emu68 */
    if ((key = DT_OpenKey("/emu68")) != NULL)
    {
        APTR child = NULL;

        while (result == NULL && (child = DT_GetChild(key, child)) != NULL)
        {
            APTR prop = DT_FindProperty(child, "mbox-reg");

            if (prop != NULL && DT_GetPropLen(prop) >= sizeof(ULONG))
            {
                const ULONG *reg = DT_GetPropValue(prop);

                if (reg != NULL && reg[0] != 0)
                    result = (APTR)reg[0];
            }
        }

        DT_CloseKey(key);
    }

    if (result != NULL)
        return result;

    /* VideoCore address of the mailbox, translated to the m68k physical address below */
    if ((key = DT_OpenKey("/aliases")) != NULL)
    {
        CONST_STRPTR mbox_alias = DT_GetPropValue(DT_FindProperty(key, "mailbox"));

        DT_CloseKey(key);

        if (mbox_alias != NULL && (key = DT_OpenKey(mbox_alias)) != NULL)
        {
            int address_cells = 1;
            int cpu_address_cells = 1;

            const ULONG *addr = GetPropValueRecursive(key, "#address-cells", DeviceTreeBase);
            const ULONG *cpu_addr = DT_GetPropValue(DT_FindProperty(DT_OpenKey("/"), "#address-cells"));
            const ULONG *reg = DT_GetPropValue(DT_FindProperty(key, "reg"));
            APTR soc = DT_GetParent(key);
            const ULONG *ranges = (soc != NULL) ? DT_GetPropValue(DT_FindProperty(soc, "ranges")) : NULL;

            if (addr != NULL)
                address_cells = *addr;

            if (cpu_addr != NULL)
                cpu_address_cells = *cpu_addr;

            if (reg != NULL && ranges != NULL)
            {
                /* ranges is <child-address parent-address size>: the VideoCore side first, then the CPU side */
                ULONG phys_vc4 = ranges[address_cells - 1];
                ULONG phys_cpu = ranges[address_cells + cpu_address_cells - 1];
                int i;
                BOOL fits = TRUE;

                /* Any non zero word above the lowest one of the CPU address is beyond 4 GB */
                for (i = 0; i < cpu_address_cells - 1; i++)
                {
                    if (ranges[address_cells + i] != 0)
                        fits = FALSE;
                }

                if (fits)
                    result = (APTR)(reg[address_cells - 1] - phys_vc4 + phys_cpu);
            }
        }
    }

    return result;
}

static APTR FindTimer(APTR DeviceTreeBase)
{
    APTR result = NULL;
    APTR key;

    /* VideoCore address of the mailbox, translated to the m68k physical address below */
    if ((key = DT_OpenKey("/__symbols__")) != NULL)
    {
        CONST_STRPTR timer_alias = DT_GetPropValue(DT_FindProperty(key, "system_timer"));

        DT_CloseKey(key);

        if (timer_alias != NULL && (key = DT_OpenKey(timer_alias)) != NULL)
        {
            int address_cells = 1;
            int cpu_address_cells = 1;

            const ULONG *addr = GetPropValueRecursive(key, "#address-cells", DeviceTreeBase);
            const ULONG *cpu_addr = DT_GetPropValue(DT_FindProperty(DT_OpenKey("/"), "#address-cells"));
            const ULONG *reg = DT_GetPropValue(DT_FindProperty(key, "reg"));
            APTR soc = DT_GetParent(key);
            const ULONG *ranges = (soc != NULL) ? DT_GetPropValue(DT_FindProperty(soc, "ranges")) : NULL;

            if (addr != NULL)
                address_cells = *addr;

            if (cpu_addr != NULL)
                cpu_address_cells = *cpu_addr;

            if (reg != NULL && ranges != NULL)
            {
                /* ranges is <child-address parent-address size>: the VideoCore side first, then the CPU side */
                ULONG phys_vc4 = ranges[address_cells - 1];
                ULONG phys_cpu = ranges[address_cells + cpu_address_cells - 1];
                int i;
                BOOL fits = TRUE;

                /* Any non zero word above the lowest one of the CPU address is beyond 4 GB */
                for (i = 0; i < cpu_address_cells - 1; i++)
                {
                    if (ranges[address_cells + i] != 0)
                        fits = FALSE;
                }

                if (fits)
                    result = (APTR)(reg[address_cells - 1] - phys_vc4 + phys_cpu);
            }
        }
    }

    return result;
}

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

        MailboxBase->mb_RequestBase = AllocMem(512*4, MEMF_FAST);
        MailboxBase->mb_Request = (ULONG *)(((ULONG)MailboxBase->mb_RequestBase + 127) & ~127);

        bug("[mailbox] Request buffer @ %08lx\n", (ULONG)MailboxBase->mb_Request);

        MailboxBase->mb_ExecBase = SysBase;

        InitSemaphore(&MailboxBase->mb_Lock);

        APTR DeviceTreeBase = OpenResource("devicetree.resource");

        if (DeviceTreeBase != NULL)
        {
            MailboxBase->mb_MailBox = FindMailbox(DeviceTreeBase);
            MailboxBase->mb_TimerBase = FindTimer(DeviceTreeBase);

            bug("[mailbox] Pi system timer @ %08lx\n", (ULONG)MailboxBase->mb_TimerBase);
            bug("[mailbox] Pi mailbox @ %08lx\n", (ULONG)MailboxBase->mb_MailBox);

            if (MailboxBase->mb_MailBox == NULL)
            {
                /* Without the mailbox registers the resource would read from an unmapped address, do not register it */
                FreeMem(MailboxBase->mb_RequestBase, 512*4);
                FreeMem(base_pointer, BASE_NEG_SIZE + BASE_POS_SIZE);
                CloseLibrary((struct Library*)ExpansionBase);

                return NULL;
            }

            if (MailboxBase->mb_TimerBase == NULL)
            {
                /* Without the mailbox registers the resource would read from an unmapped address, do not register it */
                FreeMem(MailboxBase->mb_RequestBase, 512*4);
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
