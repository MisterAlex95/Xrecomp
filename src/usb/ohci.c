/*
 * ohci.c -- OHCI 1.0a host controller registers for the MCPX.
 *
 * See ohci.h for what this is and is not. The short version: enough for a
 * title's own USB driver to find a controller and a populated root hub port,
 * plus a trace of every register access, because what the driver does after
 * that decides how the rest gets built.
 */
#include "ohci.h"
#include "../platform/mmio_decode.h"
#include "../platform/mmio_decode_a64.h"
#include "../platform/mmio_decode_x86_64.h"
#include "../kernel/xbox_memory_layout.h"
#include "../kernel/kernel.h"
#include "usb_gamepad.h"
#include "usb_hotplug.h"
#include "../platform/host_time.h"
#include "../platform/host_trap.h"
#include "../input/xinput_xbox.h"   /* xbox_InputSetState: rumble */
#include "../kernel/xbox_dev_state.h"  /* save states (XBA-248) */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

/* Where the registers can be trapped. They are answered by faulting on the
 * aperture and decoding the instruction that touched it: the x86-64 decoder
 * under a Win32 VEH, or one POSIX decoder per arch under a SIGBUS/SIGSEGV
 * handler (A64 on arm64, x86-64 on Linux). A host with neither leaves the
 * model off (see xbox_OhciInit). */
#if defined(_WIN32)
#  define OHCI_TRAP_WIN32 1
#elif defined(__aarch64__) || (defined(__x86_64__) && defined(__linux__))
#  define OHCI_TRAP_POSIX 1
#endif

#if defined(__aarch64__)
#define MMIO_CTX_PC(uc) A64_CTX_PC(uc)
#endif

/* The runtime maps guest memory at a fixed host offset. */
extern ptrdiff_t xbox_GetMemoryOffset(void);

/* Calling the title's interrupt service routine.
 *
 * A recompiled function reads its arguments off the guest stack and keeps its
 * registers in thread-local storage, so it can only be called from a thread
 * that has both. xbox_worker_stack_alloc hands out a guest stack slice for
 * exactly this -- a host thread calling recompiled code -- and recomp_lookup
 * turns a guest address into something callable.
 */
typedef void (*recomp_func_t)(void);
extern recomp_func_t recomp_lookup(uint32_t xbox_va);
extern int  xbox_worker_stack_alloc(void);
extern void xbox_worker_stack_free(int slot);
extern uint32_t xbox_GetConnectedInterrupt(uint32_t vector);

/* g_eax, g_esp, g_fs_base ...: this thread's guest registers (g_cpu, from
 * xbox_memory_layout.h), not the guest thread's. */
extern uint32_t xbox_AllocThreadTib(void);

/* The vector XPP takes for USB0. HalGetInterruptVector(1) returns 1 here, and
 * the bus interrupt level is what the XDK passes. */
#define OHCI_VECTOR  1

/* ---- OHCI 1.0a operational registers, by byte offset ------------------- */
#define HcRevision              0x00
#define HcControl               0x04
#define HcCommandStatus         0x08
#define HcInterruptStatus       0x0C
#define HcInterruptEnable       0x10
#define HcInterruptDisable      0x14
#define HcHCCA                  0x18
#define HcPeriodCurrentED       0x1C
#define HcControlHeadED         0x20
#define HcControlCurrentED      0x24
#define HcBulkHeadED            0x28
#define HcBulkCurrentED         0x2C
#define HcDoneHead              0x30
#define HcFmInterval            0x34
#define HcFmRemaining           0x38
#define HcFmNumber              0x3C
#define HcPeriodicStart         0x40
#define HcLSThreshold           0x44
#define HcRhDescriptorA         0x48
#define HcRhDescriptorB         0x4C
#define HcRhStatus              0x50
#define HcRhPortStatus1         0x54
/* Through port 4. The root hub here reports two downstream ports, and the
 * driver reads four status registers regardless -- so the file has to cover
 * them or the last one falls outside the array and is answered by the
 * not-a-register path instead of by an empty port. Same value either way,
 * reached honestly. */
#define OHCI_REG_MAX            0x64

/* HcCommandStatus */
#define CS_HCR                  0x00000001u   /* host controller reset       */

/* HcInterruptStatus / Enable */
#define INTR_SO                 0x00000001u   /* scheduling overrun          */
#define INTR_WDH                0x00000002u   /* writeback done head         */
#define INTR_SF                 0x00000004u   /* start of frame              */
#define INTR_RD                 0x00000008u   /* resume detected             */
#define INTR_UE                 0x00000010u   /* unrecoverable error         */
#define INTR_FNO                0x00000020u   /* frame number overflow       */
#define INTR_RHSC               0x00000040u   /* root hub status change      */

/* HccaFrameNumber is at +0x80 and the done head at +0x84. Declared up here
 * because the register write handler retires the done list on a WDH ack. */
#define HCCA_DONE_HEAD 0x84
static void wr32(uint32_t va, uint32_t v);
#define INTR_MIE                0x80000000u   /* master interrupt enable     */

/* HcRhPortStatus */
#define PORT_CCS                0x00000001u   /* current connect status      */
#define PORT_PES                0x00000002u   /* port enable status          */
#define PORT_PSS                0x00000004u   /* port suspend status         */
#define PORT_PPS                0x00000100u   /* port power status           */
#define PORT_LSDA               0x00000200u   /* low speed device attached   */
#define PORT_CSC                0x00010000u   /* connect status change       */
#define PORT_PESC               0x00020000u   /* enable status change        */
#define PORT_PRSC               0x00100000u   /* reset status change         */

/* Writes to HcRhPortStatus set/clear by bit position rather than by value. */
#define PORT_W_CCS_CLEAR_ENABLE 0x00000001u   /* ClearPortEnable             */
#define PORT_W_PES_SET_ENABLE   0x00000002u   /* SetPortEnable               */
#define PORT_W_PRS_SET_RESET    0x00000010u   /* SetPortReset                */
#define PORT_W_PPS_SET_POWER    0x00000100u   /* SetPortPower                */
#define PORT_W_CLEAR_POWER      0x00000200u   /* ClearPortPower              */

/* The root hub the pads are plugged into. With four ports XAPI numbers the
 * controller slots from them as root port 3 = controller port 1 (player 1),
 * 4 = 2, 1 = 3, 2 = 4 -- measured: SSX 3's debug quick-start menu reads
 * controller slot 0 only, and saw the pad only on root port 3. */
#define OHCI_PORTS              4

/* Passes this thread will keep an interrupt back while the guest is at
 * DISPATCH_LEVEL or above. One pass is the OHCI_TICK_MS (4 ms) loop tick, so
 * this is two seconds.
 *
 * It was 80 ms, on the reasoning that no real critical section lasts longer.
 * True of the hardware and false here: recompiled code under an emulated
 * kernel is slower than the console by a wide and variable margin, and the
 * section XAPI holds while it opens the gamepad's interrupt pipe overran it.
 * The interrupt then landed in the middle of that setup and the title faulted
 * on a half-built structure. Two seconds is still not forever -- a guest that
 * genuinely never lowers is still not allowed to switch the device off -- but
 * it is long enough that a slow critical section is not mistaken for one. */
#define OHCI_IRQ_HOLDOFF        500

/* Milliseconds per pass of the controller thread, which is also how many USB
 * frames a pass is worth.
 *
 * It was 20. A control transfer needs a pass per stage and enumeration needs
 * several transfers, so twenty milliseconds put the whole sequence in the
 * hundreds of milliseconds and left it racing the driver's own timeouts: the
 * same build would enumerate fully on one run and stop half way on the next,
 * with nothing to tell the two apart but how many register reads happened.
 * Four is close enough to a real frame to stop losing that race and still
 * cheap -- this thread does nothing but read a few guest dwords per pass. */
#define OHCI_TICK_MS            4u
/* Added to a pass once the title has left the controller stopped for 1500. */
#define OHCI_IDLE_MS            16u

typedef struct {
    uint32_t base;                      /* Xbox VA of the register block   */
    uint32_t reg[OHCI_REG_MAX / 4];
    unsigned reads, writes, decode_fail;
    int      index;
    int      periodic_seen;
    int      ple_seen;
    /* Bumped every time the driver writes HcInterruptStatus. The interrupt
     * thread watches it to tell a source nobody is servicing from one that
     * is simply busy -- see the delivery loop. */
    volatile unsigned ack_seq;
} OhciController;

static OhciController s_hc[2];
/* Which controller carries the device, and so which one this thread services.
 * XAPI numbers its four gamepad slots across both controllers, and which end
 * it starts from decides whether a pad shows up as player 1 or player 3 --
 * a mapping worth finding by measurement, not by assertion. */
static int s_device_hc;
/* Downstream ports the root hub reports in HcRhDescriptorA (RECOMP_USB_NDP,
 * 1-4). Which slot XAPI gives a pad is decided by its port: see OHCI_PORTS. */
static unsigned s_ndp = OHCI_PORTS;
/* RECOMP_USB_PADS: that many pads, always plugged (the behaviour before
 * XBA-123); 0, the default, plugs and unplugs them as controllers come and go
 * (usb_hotplug.h). */
static int s_npads = 0;
/* The root port pad 0 appears on (RECOMP_USB_PORT; root port 3 with four,
 * which XAPI calls controller port 1); pad n is on the n-th port after it. */
static unsigned s_first_port;
static UsbHotplug s_hotplug;
static int s_enabled;
static int s_trace;

static uint32_t *reg_of(OhciController *hc, uint32_t off)
{
    return (off < OHCI_REG_MAX) ? &hc->reg[off / 4] : NULL;
}

/* Raise status bits. HcInterruptStatus is written from two sides at once --
 * this thread sets sources, the driver clears them (write 1 to clear) from
 * the thread it runs on -- so both sides use atomic read-modify-writes. A
 * plain |= racing the driver's acknowledgement could bring back a WDH it had
 * just cleared, or drop one this thread had just raised; a lost WDH leaves a
 * published done queue nobody reads, and the next pass writes over it. */
static void status_set(OhciController *hc, uint32_t bits)
{
    __atomic_fetch_or(&hc->reg[HcInterruptStatus / 4], bits, __ATOMIC_ACQ_REL);
}

/* ---- register semantics ------------------------------------------------ */

static uint64_t ohci_read(void *dev, uint32_t off, int size)
{
    OhciController *hc = (OhciController *)dev;
    uint32_t aligned = off & ~3u;
    uint32_t *r = reg_of(hc, aligned);
    uint32_t v = r ? *r : 0;

    hc->reads++;

    /* HcFmRemaining and HcFmNumber advance on their own. A driver that waits
     * for the frame counter to move is waiting for the controller to be
     * running, and a counter that never changes is a controller that is not.
     * Derived from the read count rather than a timer: it only has to be
     * monotonic, and a timer here would need a thread to be worth having. */
    if (aligned == HcFmNumber)
        v = (hc->reads >> 3) & 0xFFFFu;
    else if (aligned == HcFmRemaining)
        v = (hc->reads * 977u) & 0x3FFFu;

    /* Sub-dword reads take their slice of the containing register. */
    if (size < 4) {
        unsigned shift = (off & 3u) * 8u;
        v >>= shift;
        if (size == 1) v &= 0xFFu;
        else if (size == 2) v &= 0xFFFFu;
    }

    if (s_trace) {
        static unsigned n;
        if (n++ < 600)
            fprintf(stderr, "  [OHCI%d] read  +0x%02X = %08X\n",
                    hc->index, off, (uint32_t)v);
    }
    return v;
}

/* The controller thread against the guest it serves.
 *
 * On the console the host controller is hardware: it retires a control
 * transfer within a frame or two whatever the CPU is doing. Here it is a
 * host thread on a 4 ms sleep, and a loaded host has left that sleep
 * overrunning by 0.3 to 1.3 s (measured, ten titles running on ten cores)
 * while the guest thread went on at full speed. KOTOR sends its rumble report
 * every frame without looking at the previous one's status, which is fine on
 * the console; here nine of them piled up, XAPI's control descriptor budget
 * (36, four a request) ran out, the tenth left its URB waiting on the
 * driver's queue and the eleventh linked that same URB behind itself. When
 * the controller thread came back and retired a descriptor, the driver's
 * queue walk (0x003E5071) looped on the URB for ever at DISPATCH_LEVEL.
 *
 * So the lists are also serviced from the guest's side: a driver that has
 * written ControlListFilled or BulkListFilled and finds the controller
 * thread overdue has them walked at its next release point
 * (xbox_OhciCatchUp, called by kernel_hal.c), and the interrupt that follows
 * runs there too. s_list_busy keeps the two walkers apart; the controller
 * thread never waits for it.
 *
 * The frame clock moves under s_list_busy too (ohci_pass_lists_and_frame,
 * XBA-329): StartOfFrame tells the driver no walk still holds an ED it
 * skipped, so it may not be raised while the guest's side is in the middle
 * of one. A pass that finds the lists busy walks nothing and owes its
 * frames to the next pass instead of waiting: a guest thread can be stopped
 * mid-walk (a rewind freeze, a debugger), and a controller thread blocked
 * behind it would hold up every xbox_OhciStateHold as well. */
static volatile int      s_list_kick;       /* CLF or BLF written, not walked yet */
static volatile int      s_list_busy;       /* a thread is walking the lists      */
static volatile uint64_t s_tick_ns;         /* the controller thread's last pass  */
static volatile long     s_catchups;
#define OHCI_OVERDUE_NS  (4ull * OHCI_TICK_MS * 1000000ull)

/* Tests only (xbox_OhciHoldControllerForTest, XBA-133): the controller
 * thread stands still between passes while s_test_hold is set, and says so
 * in s_test_held; a held controller is overdue by definition. */
static volatile int s_test_hold, s_test_held;
/* The controller thread is in its loop (XBA-249: a hold asked of a thread that is not there answers at once). */
static volatile int s_thread_running;

static int list_try(void)
{
    return !__atomic_exchange_n(&s_list_busy, 1, __ATOMIC_ACQ_REL);
}

static void list_leave(void)
{
    __atomic_store_n(&s_list_busy, 0, __ATOMIC_RELEASE);
}

static void ohci_write(void *dev, uint32_t off, uint64_t val, int size)
{
    OhciController *hc = (OhciController *)dev;
    uint32_t aligned = off & ~3u;
    uint32_t *r = reg_of(hc, aligned);
    uint32_t v = (uint32_t)val;

    hc->writes++;
    if (!r)
        return;

    if (s_trace) {
        static unsigned n;
        if (n++ < 600)
            fprintf(stderr, "  [OHCI%d] write +0x%02X = %08X\n",
                    hc->index, off, v);
    }

    switch (aligned) {
    case HcRevision:                    /* read-only */
        return;

    case HcCommandStatus:
        /* HCR is self-clearing: the controller resets and drops the bit, and
         * a driver polls for exactly that. Leaving it set is a hang, and it
         * is the first thing a driver does, so it would be the only thing
         * anyone ever saw of this file. Atomic: the controller thread
         * clears the list-filled bits while the driver sets them. */
        __atomic_fetch_or(r, v, __ATOMIC_ACQ_REL);
        if (v & 0x06u)                  /* CLF, BLF: see xbox_OhciCatchUp */
            __atomic_store_n(&s_list_kick, 1, __ATOMIC_RELEASE);
        if (*r & CS_HCR) {
            *r &= ~CS_HCR;
            hc->reg[HcControl / 4] &= ~0xC0u;    /* back to UsbReset state  */
            hc->reg[HcInterruptStatus / 4] = 0;
            hc->reg[HcInterruptEnable / 4] = 0;
        }
        return;

    case HcInterruptStatus:
        /* Acknowledging WritebackDoneHead retires the done list.
         *
         * The controller publishes the queue in HccaDoneHead and raises WDH;
         * the driver reads the list and clears WDH to say it is finished, and
         * the head must then read as zero. Leaving the old value there is a
         * stale pointer to descriptors that have already been consumed, and a
         * driver that checks the head before trusting the interrupt walks
         * them a second time. That is a plausible way to enumerate a device
         * perfectly and then stop, which is what happened here. */
        if ((v & INTR_WDH) && (*r & INTR_WDH)) {
            uint32_t hcca = hc->reg[HcHCCA / 4];
            if (hcca)
                wr32(hcca + HCCA_DONE_HEAD, 0);
            hc->reg[HcDoneHead / 4] = 0;
        }
        __atomic_fetch_and(r, ~v, __ATOMIC_ACQ_REL);   /* write 1 to clear */
        hc->ack_seq++;
        return;

    case HcInterruptEnable:
        hc->reg[HcInterruptEnable / 4] |= v;
        return;

    case HcInterruptDisable:
        hc->reg[HcInterruptEnable / 4] &= ~v;
        return;

    case HcFmNumber:
    case HcFmRemaining:
        return;                         /* driven by the controller         */

    case HcRhDescriptorA:
        /* NumberDownstreamPorts is ours; the driver may set the power and
         * over-current policy bits above it. */
        *r = (*r & 0x000000FFu) | (v & ~0x000000FFu);
        return;

    case HcRhPortStatus1:
    case HcRhPortStatus1 + 4:
    case HcRhPortStatus1 + 8:
    case HcRhPortStatus1 + 12: {
        /* Writes here are set/clear requests by bit position, not a value to
         * store. Getting that wrong looks like a port that will not enable.
         *
         * All four, not the two this root hub usually advertises. The read
         * path already answers four, because a driver reads every port
         * register whatever the descriptor says; the write path did not, so a
         * device placed on port 3 was seen, reset, and never reset-completed
         * -- the request fell through to the plain store and PRSC was never
         * raised. The driver reset it forever. A hub that reports N ports has
         * to give all N the same semantics. */
        unsigned port = (aligned - HcRhPortStatus1) / 4;
        uint32_t *ps = &hc->reg[(HcRhPortStatus1 + port * 4) / 4];

        /* Write-1-to-clear first, because the change bits a write carries
         * refer to the state BEFORE it.
         *
         * This ordering is the whole bug it once had. A driver starting a
         * fresh reset writes SetPortReset and ClearPortResetStatusChange in
         * the same word -- "acknowledge the last reset, begin another" --
         * which is both legal and what the Xbox USB stack does: DDS9 writes
         * 0x01100010. Clearing afterwards wiped the PRSC this very write had
         * just raised, so the reset never reported complete, the driver
         * reset the port again, and enumeration looped forever one step from
         * finishing. The port looked healthy the whole time: connected,
         * enabled, powered. */
        *ps &= ~(v & 0xFFFF0000u);

        if (v & PORT_W_CCS_CLEAR_ENABLE) *ps &= ~PORT_PES;
        if (v & PORT_W_PES_SET_ENABLE)   *ps |= (*ps & PORT_CCS) ? PORT_PES : 0;
        if (v & PORT_W_PPS_SET_POWER)    *ps |= PORT_PPS;
        if (v & PORT_W_CLEAR_POWER)      *ps &= ~PORT_PPS;
        if (v & PORT_W_PRS_SET_RESET) {
            /* Reset completes immediately -- there is no wire to settle -- so
             * PRS is never observed set. What matters is what the driver
             * checks afterwards: a present device comes back enabled, and the
             * reset-change bit says the reset finished.
             *
             * Only the status bit is set here. Delivering the interrupt is the
             * controller thread's job, because this runs on the guest's own
             * thread inside a fault handler, and pointing g_esp at a worker
             * stack from here would overwrite the stack pointer of the thread
             * being interrupted. */
            if (*ps & PORT_CCS)
                *ps |= PORT_PES;
            *ps |= PORT_PRSC;
            status_set(hc, INTR_RHSC);
        }
        return;
    }

    default:
        break;
    }

    if (size == 4) {
        *r = v;
    } else {
        unsigned shift = (off & 3u) * 8u;
        uint32_t mask = ((size == 1) ? 0xFFu : 0xFFFFu) << shift;
        *r = (*r & ~mask) | ((v << shift) & mask);
    }
}

/* ---- the control list -------------------------------------------------- */
/*
 * A host controller is a bus master: the driver builds endpoint and transfer
 * descriptors in RAM, points HcControlHeadED at them and sets ControlListFilled,
 * and the controller walks that list itself. Nothing arrives through MMIO, so
 * none of this is visible to the register trace -- which is why the driver
 * looked idle after the port came up.
 *
 * OHCI 1.0a, section 4. An endpoint descriptor is four dwords:
 *
 *   +0  FA | EN<<7 | D<<11 | S<<13 | K<<14 | F<<15 | MPS<<16
 *   +4  TailP        queue tail, 16-byte aligned
 *   +8  HeadP        queue head, with Halted in bit 0 and toggleCarry in bit 1
 *   +C  NextED
 *
 * and a general transfer descriptor is four more:
 *
 *   +0  ... DP<<19 | DI<<21 | T<<24 | EC<<26 | CC<<28
 *   +4  CBP          current buffer pointer, 0 when the transfer moved nothing
 *   +8  NextTD
 *   +C  BE           last byte of the buffer, inclusive
 *
 * A transfer is done when HeadP reaches TailP. Completed descriptors go on the
 * done queue, newest first, and the controller publishes it in the HCCA and
 * raises WritebackDoneHead.
 */
#define ED_SKIP        (1u << 14)
#define ED_HEAD_HALT   (1u << 0)
#define ED_HEAD_TOGGLE (1u << 1)
#define ED_PTR_MASK    0xFFFFFFF0u

#define TD_DP_SETUP    0u
#define TD_DP_OUT      1u
#define TD_DP_IN       2u
#define TD_CC_NOERROR  0u
#define TD_CC_STALL    4u
#define TD_CC_DEVICENOTRESPONDING 5u
#define TD_CC_DATAUNDERRUN 9u
#define TD_ROUNDING    (1u << 18)   /* bufferRounding: a short packet is fine */


/* Per pad: each device on the bus has its own control pipe state. */
static uint32_t g_setup_pending_[USB_GAMEPAD_MAX];
static UsbSetup g_setup_[USB_GAMEPAD_MAX];
#define g_setup_pending g_setup_pending_[pad]
#define g_setup         g_setup_[pad]

/* The control transfer's data stage, across however many descriptors it takes.
 *
 * bMaxPacketSize0 is 8, so a driver asking for a 32-byte configuration
 * descriptor queues four 8-byte IN descriptors and expects successive chunks.
 * Answering each one from the top of the buffer hands it the first 8 bytes
 * four times: the descriptor it assembles is nonsense, it gives up and starts
 * again, which is exactly the loop DDS9 sat in -- GET_DESCRIPTOR, SET_ADDRESS,
 * GET_DESCRIPTOR, forever. The answer is computed once per setup packet and
 * then consumed. */
static uint8_t g_ctrl_buf_[USB_GAMEPAD_MAX][64];
static int     g_ctrl_len_[USB_GAMEPAD_MAX] = {-1, -1, -1, -1};
static int     g_ctrl_sent_[USB_GAMEPAD_MAX];
#define g_ctrl_buf  g_ctrl_buf_[pad]
#define g_ctrl_len  g_ctrl_len_[pad]
#define g_ctrl_sent g_ctrl_sent_[pad]

/* The pads plugged in now (bit n = pad n, on root port port_of(n)): set and
 * cleared by the controller thread's hotplug (usb_hotplug.h, XBA-123), read by
 * whoever walks the lists. */
static volatile unsigned s_present;

/* Addresses of pads pulled out since (bit a of 128): a transfer still queued
 * for one gets no answer, as on the wire. */
static volatile uint32_t s_gone_addr[4];

/* Each pad's motors as the title last set them (save states: re-applied to
 * the host pad after a load). */
static uint16_t s_rumble[USB_GAMEPAD_MAX][2];

/* Which pad an endpoint descriptor talks to: by its function address, and
 * address 0 -- the default address a device answers before SET_ADDRESS --
 * is the plugged pad that has not been given one yet. Pads are plugged one
 * at a time, each after the previous is configured, so there is never more
 * than one at address 0. */
static int ohci_pad_for(uint32_t ed0)
{
    uint32_t fa = ed0 & 0x7Fu;
    unsigned present = __atomic_load_n(&s_present, __ATOMIC_ACQUIRE);
    int d;
    for (d = 0; d < USB_GAMEPAD_MAX; d++)
        if ((present & (1u << d))
            && (fa ? usb_gamepad_address(d) == fa : usb_gamepad_address(d) == 0))
            return d;
    return -1;
}

static int ohci_addr_gone(uint32_t ed0)
{
    uint32_t fa = ed0 & 0x7Fu;
    return fa && (__atomic_load_n(&s_gone_addr[fa >> 5], __ATOMIC_RELAXED) & (1u << (fa & 31u)));
}

/* Every address below came out of guest memory, so none of them are trusted.
 *
 * This is not theoretical. The driver writes HcControlHeadED twice during
 * bring-up, and the second write is 0xCCCCCCCC -- MSVC's uninitialised-memory
 * fill, left there by a local that was never assigned. Following it lands far
 * outside the mapping and takes the runtime down with an access violation,
 * which is a crash the title itself would never have had. A device model
 * following a pointer a title left lying around has to check it first.
 */
/* The contiguous (physical-mirror) window. Mapped separately from main RAM
 * and far above it, so a size check against the mapped RAM size rejects it. */
#define OHCI_CONTIG_BASE 0x80000000u
#define OHCI_CONTIG_SIZE (64u * 1024u * 1024u)

static int guest_ok(uint32_t va, uint32_t bytes)
{
    size_t mapped = xbox_GetMappedSize();

    if (va == 0 || mapped == 0)
        return 0;
    /* Descriptors live where a driver puts DMA memory, and on Xbox that is
     * MmAllocateContiguousMemory -- the contiguous window, not low RAM. The
     * bound below reads as "is this in RAM", which is not the question: the
     * window is mapped too, at the same offset, and is exactly where the Xbox
     * USB stack builds its endpoint and transfer descriptors. Rejecting it
     * made every rd32 return 0 and every wr32 a no-op, so the walker looked at
     * an empty list and the driver waited forever for a done queue that could
     * not be written. DDS9's first control transfer sits at 0x80408940. */
    if (va >= OHCI_CONTIG_BASE
            && (uint64_t)va + bytes <= (uint64_t)OHCI_CONTIG_BASE
                                     + OHCI_CONTIG_SIZE)
        return 1;
    /* A buffer in a lazy reservation (xbox_ReserveAlloc, XBA-103). */
    if (xbox_ReserveHolds(va, bytes))
        return 1;
    return (uint64_t)va + bytes <= (uint64_t)mapped;
}

/* A host controller is a bus master: every pointer the driver hands it --
 * HcHCCA, HcControlHeadED, ED and TD links, buffer pointers -- is a PHYSICAL
 * address. On hardware physical P and the contiguous window's 0x80000000 + P
 * are the same bytes. Here the window is separate storage, so a physical
 * address a driver took from MmGetPhysicalAddress names nothing it wrote.
 *
 * Burnout 3's XPP does exactly that: it builds its descriptors in
 * MmAllocateContiguousMemory at 0x825B50C0, converts, and writes 0x025B50C0.
 * Read as RAM, every ED came back all zeroes, the controller saw an empty
 * list, and enumeration waited forever for a transfer that never moved.
 * (DDS9's driver writes window addresses directly, which guest_ok already
 * accepts, so it never needed this.)
 *
 * Resolved the way the pushbuffer executor resolves surface offsets
 * (dma_resolve in nv2a_pb_exec.c): below the contiguous allocator's
 * high-water mark an address is memory some MmAllocateContiguousMemory call
 * returned, and its bytes live in the window.
 *
 * Except inside the loaded image. A driver also points transfers at its own
 * statics -- Burnout 3's first GET_DESCRIPTOR reads into 0x0041A904, in .data
 * -- and MmGetPhysicalAddress passes those through unchanged. A real kernel
 * never hands out contiguous memory that overlaps the image, so an address
 * inside it is the image. Sending that one to the window delivered the
 * descriptor where the driver never looked, and it reset the port and asked
 * again, forever.
 *
 * And except a heap block the driver named through MmGetPhysicalAddress, as
 * for the APU (mcpx_apu_phys). XPP keeps each pad's report buffer in the heap.
 * Once the window has filled up to that number, every report went to the
 * window's page instead: the pad was dead, and the 20 bytes landed in whatever
 * the title kept there (Project Gotham Racing: in the middle of a texture pack
 * it had just unpacked, whose checksum then failed). A buffer on the main
 * stack is the same: XInputGetCapabilities reads the pad's answer into one. */
static uint32_t bus_resolve(uint32_t addr)
{
    if (addr >= g_xbox_image_lo && addr < g_xbox_image_hi)
        return addr;
    if (xbox_PhysRamNamedAt(addr) || xbox_PhysStackNamedAt(addr))
        return addr;
    if (addr && addr < xbox_ContiguousAllocatedBytes())
        return OHCI_CONTIG_BASE + addr;
    return addr;
}

/* The descriptors themselves -- HcHCCA, the EDs and TDs, every link between
 * them -- are always DMA memory: XPP takes them from MmAllocateContiguousMemory
 * (or its page-0 arena), never from its statics. So a descriptor address
 * inside the image that a contiguous block holds right now is that block, not
 * the image. Only buffer pointers keep bus_resolve's image-first rule (Burnout
 * 3's GET_DESCRIPTOR buffer in .data).
 *
 * The overlap is ours: the allocator fills the window from the bottom and
 * keeps out of the image only with RECOMP_CONTIG_AVOID_IMAGE=1, so a title
 * whose image is large meets its descriptors inside it. SpikeOut: Battle
 * Street (an image up to 0x53xxxx) builds its HCCA at 0x80302000 and its
 * control EDs at 0x003029A0; resolved to the image they read back as the
 * title's data, the control list looked empty, and not one setup reached the
 * pad -- the on-screen and the physical pads alike did nothing. */
static uint32_t desc_resolve(uint32_t addr)
{
    if (addr >= g_xbox_image_lo && addr < g_xbox_image_hi
            && addr < xbox_ContiguousAllocatedBytes()
            && xbox_ContiguousPageMap()[addr / 4096u])
        return OHCI_CONTIG_BASE + addr;
    return bus_resolve(addr);
}

static uint32_t rd32(uint32_t va)
{
    va = desc_resolve(va);
    if (!guest_ok(va, 4))
        return 0;
    return *(uint32_t *)((uint8_t *)xbox_GetMemoryOffset() + va);
}
static void wr32(uint32_t va, uint32_t v)
{
    va = desc_resolve(va);
    if (!guest_ok(va, 4))
        return;
    *(uint32_t *)((uint8_t *)xbox_GetMemoryOffset() + va) = v;
}
static uint8_t *guest_ptr(uint32_t va, uint32_t bytes)
{
    va = bus_resolve(va);
    return guest_ok(va, bytes)
         ? (uint8_t *)xbox_GetMemoryOffset() + va : NULL;
}

/* A descriptor's bytes (desc_resolve), for the atomic accessors below. */
static uint8_t *desc_ptr(uint32_t va, uint32_t bytes)
{
    va = desc_resolve(va);
    return guest_ok(va, bytes)
         ? (uint8_t *)xbox_GetMemoryOffset() + va : NULL;
}

/* Transfer counts for RECOMP_USB_STATS: input reports served, control
 * transfer stages, and OUT packets (rumble) by endpoint. */
static unsigned long s_n_report, s_n_ctrl, s_n_out_ep0, s_n_out_other;

/* Move one transfer descriptor. Returns the condition code to report. */
static uint32_t ohci_do_td(OhciController *hc, uint32_t ed0, uint32_t td)
{
    uint32_t info = rd32(td);
    uint32_t cbp  = rd32(td + 4);
    uint32_t be   = rd32(td + 12);
    uint32_t dp   = (info >> 19) & 3u;
    int      len  = (cbp && be >= cbp) ? (int)(be - cbp + 1) : 0;
    uint32_t endpoint = (ed0 >> 7) & 0xFu;
    int      moved = 0;
    int      pad = ohci_pad_for(ed0);

    if (pad < 0) {
        /* A pad pulled out: nobody answers its address any more, which a
         * controller reports as DEVICE NOT RESPONDING and the walker halts
         * the endpoint for, until the driver tears the pipe down. */
        if (ohci_addr_gone(ed0))
            return TD_CC_DEVICENOTRESPONDING;
        return TD_CC_NOERROR;   /* no device at that address: ignore */
    }

    if (s_trace) {
        static unsigned n;
        if (n++ < 80) {
            fprintf(stderr, "  [OHCI%d] TD %08X dp=%u ep=%u cbp=%08X be=%08X "
                            "len=%d\n", hc->index, td, dp, endpoint, cbp, be,
                    len);
            fflush(stderr);
        }
    }
    if (dp == TD_DP_SETUP) {
        /* Eight bytes of setup, kept for the data stage that follows. */
        s_n_ctrl++;
        if (len >= 8) {
            const uint8_t *p = guest_ptr(cbp, 8);
            if (!p) return TD_CC_NOERROR;
            g_setup.bmRequestType = p[0];
            g_setup.bRequest      = p[1];
            g_setup.wValue        = (uint16_t)(p[2] | (p[3] << 8));
            g_setup.wIndex        = (uint16_t)(p[4] | (p[5] << 8));
            g_setup.wLength       = (uint16_t)(p[6] | (p[7] << 8));
            g_setup_pending = 1;
            g_ctrl_len = -1;   /* answered lazily on the first IN */
            g_ctrl_sent = 0;
            if (s_trace) {
                fprintf(stderr, "  [OHCI%d] SETUP %02X %02X value %04X "
                                "index %04X len %u\n",
                        hc->index, g_setup.bmRequestType, g_setup.bRequest,
                        g_setup.wValue, g_setup.wIndex, g_setup.wLength);
                fflush(stderr);
            }
            moved = 8;
        }
    } else if (dp == TD_DP_IN) {
        if (endpoint == 0) {
            /* Data stage of a control transfer, or its status stage when the
             * driver asks for nothing. */
            int n;

            if (!g_setup_pending)
                return TD_CC_NOERROR;
            if (g_ctrl_len < 0) {
                g_ctrl_len = usb_gamepad_control(pad, &g_setup, g_ctrl_buf,
                                                 (int)sizeof g_ctrl_buf);
                if (g_ctrl_len < 0) {
                    /* Worth saying out loud. A stall here halts the
                     * endpoint until the driver clears it, and a driver
                     * that sees one usually stops using the device -- so
                     * an unhandled request is not a gap that degrades
                     * gracefully, it is one that ends input. */
                    fprintf(stderr, "  [OHCI%d] STALL: unhandled control "
                            "request %02X %02X value %04X index %04X len %u\n",
                            hc->index, g_setup.bmRequestType, g_setup.bRequest,
                            g_setup.wValue, g_setup.wIndex, g_setup.wLength);
                    fflush(stderr);
                    g_setup_pending = 0;
                    return TD_CC_STALL;
                }
                g_ctrl_sent = 0;
            }
            /* Whatever is left, capped by this descriptor's buffer. A short
             * packet is how the device says "that is all", so running out is
             * the normal end of the stage rather than an error. */
            n = g_ctrl_len - g_ctrl_sent;
            if (n > len) n = len;
            if (n < 0) n = 0;
            if (n > 0 && guest_ptr(cbp, (uint32_t)n))
                memcpy(guest_ptr(cbp, (uint32_t)n),
                       g_ctrl_buf + g_ctrl_sent, (size_t)n);
            g_ctrl_sent += n;
            moved = n;
            if (s_trace && n > 0) {
                fprintf(stderr, "  [OHCI%d] IN ep0 %d bytes (%d/%d)\n",
                        hc->index, n, g_ctrl_sent, g_ctrl_len);
                fflush(stderr);
            }
        } else {
            /* The pad's report, on its interrupt endpoint. */
            uint8_t rep[32];
            s_n_report++;
            int n = usb_gamepad_report(pad, rep, (int)sizeof rep);
            if (n > len) n = len;
            if (n > 0 && guest_ptr(cbp, (uint32_t)n))
                memcpy(guest_ptr(cbp, (uint32_t)n), rep, (size_t)n);
            moved = n;
        }
    } else {
        /* OUT: the status stage of an IN control transfer, or rumble. Only
         * the control pipe's ends a control transfer. A rumble packet on
         * endpoint 2 used to clear the pending setup too, so a force-feedback
         * write landing between a control request's stages broke that
         * request; Burnout 3 starts its engine-rev rumble on the Crash
         * countdown and then paused with the pad unresponsive. */
        moved = len;
        /* Rumble: an XID output report -- 00 06, left motor, right motor
         * (16-bit each) -- on the interrupt OUT endpoint, or as the data of
         * a SET_REPORT (21 09) on the control pipe. Forwarded to the host
         * pad; RECOMP_RUMBLE=0 ignores it. */
        if (len >= 6 && guest_ptr(cbp, 6u)
            && (endpoint != 0 || (g_setup_pending && g_setup.bmRequestType == 0x21
                                  && g_setup.bRequest == 0x09))) {
            static int rumble = -1;
            const uint8_t *r = (const uint8_t *)guest_ptr(cbp, 6u);
            if (rumble < 0) {
                const char *e = getenv("RECOMP_RUMBLE");
                rumble = !(e && *e == '0');
            }
            if (rumble && r[0] == 0x00 && r[1] >= 6) {
                XBOX_VIBRATION v;
                v.wLeftMotorSpeed  = (WORD)(r[2] | r[3] << 8);
                v.wRightMotorSpeed = (WORD)(r[4] | r[5] << 8);
                if (s_trace)
                    fprintf(stderr, "  [OHCI%d] rumble pad %d left %u right %u (ep %u)\n",
                            hc->index, pad, v.wLeftMotorSpeed, v.wRightMotorSpeed, endpoint);
                xbox_InputSetState((DWORD)pad, &v);
                s_rumble[pad][0] = v.wLeftMotorSpeed;
                s_rumble[pad][1] = v.wRightMotorSpeed;
            }
        }
        if (endpoint == 0) {
            g_setup_pending = 0;
            s_n_out_ep0++;
        } else {
            s_n_out_other++;
        }
    }

    /* CBP is zero when everything asked for moved, and otherwise points past
     * what did. A driver computes the transferred length from it. */
    wr32(td + 4, (moved >= len) ? 0u : cbp + (uint32_t)moved);

    /* A short IN packet on a TD without bufferRounding is DATA UNDERRUN
     * (OHCI 1.0a): the controller retires this TD with that code
     * and halts the endpoint -- the walker does so for any non-zero code --
     * leaving the rest of the transfer for the driver to retire. A short
     * packet still ends the stage; what the driver needs to see is that it
     * did. Reporting NOERROR, and completing the trailing TDs with zero
     * bytes, sent XAPI's done-queue handler down its success path, which
     * walks from the ED head into the dummy tail TD and follows its garbage
     * link: X-Men Legends asks for 80 bytes of configuration descriptor,
     * gets 32, and faulted there. */
    if (dp == TD_DP_IN && moved < len && !(info & TD_ROUNDING))
        return TD_CC_DATAUNDERRUN;
    return TD_CC_NOERROR;
}

/* Endpoint descriptor fields the driver owns at the same time we do.
 *
 * HeadP, TailP and the control word are written by the guest's driver on its
 * own threads while this one walks the list, so they are read with acquire
 * (the driver fills a descriptor before it publishes it in TailP) and HeadP
 * only changes by compare-and-swap. */
static uint32_t rd32_acq(uint32_t va)
{
    uint32_t *p = (uint32_t *)desc_ptr(va, 4);
    return p ? __atomic_load_n(p, __ATOMIC_ACQUIRE) : 0;
}
static int cas32(uint32_t va, uint32_t expect, uint32_t want)
{
    uint32_t *p = (uint32_t *)desc_ptr(va, 4);
    return p && __atomic_compare_exchange_n(p, &expect, want, 0,
                                            __ATOMIC_ACQ_REL,
                                            __ATOMIC_ACQUIRE);
}
static void or32(uint32_t va, uint32_t bits)
{
    uint32_t *p = (uint32_t *)desc_ptr(va, 4);
    if (p)
        __atomic_fetch_or(p, bits, __ATOMIC_ACQ_REL);
}
/* A descriptor link worth following: non-null and inside guest memory. */
static int td_link_ok(uint32_t link)
{
    return link != 0 && desc_ptr(link, 16) != NULL;
}

/* For the no-report warning: when the last input report completed, and on
 * which endpoint. Written by the controller thread only. */
static unsigned long s_last_report_ms;
static uint32_t s_last_report_ed;

/* Walk one list of endpoint descriptors, moving whatever is queued on each.
 *
 * Shared, because the control list is not the only one that matters: a gamepad
 * delivers its reports on an interrupt endpoint, and those EDs hang off the
 * HCCA interrupt table rather than HcControlHeadED. Walking only the control
 * list enumerates a device perfectly and then never hears from it again.
 *
 * Race-free against the driver, which re-arms and cancels transfers on other
 * threads while this runs. It used to read TailP and HeadP once per ED, walk
 * a private copy and store HeadP back at the end -- every pass, even when
 * nothing retired. A driver that rewrote HeadP in between (re-arming the
 * gamepad's interrupt pipe, cancelling a transfer) had its value replaced by
 * a stale one pointing at a descriptor it had already freed, and the next
 * pass followed that descriptor's garbage link: Fable lost its pad for the
 * rest of the session with the interrupt ED's HeadP at 0xFFFFFFF0.
 *
 * Now, for every descriptor:
 *   - the control word, TailP and HeadP are read again (TailP first: a
 *     driver that re-arms an empty ED writes HeadP no later than TailP, so a
 *     new TailP implies the matching HeadP is visible);
 *   - the walk stops on sKip, Halted, HeadP == TailP, a head that is not a
 *     descriptor, or a NextTD that is neither TailP nor a descriptor;
 *   - HeadP moves past the descriptor by compare-and-swap BEFORE it runs.
 *     If the swap fails the driver changed the queue under us: its value
 *     stays and the ED is left for the next pass. A descriptor is therefore
 *     run at most once and only while it was still on the queue;
 *   - a failed transfer sets Halted with an atomic OR.
 * HeadP is never written any other way. */
static int ohci_walk_eds(OhciController *hc, uint32_t ed, uint32_t *done_head)
{
    int completed = 0, guard = 0;

    while (guest_ok(bus_resolve(ed), 16) && ++guard < 64) {
        int tguard = 0;

        if (s_trace) {
            static unsigned n;
            if (n++ < 60) {
                fprintf(stderr, "  [OHCI%d] ED %08X info=%08X head=%08X "
                                "tail=%08X next=%08X\n", hc->index, ed,
                        rd32(ed), rd32(ed + 8), rd32(ed + 4), rd32(ed + 12));
                fflush(stderr);
            }
        }

        while (++tguard < 64) {
            uint32_t ed0  = rd32_acq(ed);
            uint32_t tail, head, td, next, cc;
            unsigned long reports;

            if (ed0 & ED_SKIP)
                break;
            tail = rd32_acq(ed + 4) & ED_PTR_MASK;
            head = rd32_acq(ed + 8);
            td   = head & ED_PTR_MASK;
            if ((head & ED_HEAD_HALT) || td == tail || !td_link_ok(td))
                break;
            next = rd32_acq(td + 8) & ED_PTR_MASK;
            if (next != tail && !td_link_ok(next))
                break;
            if (!cas32(ed + 8, head, next | (head & ED_HEAD_TOGGLE)))
                break;

            /* The descriptor is off the queue and ours until the driver
             * takes it back from the done queue. */
            reports = s_n_report;
            cc = ohci_do_td(hc, ed0, td);
            if (s_n_report != reports) {
                s_last_report_ms = (unsigned long)GetTickCount();
                s_last_report_ed = ed;
            }

            /* Report the outcome where the driver reads it, then put the
             * descriptor on the done queue, newest first. */
            wr32(td, (rd32(td) & 0x0FFFFFFFu) | (cc << 28));
            wr32(td + 8, *done_head);
            *done_head = td;
            completed++;

            if (cc != TD_CC_NOERROR) {
                or32(ed + 8, ED_HEAD_HALT);   /* a stall halts the endpoint */
                break;
            }
        }
        ed = rd32(ed + 12) & ED_PTR_MASK;
    }

    return completed;
}

int xbox_OhciWalkListForTest(uint32_t ed, uint32_t *done_head)
{
    return ohci_walk_eds(&s_hc[0], ed, done_head);
}

/* Publish the done queue where the driver reads it and say so. */
static void ohci_publish_done(OhciController *hc, uint32_t done_head)
{
    uint32_t hcca = hc->reg[HcHCCA / 4];

    if (hcca)
        wr32(hcca + HCCA_DONE_HEAD, done_head);
    hc->reg[HcDoneHead / 4] = done_head;
    status_set(hc, INTR_WDH);
}

/* Both runners add to the caller's done queue rather than publishing their
 * own; see the service loop for why there is exactly one queue per pass. */
static int ohci_run_control_list(OhciController *hc, uint32_t *done_head)
{
    return ohci_walk_eds(hc, hc->reg[HcControlHeadED / 4] & ED_PTR_MASK,
                         done_head);
}

/* The periodic list for the current frame.
 *
 * The HCCA opens with 32 ED pointers, one per frame slot, and the controller
 * services the one the frame number selects. An interrupt endpoint polled
 * every 4 ms appears in several slots, so cycling through them the way the
 * frame counter does is what makes its transfers happen at all. */
static int ohci_run_periodic_list(OhciController *hc, uint32_t *done_head)
{
    uint32_t hcca = hc->reg[HcHCCA / 4];
    uint32_t slot, ed;
    int completed;

    if (!hcca)
        return 0;
    /* Every slot, not the one the frame counter happens to land on.
     *
     * A tick covers twenty frames, and stepping the counter by twenty means
     * only slots that are multiples of four are ever selected -- gcd(20,32)
     * is 4, so twenty-four of the thirty-two are never looked at. An
     * interrupt endpoint that lands in one of those is polled by the driver
     * and serviced by nobody. Sweeping all of them costs a guest read per
     * slot and cannot miss. */
    completed = 0;
    for (slot = 0; slot < 32u; slot++) {
        ed = rd32(hcca + slot * 4u) & ED_PTR_MASK;
        if (!ed)
            continue;
        /* The first interrupt endpoint the driver publishes is the one the
         * input reports ride on, so say so once: an enumerated pad whose
         * table stays empty is a pad nobody opened, which is a different
         * problem from a pad nobody serviced. */
        if (!hc->periodic_seen) {
            hc->periodic_seen = 1;
            fprintf(stderr, "  [OHCI%d] periodic slot %u -> ED %08X "
                    "info=%08X\n", hc->index, slot, ed, rd32(ed));
            fflush(stderr);
        }
        completed += ohci_walk_eds(hc, ed, done_head);
    }

    /* RECOMP_USB_STATS: one line every five seconds -- transfers the
     * periodic list completed, and the state of each endpoint on it. "The pad
     * stopped" has several causes that look the same from the title (nothing
     * queued, a halted endpoint, an interrupt never delivered), and the full
     * register trace is far too much to leave on for the minutes it takes to
     * reach one. */
    {
        static int stats = -1;
        static unsigned long last;
        static unsigned total;
        unsigned long now;
        total += (unsigned)completed;
        if (stats < 0)
            stats = getenv("RECOMP_USB_STATS") != NULL;
        now = (unsigned long)GetTickCount();
        if (stats && now - last >= 5000) {
            uint32_t seen[8] = {0};
            int nseen = 0, i;
            last = now;
            fprintf(stderr, "  [OHCI%d] stats: %u periodic transfers; "
                    "reports %lu setups %lu out0 %lu outN %lu; "
                    "ctl=%08X ien=%08X ists=%08X irql-depth=%d",
                    hc->index, total, s_n_report, s_n_ctrl, s_n_out_ep0,
                    s_n_out_other, hc->reg[HcControl / 4],
                    hc->reg[HcInterruptEnable / 4],
                    hc->reg[HcInterruptStatus / 4], xbox_IrqlRaisedCount());
            {
                uint32_t c = hc->reg[HcControlHeadED / 4] & ED_PTR_MASK;
                int n;
                fprintf(stderr, " cmd=%08X ctlhead=%08X",
                        hc->reg[HcCommandStatus / 4], c);
                for (n = 0; c && n < 4; n++, c = rd32(c + 12) & ED_PTR_MASK)
                    fprintf(stderr, " [cED %08X info=%08X head=%08X tail=%08X]",
                            c, rd32(c), rd32(c + 8), rd32(c + 4));
            }
            for (slot = 0; slot < 32u; slot++) {
                ed = rd32(hcca + slot * 4u) & ED_PTR_MASK;
                while (ed && nseen < 8) {
                    for (i = 0; i < nseen && seen[i] != ed; i++) ;
                    if (i < nseen)
                        break;
                    seen[nseen++] = ed;
                    if (rd32(ed) & 0x7FFu)          /* skip placeholder EDs */
                        fprintf(stderr, " | ED %08X info=%08X head=%08X "
                                "tail=%08X", ed, rd32(ed), rd32(ed + 8),
                                rd32(ed + 4));
                    ed = rd32(ed + 12) & ED_PTR_MASK;
                }
            }
            fprintf(stderr, "\n");
            /* A raised IRQL that never drops holds every interrupt off until
             * the forced-delivery timeout, which looks like a slow pad. Name
             * who is holding it. */
            if (xbox_IrqlRaisedCount() > 0)
                xbox_IrqlDumpHolders();
            fflush(stderr);
        }
    }
    return completed;
}

/* ---- raising an interrupt --------------------------------------------- */

/* Call the title's ISR on this thread, with a guest stack under it.
 *
 * BOOLEAN ServiceRoutine(PKINTERRUPT Interrupt, PVOID ServiceContext), stdcall,
 * so the two arguments go on the stack right to left with a return address on
 * top. The sentinel is what the routine pops on the way out; nothing jumps to
 * it, and a recognisable value beats a real address if it ever shows up in a
 * report.
 *
 * Returns what the routine returned: an ISR that does not claim the interrupt
 * returns FALSE, and that is worth seeing rather than assuming.
 */
static int ohci_isr_call(int index)
{
    uint32_t kinterrupt = xbox_GetConnectedInterrupt(OHCI_VECTOR);
    uint32_t routine, context;
    recomp_func_t fn;
    uint8_t *mem;

    if (!kinterrupt)
        return -1;                      /* nothing connected yet            */

    mem     = (uint8_t *)xbox_GetMemoryOffset();
    routine = *(uint32_t *)(mem + kinterrupt + 0);
    context = *(uint32_t *)(mem + kinterrupt + 4);
    if (!routine)
        return -1;

    fn = recomp_lookup(routine);
    if (!fn) {
        fprintf(stderr, "  [OHCI%d] ISR 0x%08X has no translation\n",
                index, routine);
        fflush(stderr);
        return -1;
    }

    g_esp -= 4; *(uint32_t *)(mem + g_esp) = context;      /* arg 2 */
    g_esp -= 4; *(uint32_t *)(mem + g_esp) = kinterrupt;   /* arg 1 */
    g_esp -= 4; *(uint32_t *)(mem + g_esp) = 0xDEADBEEFu;  /* return address */

    { int _irql = xbox_IrqlEnterInterrupt(16); fn(); xbox_IrqlLeaveInterrupt(_irql); }
    return (int)(g_eax & 1u);
}

static int ohci_call_isr(OhciController *hc)
{
    int slot, claimed;

    if (!xbox_GetConnectedInterrupt(OHCI_VECTOR))
        return -1;
    /* One slice for the life of the raise. Sixteen exist and this takes one
     * only while the routine runs, so a title using them for its own workers
     * is not starved by a controller that interrupts. */
    slot = xbox_worker_stack_alloc();
    if (slot < 0) {
        fprintf(stderr, "  [OHCI%d] no worker stack for the ISR\n", hc->index);
        fflush(stderr);
        return -1;
    }
    g_esp = XBOX_WORKER_STACK_TOP(slot);
    g_eax = g_ecx = g_edx = g_ebx = g_esi = g_edi = 0;
    claimed = ohci_isr_call(hc->index);
    xbox_worker_stack_free(slot);
    return claimed;
}

/* The gate holder's run of a posted USB interrupt (kernel_hal.c has put it
 * on a worker stack). The status bits were set by the controller thread;
 * if the driver has cleared them since, the ISR declines. */
static volatile int s_posting_hc;       /* the controller that posted, for logs */

static void ohci_isr_on_holder(void)
{
    ohci_isr_call(s_posting_hc);
}

/* Set the status bits and, if the driver has unmasked them, call the ISR.
 *
 * MIE is the master enable and HcInterruptEnable is the per-source mask; a
 * controller that interrupts through either of those while they are clear is
 * a controller the driver has every right to be confused by.
 */
static void ohci_raise(OhciController *hc, uint32_t source)
{
    uint32_t enable = hc->reg[HcInterruptEnable / 4];
    int claimed;

    status_set(hc, source);

    if (!(enable & INTR_MIE) || !(enable & source))
        return;

    claimed = ohci_call_isr(hc);
    if (s_trace || claimed >= 0) {
        /* The first 20. Under RECOMP_USB_STATS the lines go on past them (an ISR missing later in a run is a
         * question too), one a second at most with the count since the previous one: every one is over a
         * hundred lines a second with a pad open. */
        static unsigned n, since;
        static unsigned long last;
        static int stats = -1;
        unsigned long now = 0;
        if (stats < 0)
            stats = getenv("RECOMP_USB_STATS") != NULL;
        since++;
        if (n >= 20 && stats)
            now = (unsigned long)GetTickCount();
        if (n < 20 || (stats && now - last >= 1000)) {
            if (n < 20)
                fprintf(stderr, "  [OHCI%d] raised %08X -> ISR %s\n",
                        hc->index, source,
                        claimed < 0 ? "not callable" :
                        claimed ? "claimed it" : "declined it");
            else
                fprintf(stderr, "  [OHCI%d] raised %08X -> ISR %s (%u raised since the last line)\n",
                        hc->index, source,
                        claimed < 0 ? "not callable" :
                        claimed ? "claimed it" : "declined it", since);
            n++;
            since = 0;
            last = now;
            fflush(stderr);
        }
    }
}

/* Move the frame clock `frames` frames on, publish HccaFrameNumber and raise
 * StartOfFrame (see the end of the ohci_thread pass for why there).
 *
 * FrameNumberOverflow too: OHCI sets it whenever bit 15 of the frame number
 * changes, either way. A driver keeps the upper half of a 32-bit frame count
 * itself and advances it from that interrupt -- Fable's XAPI keeps it at
 * ext+0x418, moved only by its FNO handler (0x00875801). Never raised, the
 * count wrapped at 65536, and anything waiting for "frame N" across the wrap
 * (an abort or close marks its ED with the frame to wait for) waited a whole
 * wrap or for ever. */
static void ohci_frame_advance(OhciController *hc, uint32_t frames)
{
    uint32_t hcca = hc->reg[HcHCCA / 4];
    uint32_t old = hc->reg[HcFmNumber / 4];
    uint32_t now = (old + frames) & 0xFFFFu;

    if ((old ^ now) & 0x8000u)
        status_set(hc, INTR_FNO);
    hc->reg[HcFmNumber / 4] = now;
    /* HccaFrameNumber is 16 bits at +0x80 with a pad above it that the
     * controller zeroes, so a dword write is what hardware does. */
    if (hcca)
        wr32(hcca + 0x80, now);
    status_set(hc, INTR_SF);
}

int xbox_OhciFrameAdvanceForTest(uint32_t from, uint32_t frames, uint32_t *to)
{
    OhciController *hc = &s_hc[0];
    hc->reg[HcFmNumber / 4] = from & 0xFFFFu;
    __atomic_fetch_and(&hc->reg[HcInterruptStatus / 4], ~(INTR_FNO | INTR_SF),
                       __ATOMIC_ACQ_REL);
    ohci_frame_advance(hc, frames);
    if (to)
        *to = hc->reg[HcFmNumber / 4];
    return (hc->reg[HcInterruptStatus / 4] & INTR_FNO) != 0;
}

/* ---- bring-up ---------------------------------------------------------- */

static void ohci_reset(OhciController *hc, uint32_t base, int index)
{
    memset(hc, 0, sizeof *hc);
    hc->base  = base;
    hc->index = index;

    hc->reg[HcRevision / 4]       = 0x00000010u;   /* OHCI 1.0             */
    hc->reg[HcFmInterval / 4]     = 0x27782EDFu;   /* 11999, FSMPS default */
    hc->reg[HcPeriodicStart / 4]  = 0x00003E67u;   /* 90% of the frame     */
    hc->reg[HcLSThreshold / 4]    = 0x00000628u;

    /* Root hub: OHCI_PORTS downstream, ports always powered, no over-current
     * reporting. NoPowerSwitching keeps a driver from waiting on a power-on
     * sequence that has nothing to switch. */
    hc->reg[HcRhDescriptorA / 4]  = (uint32_t)s_ndp | (1u << 9);
    hc->reg[HcRhDescriptorB / 4]  = 0x00000000u;
    hc->reg[HcRhStatus / 4]       = 0x00000000u;

    /* Ports powered and empty. The gamepad is not here yet, deliberately.
     *
     * Presenting it as already connected does not work, and the reason is
     * worth keeping: the driver scans the root hub itself during bring-up,
     * sees the connect-status-change bit, clears it, and by the time it
     * unmasks the root hub interrupt there is no change left to report. The
     * pending status bit does not survive either, because the driver resets
     * the controller first and a reset clears interrupt status -- both of
     * those are correct behaviour, and between them a device that was always
     * there is a device that never arrives.
     *
     * A console detects the port change after the controller is running, so
     * that is what the controller thread does: it waits for operational with
     * the interrupt unmasked, and only then plugs the device in. */
    /* Every port the descriptor claims, not the first two.
     *
     * A root hub that reports four downstream ports and powers two has two
     * ports a driver will skip: no PortPowerStatus is an unpowered socket,
     * and nothing is expected to arrive on one. That made a device placed on
     * port 3 invisible, which read as "the driver only scans two ports" and
     * is really "we only powered two". */
    {
        unsigned p;
        for (p = 0; p < 4u; p++)
            hc->reg[(HcRhPortStatus1 + p * 4) / 4] =
                (p < s_ndp) ? PORT_PPS : 0u;
    }
}

/* ---- hotplug (XBA-123) ------------------------------------------------- */

static unsigned port_of(int pad)
{
    return (s_first_port + (unsigned)pad) % s_ndp;
}

/* The pads that should be plugged now: RECOMP_USB_PADS fixed, or the ports
 * with a controller (plus pad 1 for the bring-up inputs). */
static unsigned hotplug_wanted(void)
{
    if (s_npads > 0)
        return (1u << s_npads) - 1u;
    return usb_hotplug_auto_wanted(&s_hotplug, xbox_InputPortMask()) | usb_gamepad_scripted();
}

/* One hotplug decision, made visible on the root hub the way a console's hub
 * shows it: an insertion sets CurrentConnectStatus and its change bit; a
 * removal clears CurrentConnectStatus and PortEnableStatus and sets both change
 * bits (a disconnect is a hardware event, so PESC too). Either raises
 * RootHubStatusChange, and the hub driver's scan of the port is what tells
 * XAPI a device came or went (XGetDeviceChanges in a title). Returns the event
 * (usb_hotplug_step) and its pad. */
static int ohci_hotplug(OhciController *hc, unsigned wanted, unsigned long now_ms, int *pad_out)
{
    unsigned configured = 0;
    int pad, ev, d;
    uint32_t *ps;

    for (d = 0; d < USB_GAMEPAD_MAX; d++)
        if (usb_gamepad_configured(d))
            configured |= 1u << d;
    ev = usb_hotplug_step(&s_hotplug, wanted, configured, now_ms ? now_ms : 1, &pad);
    if (!ev)
        return 0;
    ps = &hc->reg[(HcRhPortStatus1 + port_of(pad) * 4) / 4];
    if (ev > 0) {
        __atomic_fetch_or(&s_present, 1u << pad, __ATOMIC_ACQ_REL);
        __atomic_fetch_or(ps, PORT_CCS | PORT_CSC, __ATOMIC_ACQ_REL);
    } else {
        uint8_t addr = usb_gamepad_address(pad);
        if (addr)
            __atomic_fetch_or(&s_gone_addr[addr >> 5], 1u << (addr & 31u), __ATOMIC_RELAXED);
        __atomic_fetch_and(&s_present, ~(1u << pad), __ATOMIC_ACQ_REL);
        usb_gamepad_unplugged(pad);
        g_setup_pending_[pad] = 0;
        g_ctrl_len_[pad] = -1;
        __atomic_fetch_and(ps, ~(PORT_CCS | PORT_PES | PORT_PSS), __ATOMIC_ACQ_REL);
        __atomic_fetch_or(ps, PORT_CSC | PORT_PESC, __ATOMIC_ACQ_REL);
    }
    status_set(hc, INTR_RHSC);
    fprintf(stderr, "  [OHCI%d] pad %d %s on root port %u (controller port %d)\n", hc->index, pad + 1,
            ev > 0 ? "plugged in" : "pulled out", port_of(pad) + 1, pad + 1);
    fflush(stderr);
    *pad_out = pad;
    return ev;
}

int xbox_OhciHotplugStepForTest(unsigned wanted, unsigned long now_ms, int *pad)
{
    static int ready;

    if (!ready) {
        ready = 1;
        s_first_port = s_ndp >= 4 ? 2u : 0u;
        usb_hotplug_init(&s_hotplug, (1u << s_ndp) - 1u);
        ohci_reset(&s_hc[0], XBOX_OHCI0_BASE, 0);
    }
    return ohci_hotplug(&s_hc[0], wanted, now_ms, pad);
}

uint32_t xbox_OhciPortStatusForTest(int port, uint32_t *int_status)
{
    if (int_status)
        *int_status = s_hc[0].reg[HcInterruptStatus / 4];
    return s_hc[0].reg[(HcRhPortStatus1 + (unsigned)(port & 3) * 4) / 4];
}

/* The controller, running on its own thread.
 *
 * It has to be its own thread for a reason that is easy to get wrong: the
 * guest register file is thread-local, so setting g_esp to a worker stack on
 * the guest's thread would overwrite the guest's own stack pointer mid-call.
 * A separate thread has its own copy, and it also happens to be what the
 * hardware does -- an interrupt arrives when the controller decides, not when
 * the driver next reads a register.
 *
 * ponytail: one delivery, of the root hub status change that is already
 * pending from bring-up. There is nothing behind it yet -- no descriptor list
 * walking, so an enumeration attempt has nothing to answer it -- and the point
 * of this delivery is to find out what the driver does when it finally gets
 * the interrupt it has been waiting for. Repeat delivery and the transfer
 * lists come after that answer, not before it.
 */
/* One service of the three lists: what retires goes on one done queue.
 * Returns 0 when the driver still owes an acknowledgement and nothing was
 * walked. The caller holds s_list_busy. */
static int ohci_service_lists(OhciController *hc, uint32_t control)
{
    uint32_t pass_done = 0;     /* this pass's done queue, newest first */

    /* Be the bus master. ControlListEnable in HcControl says the driver
     * wants the list walked; ControlListFilled says it has put something
     * on it. Walking on the tick rather than only when CLF is written
     * costs a read of a guest dword and means a descriptor queued without
     * rewriting CLF is still moved -- which is legal, and drivers do it. */
    /* Not while the driver still owes us an acknowledgement.
     *
     * HccaDoneHead belongs to the driver from the moment WDH is set
     * until it clears it. Writing a second done list over the first
     * loses every descriptor on it -- the driver walks a chain whose
     * links now point into the new list, and the structures it keeps
     * alongside go with it. At a twenty-millisecond tick that overlap
     * was rare enough to look like bad luck; at four it corrupted the
     * host controller's pending list within a second or two of the
     * gamepad's reports starting. Leaving the descriptors on their
     * endpoints for another pass costs a few milliseconds of latency
     * and is what the controller is specified to do. */
    if (hc->reg[HcInterruptStatus / 4] & INTR_WDH)
        return 0;

    /* Before the walk: a list-filled bit written while it runs is the next
     * walk's. */
    __atomic_store_n(&s_list_kick, 0, __ATOMIC_RELEASE);

    /* PeriodicListEnable, bit 2 of HcControl. */
    if (control & 0x04u) {
        if (!hc->ple_seen) {
            hc->ple_seen = 1;
            fprintf(stderr, "  [OHCI%d] periodic list enabled "
                    "(HcControl=%08X HCCA=%08X)\n",
                    hc->index, control, hc->reg[HcHCCA / 4]);
            fflush(stderr);
        }
        ohci_run_periodic_list(hc, &pass_done);
    }

    /* BulkListEnable, bit 5. Nothing on this device uses bulk, but the
     * list is walked the same way and a driver that puts a transfer
     * there is owed the same service. */
    if ((control & 0x20u)
     && guest_ok(hc->reg[HcBulkHeadED / 4] & ED_PTR_MASK, 16)) {
        if (ohci_walk_eds(hc, hc->reg[HcBulkHeadED / 4] & ED_PTR_MASK,
                          &pass_done))
            __atomic_fetch_and(&hc->reg[HcCommandStatus / 4], ~0x04u,
                               __ATOMIC_ACQ_REL);   /* BLF consumed */
    }

    if ((control & 0x10u)
     && guest_ok(hc->reg[HcControlHeadED / 4] & ED_PTR_MASK, 16)) {
        if (ohci_run_control_list(hc, &pass_done))
            __atomic_fetch_and(&hc->reg[HcCommandStatus / 4], ~0x02u,
                               __ATOMIC_ACQ_REL);   /* CLF consumed */
    }

    /* One done queue per pass, covering all three lists.
     *
     * The lists used to publish one after another, so the control list
     * wrote HccaDoneHead straight over what the periodic list had just
     * put there. That stayed invisible until a title used both at once:
     * Burnout 3 sends its pad a rumble report (SET_REPORT, 21 09) on the
     * control pipe every frame once its menus are up, the input report
     * completing in the same pass was lost, and the driver -- which
     * re-arms the interrupt endpoint from that completion -- stopped
     * polling the pad. A real controller accumulates everything that
     * retires in a frame and writes the queue back once; so does this. */
    if (pass_done)
        ohci_publish_done(hc, pass_done);
    return 1;
}

/* Frames a pass could not move the clock by, because the guest's side held
 * the lists (below). Only the controller thread touches it. Capped below
 * 0x8000 so that one advance still crosses bit 15 at most once and
 * FrameNumberOverflow stays exact; in practice it is one tick. */
static uint32_t s_frames_owed;
#define OHCI_FRAMES_OWED_MAX  0x4000u

/* One controller pass's lists, then its frame clock, both under s_list_busy.
 * Returns 1 when the pass walked and moved the clock, 0 when the guest's
 * side was walking (xbox_OhciCatchUp): then this pass has nothing left to do
 * on the lists, and its frames go to the next one.
 *
 * The frame clock at the end of the pass, after the done queue is
 * published, not before the walk: StartOfFrame is how a driver knows the
 * controller has let go of an ED it skipped (set sKip, wait for SF, then
 * unlink or rewrite HeadP). Raised before the walk, it told the driver a
 * pass was over while that pass was still about to read the ED. Raised
 * here, every pass that could have seen the ED unskipped has finished.
 *
 * And still holding the lists (XBA-329). Raised after list_leave, or by a
 * pass that found them busy, SF could fall in the middle of a guest-side
 * walk that read the ED before the driver set sKip and is about to act on
 * it: the driver unlinks or frees the ED under that walk. It happened in 3 of
 * 80 SpikeOut boots (XBA-327), harmlessly there. Holding s_list_busy from the
 * walk through the advance means no walk is in progress when SF goes up, and
 * any walk that starts after it sees sKip.
 *
 * INTR_SF was defined and never raised, and HcFmNumber only moved when
 * something read it. That is enough for a driver that polls, and not enough
 * for one that waits: USB enumeration is full of delays counted in frames
 * -- the recovery time after SET_ADDRESS is the first -- and the Xbox stack
 * enables StartOfFrame precisely to count them. Without a frame ever
 * starting, enumeration stops one transfer past SET_ADDRESS with the driver
 * waiting for time to pass.
 *
 * OHCI_TICK_MS frames a tick because a frame is 1 ms and this loop sleeps
 * that long. The count is what drivers compare; the rate is what they feel,
 * and both are closer to right this way than a counter that never moves. */
static int ohci_pass_lists_and_frame(OhciController *hc, uint32_t control)
{
    uint32_t frames = s_frames_owed + OHCI_TICK_MS;

    if (!list_try()) {
        s_frames_owed = frames < OHCI_FRAMES_OWED_MAX ? frames
                                                      : OHCI_FRAMES_OWED_MAX;
        return 0;
    }
    s_frames_owed = 0;
    ohci_service_lists(hc, control);
    ohci_frame_advance(hc, frames);
    list_leave();
    return 1;
}

void xbox_OhciControlHeadForTest(uint32_t ed)
{
    s_hc[0].reg[HcControlHeadED / 4] = ed;
}

int xbox_OhciControllerPassForTest(uint32_t control)
{
    return ohci_pass_lists_and_frame(&s_hc[0], control);
}

int xbox_OhciGuestWalkForTest(uint32_t control, uint32_t *frame)
{
    OhciController *hc = &s_hc[0];
    uint32_t before, after;

    if (!list_try())
        return -1;
    before = hc->reg[HcFmNumber / 4];
    if (frame)
        *frame = before;
    ohci_service_lists(hc, control);
    after = hc->reg[HcFmNumber / 4];
    list_leave();
    return before != after;
}

static void ohci_isr_on_holder(void);

/* RECOMP_OHCI_CATCHUP=0: the controller thread alone, as before (an A/B
 * switch for one release). Turns off both guest-side entries below. */
static int catchup_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *v = getenv("RECOMP_OHCI_CATCHUP");
        on = !(v && *v == '0');
    }
    return on;
}

/* Held between passes (a test, or a save state's hold), or four ticks late. */
static int controller_overdue(void)
{
    return __atomic_load_n(&s_test_held, __ATOMIC_ACQUIRE)
        || xbox_HostNowNs() - __atomic_load_n(&s_tick_ns, __ATOMIC_RELAXED)
           >= OHCI_OVERDUE_NS;
}

/* A save state holds the controller (xbox_OhciStateHold): its capture reads
 * guest memory and the register file, and no walk may change them meanwhile. */
static volatile int s_state_hold;

/* The walk from the guest's side, and the interrupt it owes. The caller has
 * checked that the controller is overdue. Returns 1 when the lists were
 * walked. */
static int ohci_catch_up_walk(void)
{
    OhciController *hc = &s_hc[s_device_hc];
    uint32_t control, enable;

    if (__atomic_load_n(&s_state_hold, __ATOMIC_ACQUIRE))
        return 0;
    control = hc->reg[HcControl / 4];
    enable  = hc->reg[HcInterruptEnable / 4];
    /* Not operational, or the driver's ISR has masked the controller and its
     * DPC has not run yet: that DPC is drained at this same release point,
     * and the next one comes back here. */
    if ((control & 0xC0u) != 0x80u || !(enable & INTR_MIE))
        return 0;
    if (!list_try())
        return 0;
    ohci_service_lists(hc, control);
    list_leave();
    if (hc->reg[HcInterruptStatus / 4] & enable & 0x7Fu) {
        long n = __atomic_add_fetch(&s_catchups, 1, __ATOMIC_RELAXED);
        if (n <= 3 || (n & (n - 1)) == 0) {
            fprintf(stderr, "  [OHCI%d] controller thread %llu ms overdue; "
                    "lists serviced on the guest thread (%ld so far)\n",
                    hc->index, (unsigned long long)
                    ((xbox_HostNowNs() - __atomic_load_n(&s_tick_ns,
                                                         __ATOMIC_RELAXED))
                     / 1000000ull), n);
            fflush(stderr);
        }
        s_posting_hc = hc->index;
        xbox_IrqSetHandler(XBOX_IRQ_OHCI, ohci_isr_on_holder);
        xbox_IrqRaiseHere(XBOX_IRQ_OHCI);
    }
    return 1;
}

/* The guest's side of the lists (see s_list_kick). Called by kernel_hal.c on
 * a guest thread at its release point, with safe points on. Nothing happens
 * unless the driver has filled a list and the controller thread is four
 * ticks overdue, so a host that schedules the controller thread on time
 * never comes past the second test. The frame clock stays the controller
 * thread's. */
void xbox_OhciCatchUp(void)
{
    if (!__atomic_load_n(&s_list_kick, __ATOMIC_RELAXED))
        return;
    if (!catchup_on() || !controller_overdue())
        return;
    ohci_catch_up_walk();
}

/* A control or bulk list with a transfer descriptor queued on an endpoint
 * the controller would service (not skipped, not halted, HeadP != TailP). */
static int ohci_list_queued(uint32_t ed)
{
    int guard = 0;

    while (guest_ok(bus_resolve(ed), 16) && ++guard < 64) {
        uint32_t head = rd32(ed + 8);
        if (!(rd32(ed) & ED_SKIP) && !(head & ED_HEAD_HALT)
            && (head & ED_PTR_MASK)
            && (head & ED_PTR_MASK) != (rd32(ed + 4) & ED_PTR_MASK))
            return 1;
        ed = rd32(ed + 12) & ED_PTR_MASK;
    }
    return 0;
}

/* The entry for a timed guest wait about to time out (kernel_hal.c,
 * xbox_IrqServiceTimedWait; kernel.h xbox_IrqSetWaitCatchUpHook). Owed is
 * a list kick not walked yet, or a control or bulk descriptor still queued:
 * a waiter blocked since it wrote ControlListFilled made no release point,
 * and by the time it times out the kick may have been consumed by a pass
 * that the driver's queue raced. Either with the controller thread overdue
 * or held. run=0 only asks (2: a save state holds the controller, its
 * capture the gate); run=1 walks (under the gate, never during a save
 * state's capture: that holds the gate too). */
static int ohci_wait_catch_up(int run)
{
    OhciController *hc = &s_hc[s_device_hc];
    uint32_t control = hc->reg[HcControl / 4];

    if (!catchup_on())
        return -1;
    if ((control & 0xC0u) != 0x80u || !controller_overdue())
        return 0;
    if (!__atomic_load_n(&s_list_kick, __ATOMIC_RELAXED)
        && !((control & 0x10u)
             && ohci_list_queued(hc->reg[HcControlHeadED / 4] & ED_PTR_MASK))
        && !((control & 0x20u)
             && ohci_list_queued(hc->reg[HcBulkHeadED / 4] & ED_PTR_MASK)))
        return 0;
    if (!run)
        return __atomic_load_n(&s_state_hold, __ATOMIC_ACQUIRE) ? 2 : 1;
    return ohci_catch_up_walk();
}

int xbox_OhciHoldControllerForTest(int hold)
{
    int t;
    __atomic_store_n(&s_test_hold, hold ? 1 : 0, __ATOMIC_RELEASE);
    if (!hold)
        return 1;
    for (t = 0; t < 2000; t++) {         /* a pass is OHCI_TICK_MS apart */
        if (__atomic_load_n(&s_test_held, __ATOMIC_ACQUIRE))
            return 1;
        Sleep(1);
    }
    return 0;
}

int xbox_OhciControllerLate(uint32_t *late_ms)
{
    uint64_t now, tick;
    int held;

    if (late_ms)
        *late_ms = 0;
    if (!s_enabled || !__atomic_load_n(&s_thread_running, __ATOMIC_ACQUIRE))
        return -1;
    held = __atomic_load_n(&s_test_hold, __ATOMIC_ACQUIRE) || __atomic_load_n(&s_test_held, __ATOMIC_ACQUIRE);
    tick = __atomic_load_n(&s_tick_ns, __ATOMIC_RELAXED);
    now = xbox_HostNowNs();
    if (late_ms && now > tick)
        *late_ms = (uint32_t)((now - tick) / 1000000ull);
    if (held)
        return 2;
    return now > tick && now - tick >= OHCI_OVERDUE_NS;
}

static DWORD WINAPI ohci_thread(LPVOID unused)
{
    /* This thread calls recompiled code, so it needs what any thread running
     * recompiled code needs: its own TIB. The guest register set is already
     * thread-local and the ISR gets a worker stack, but fs:[0] is the SEH
     * chain head and fs:[4] reaches the CRT's per-thread data -- and a guest
     * function with an SEH prologue on a thread whose g_fs_base is zero
     * dereferences null before it executes a line of its own body. That is
     * what killed the process here, two interrupts in, with no fault report
     * because the fault was in the runtime rather than in the title. */
    unsigned waited = 0;
    uint64_t born_ns = xbox_HostNowNs();
    int plugged = 0;
    uint32_t last_status = 0;
    unsigned repeats = 0;
    unsigned held_off = 0;
    int      held_off_warned = 0, held_off_forced = 0, gated = 0;
    int      no_report_warned = 0;
    unsigned long mie_off_since = 0;    /* GetTickCount when MIE went off */
    int      mie_warned = 0, mie_warnings = 0;
    unsigned last_ack = 0;
    unsigned wanted = 0, wanted_age = 0;

    (void)unused;
    xbox_HostThreadFloat("usb");        /* off the guest's core while a GPU back end draws (XBA-305) */
    {
        uint32_t tib = xbox_AllocThreadTib();
        if (!tib) {
            fprintf(stderr, "  [OHCI0] no TIB for the controller thread; "
                            "not delivering interrupts\n");
            fflush(stderr);
            return 0;
        }
        g_fs_base = tib;
    }
    __atomic_store_n(&s_tick_ns, xbox_HostNowNs(), __ATOMIC_RELAXED);
    xbox_IrqSetCatchUpHook(xbox_OhciCatchUp);
    xbox_IrqSetWaitCatchUpHook(ohci_wait_catch_up);
    __atomic_store_n(&s_thread_running, 1, __ATOMIC_RELEASE);

    for (;;) {
        OhciController *hc = &s_hc[s_device_hc];
        uint32_t control, enable, status;

        Sleep(OHCI_TICK_MS);
        if (__atomic_load_n(&s_test_hold, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&s_test_held, 1, __ATOMIC_RELEASE);
            continue;
        }
        __atomic_store_n(&s_test_held, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&s_tick_ns, xbox_HostNowNs(), __ATOMIC_RELAXED);
        control = hc->reg[HcControl / 4];
        enable  = hc->reg[HcInterruptEnable / 4];

        /* Operational is HCFS == 10b in bits 7:6. Interrupting a controller
         * the driver has not started yet is not a test of anything. */
        if ((control & 0xC0u) != 0x80u) {
            /* However long it takes: a title may show its logos, or load for
             * a while on a slow device, before it calls XInitDevices. This
             * thread used to end after 1500 passes, 6 s, and the title then
             * had no pad for the rest of the session. */
            if (waited < 1500)
                waited++;
            else
                Sleep(OHCI_IDLE_MS);
            continue;
        }
        /* A pad that stopped reporting, said once. Input dying mid-session
         * looks the same from the title whatever the cause -- the driver
         * stopped re-arming, the interrupt ED halted, a done queue was lost --
         * so the line carries the endpoint's state at the moment it is
         * noticed. Only after a first report: a title that has not opened
         * its pad yet is not a pad that stopped. Before the MIE check below:
         * a driver whose DPC never came back leaves MIE masked, and that is
         * the case most worth a line. */
        if (s_last_report_ms && !no_report_warned
            && (unsigned long)GetTickCount() - s_last_report_ms >= 5000) {
            uint32_t e = s_last_report_ed;
            no_report_warned = 1;
            fprintf(stderr, "  [OHCI%d] WARNING: pad plugged but no input "
                    "report completed for 5 s (ED %08X info=%08X head=%08X "
                    "tail=%08X; ien=%08X ists=%08X)\n", hc->index, e, rd32(e),
                    rd32(e + 8), rd32(e + 4), enable,
                    hc->reg[HcInterruptStatus / 4]);
            fflush(stderr);
        }

        /* MIE masked for long with a pad plugged. The driver's ISR masks it
         * and its DPC unmasks it once the done queue is processed (Fable's
         * sub_008757CD / sub_00875EA1), so a mask that outlives a couple of
         * seconds is a DPC that never ran or never returned -- and nothing
         * below runs while it lasts: no walk, no stats, no frame clock. Say
         * so, naming the deferred routine running now if there is one. */
        if (!(enable & INTR_MIE)) {
            unsigned long now = (unsigned long)GetTickCount();
            if (!plugged) {
                /* bring-up: not ours to judge */
            } else if (!mie_off_since) {
                mie_off_since = now ? now : 1;
            } else if (!mie_warned && now - mie_off_since >= 2000
                       && mie_warnings < 5) {
                uint32_t routine = 0;
                unsigned long ran = 0;
                mie_warned = 1;
                mie_warnings++;
                if (xbox_DpcRunning(&routine, &ran))
                    fprintf(stderr, "  [OHCI%d] WARNING: interrupts masked "
                            "(MIE off) for %lu ms with a pad plugged; DPC "
                            "0x%08X running for %lu ms (ists=%08X)\n",
                            hc->index, now - mie_off_since, routine, ran,
                            hc->reg[HcInterruptStatus / 4]);
                else
                    fprintf(stderr, "  [OHCI%d] WARNING: interrupts masked "
                            "(MIE off) for %lu ms with a pad plugged; no DPC "
                            "running (DPCs pending: %d, ists=%08X)\n",
                            hc->index, now - mie_off_since, xbox_DpcPending(),
                            hc->reg[HcInterruptStatus / 4]);
                fflush(stderr);
            }
            continue;
        }
        if (mie_warned) {
            fprintf(stderr, "  [OHCI%d] interrupts unmasked again after "
                    "%lu ms\n", hc->index,
                    (unsigned long)GetTickCount() - mie_off_since);
            fflush(stderr);
        }
        mie_off_since = 0;
        mie_warned = 0;

        /* Plug the device in once, after the driver is running and listening.
         * Presenting it earlier does not work: the driver clears the connect
         * change during its own bring-up scan, and a reset clears interrupt
         * status, so a device that was always there is one that never
         * arrives. */
        /* Which port a pad appears on decides which controller slot XAPI
         * gives it, and a title that reads "player 1" without asking which
         * port pressed Start looks at slot 0: pad n goes on port_of(n), so
         * pad 0 is root port 3 (index 2), controller port 1, with four ports.
         *
         * Then the pads follow the controllers (XBA-123): plugged in one at a
         * time as they come, pulled out a second after they go, each on its
         * own port (usb_hotplug.h). The wanted set is asked for every
         * twelfth pass (about 50 ms): it locks the host's joysticks. The
         * first event waits for the root hub interrupt to be enabled. */
        if (plugged || (enable & INTR_RHSC)) {
            int pad, ev;
            if (!plugged || ++wanted_age >= 12) {
                wanted = hotplug_wanted();
                wanted_age = 0;
            }
            ev = ohci_hotplug(hc, wanted, (unsigned long)GetTickCount(), &pad);
            if (ev > 0 && !plugged) {
                plugged = 1;
                fprintf(stderr, "  [OHCI0] operational after %u ms; device "
                                "arriving on port %u\n",
                        (unsigned)((xbox_HostNowNs() - born_ns) / 1000000u), port_of(pad) + 1);
                fflush(stderr);
            }
        }

        /* The lists and the frame clock (ohci_pass_lists_and_frame). */
        ohci_pass_lists_and_frame(hc, control);

        /* Level-triggered, which is what OHCI is: while an enabled source is
         * set, the line is asserted. The handler clears the status bit, so
         * this stops on its own -- and if it ever does not, the cap below says
         * so rather than spinning the ISR forever. */
        status = hc->reg[HcInterruptStatus / 4] & enable & 0x7Fu;
        if (!status)
            continue;

        /* (Without safe points only, below.) Bounded, because the mask
         * is a model and not the hardware.
         *
         * The depth is a count of raise/lower pairs across every thread, and
         * one unmatched raise anywhere leaves the gate shut for the rest of
         * the run -- which is how this first showed up: no interrupt was ever
         * delivered and enumeration stopped at two empty control EDs. Real
         * hardware is never masked for 80 ms, so past that the line is
         * asserted anyway. The common case still holds the ISR out of the
         * guest's critical section; the pathological case costs a delay
         * instead of the device. */
        /* The one-CPU gate, as the APU model takes it: when free, no thread
         * at DISPATCH_LEVEL, DPC or KeSynchronizeExecution routine runs
         * beside the ISR; when held, the interrupt is posted to the holder
         * (xbox_IrqPost) and this pass goes on. The line stays up, so the
         * next pass posts again (coalesced) until the ISR has run. */
        xbox_IrqSetHandler(XBOX_IRQ_OHCI, ohci_isr_on_holder);
        s_posting_hc = hc->index;
        if (xbox_IrqSafePointsOn()) {
            int how = xbox_IrqPost(XBOX_IRQ_OHCI);
            if (how == XBOX_IRQ_POSTED)
                continue;               /* a post is not a delivery */
            gated = (how == XBOX_IRQ_GATED);
            if (!gated)
                xbox_IrqNoteUngated(XBOX_IRQ_OHCI);
        } else {
            /* No gate (the default): held off while a guest thread is at
             * raised IRQL; RECOMP_IRQ_SAFE_POINTS=0 under the gate: held off
             * while the gate is. Then beside the holder either way. Without
             * the gate the try always succeeds and the leave takes nothing. */
            gated = xbox_DispatchGateOn() ? xbox_DispatchGateTryEnter()
                                          : !xbox_IrqlBlocksInterrupts();
            if (!gated && ++held_off <= OHCI_IRQ_HOLDOFF) {
                if (!held_off_warned) {
                    held_off_warned = 1;
                    fprintf(stderr, "  [OHCI%d] irq held off by guest IRQL "
                            "(depth %d, status=0x%02X)\n",
                            hc->index, xbox_IrqlRaisedCount(), status);
                    fflush(stderr);
                }
                continue;
            }
            if (held_off > OHCI_IRQ_HOLDOFF && !held_off_forced) {
                held_off_forced = 1;
                fprintf(stderr, "  [OHCI%d] guest IRQL never dropped (depth %d); "
                        "delivering anyway\n", hc->index, xbox_IrqlRaisedCount());
                fflush(stderr);
            }
            if (!gated)
                xbox_IrqNoteUngated(XBOX_IRQ_OHCI);
            held_off = 0;
        }

        /* A stuck source is one the handler never clears. Repeating the
         * same status value is not that.
         *
         * This counted deliveries of an unchanged status and gave up at
         * 200, and a working gamepad trips that in two seconds: the pad
         * reports at 100 Hz, every report completes a transfer descriptor,
         * every completion raises WritebackDoneHead, and every one of them
         * is the same status value. The driver was acknowledging each one
         * -- 141 writes to HcInterruptStatus in the run this was found on
         * -- and the count climbed anyway, because nothing reset it.
         *
         * What distinguishes the two is whether the driver wrote the
         * register at all between one delivery and the next. */
        if (status == last_status && hc->ack_seq == last_ack) {
            if (++repeats > 200) {
                fprintf(stderr, "  [OHCI%d] status %08X delivered 200 times "
                                "with no acknowledgement; stopping\n",
                        hc->index, status);
                fflush(stderr);
                if (gated)
                    xbox_DispatchGateLeave();
                break;
            }
        } else {
            last_status = status;
            last_ack    = hc->ack_seq;
            repeats     = 0;
        }
        ohci_raise(hc, status);
        if (gated)
            xbox_DispatchGateLeave();
    }
    __atomic_store_n(&s_thread_running, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_test_held, 0, __ATOMIC_RELEASE);
    return 0;
}

void xbox_OhciInit(void)
{
    static int done;

    if (done)
        return;
    done = 1;

    /* Opt-in. Without a descriptor list walker behind it a driver that finds
     * a port has nothing to enumerate, so this must not change how a title
     * behaves until the rest of it exists. */
    {
        /* "0" is off too (XBA-106: on by default through recomp_xdk_defaults). */
        const char *on = getenv("RECOMP_USB");
        if (!on || !*on || *on == '0')
            return;
    }

    s_enabled = 1;
    s_trace   = getenv("RECOMP_USB_TRACE") != NULL;
    {
        const char *hcspec = getenv("RECOMP_USB_HC");
        const char *ndpspec = getenv("RECOMP_USB_NDP");
        s_device_hc = (hcspec && atoi(hcspec) == 1) ? 1 : 0;
        const char *padspec = getenv("RECOMP_USB_PADS");
        if (ndpspec) {
            int n = atoi(ndpspec);
            if (n >= 1 && n <= 4) s_ndp = (unsigned)n;
        }
        const char *pspec = getenv("RECOMP_USB_PORT");
        if (padspec) {
            int n = atoi(padspec);
            if (n >= 1 && n <= USB_GAMEPAD_MAX) s_npads = n;
        }
        if ((unsigned)s_npads > s_ndp)
            s_ndp = (unsigned)s_npads;      /* a port for every pad */
        s_first_port = pspec ? (unsigned)atoi(pspec) : (s_ndp >= 4 ? 2u : 0u);
        if (s_first_port >= s_ndp)
            s_first_port = s_ndp - 1u;
        /* One pad per root port at most. */
        usb_hotplug_init(&s_hotplug, (1u << s_ndp) - 1u);
        if (s_npads > 0)
            fprintf(stderr, "  OHCI: RECOMP_USB_PADS=%d: that many pads, always plugged\n", s_npads);
        else
            fprintf(stderr, "  OHCI: pads follow the controllers connected (RECOMP_USB_PADS=n for a fixed count)\n");
    }
#if !defined(OHCI_TRAP_WIN32) && !defined(OHCI_TRAP_POSIX)
    /* No decoder for this host's instructions, so a trapped access could not
     * be answered. Leave the aperture as plain memory -- the title then sees
     * no controller, exactly as with RECOMP_USB unset -- and say so. */
    s_enabled = 0;
    fprintf(stderr, "  OHCI: no trapped-MMIO decoder for this host; "
                    "USB controllers disabled\n");
    fflush(stderr);
    return;
#endif

    ohci_reset(&s_hc[0], XBOX_OHCI0_BASE, 0);
    ohci_reset(&s_hc[1], XBOX_OHCI1_BASE, 1);

    /* The registers have to fault to be answered. The MCPX aperture is mapped
     * as plain committed memory, so both blocks are made inaccessible here and
     * the title's fault handler (a VEH on Windows, a SIGBUS/SIGSEGV handler on
     * POSIX) routes the faults back to xbox_OhciHandleMmio. On a host whose
     * page is larger than a block (16 KB on macOS arm64) the protection covers
     * the whole page; nothing else lives in it.
     *
     * A failed protect switches the model off rather than leaving it half on:
     * a controller whose registers read as zero out of RAM is exactly the
     * situation this exists to end, and it would look identical. */
    {
        ptrdiff_t off = xbox_GetMemoryOffset();
        int i;

        if (!off) {
            s_enabled = 0;
            fprintf(stderr, "  OHCI: guest memory not mapped yet; disabled\n");
            return;
        }
        for (i = 0; i < 2; i++) {
            DWORD old_protect;
            LPVOID at = (LPVOID)((uintptr_t)off + s_hc[i].base);
            if (!VirtualProtect(at, host_trap_bytes(XBOX_OHCI_SIZE),
                                PAGE_NOACCESS, &old_protect)) {
                s_enabled = 0;
                fprintf(stderr, "  OHCI: cannot trap 0x%08X (error %lu); "
                                "disabled\n", s_hc[i].base,
                                (unsigned long)GetLastError());
                return;
            }
        }
    }

    fprintf(stderr, "  OHCI: two controllers at 0x%08X and 0x%08X, "
                    "%d ports each, one device on HC0 port 1\n",
            XBOX_OHCI0_BASE, XBOX_OHCI1_BASE, OHCI_PORTS);
    fflush(stderr);

    {
        HANDLE th = CreateThread(NULL, 0, ohci_thread, NULL, 0, NULL);
        if (th)
            CloseHandle(th);
    }
}

static OhciController *hc_for(uint32_t va)
{
    int i;

    if (!s_enabled)
        return NULL;
    for (i = 0; i < 2; i++)
        if (va >= s_hc[i].base && va < s_hc[i].base + XBOX_OHCI_SIZE)
            return &s_hc[i];
    return NULL;
}

int xbox_OhciOwnsAddress(uint32_t xbox_va)
{
    return hc_for(xbox_va) != NULL;
}

#if defined(OHCI_TRAP_POSIX) || defined(OHCI_TRAP_WIN32)
/* Both decoders hand over 8-byte accesses whole (ldr/str x or a d register
 * on A64, a REX.W mov on x86-64); the registers are 32-bit, so an 8-byte
 * access is two of them. */
static uint64_t ohci_read_split(void *dev, uint32_t off, int size)
{
    if (size == 8)
        return ohci_read(dev, off, 4) | (ohci_read(dev, off + 4, 4) << 32);
    return ohci_read(dev, off, size);
}

static void ohci_write_split(void *dev, uint32_t off, uint64_t val, int size)
{
    if (size == 8) {
        ohci_write(dev, off, (uint32_t)val, 4);
        ohci_write(dev, off + 4, val >> 32, 4);
        return;
    }
    ohci_write(dev, off, val, size);
}
#endif

int xbox_OhciHandleMmio(void *ctx, uint32_t xbox_va)
{
#if defined(OHCI_TRAP_POSIX)
    ucontext_t *uc = (ucontext_t *)ctx;
    OhciController *hc = hc_for(xbox_va);
    int ok;

    if (!hc)
        return 0;
#if defined(__aarch64__)
    ok = mmio_emulate_a64(uc, xbox_va - hc->base, hc,
                          ohci_read_split, ohci_write_split);
#else
    ok = mmio_emulate_x86_64(uc, xbox_va - hc->base, hc,
                             ohci_read_split, ohci_write_split);
#endif
    /* stdio in a signal handler, deliberately: see apu_mmio_hook.c. */
    if (!ok && hc->decode_fail++ < 20) {
        fprintf(stderr, "  [OHCI%d] undecoded access at +0x%03X: insn %08X\n",
                hc->index, xbox_va - hc->base,
                *(const uint32_t *)(uintptr_t)MMIO_CTX_PC(uc));
        fflush(stderr);
    }
    return ok;
#elif defined(OHCI_TRAP_WIN32)
    OhciController *hc = hc_for(xbox_va);
    int ok;

    if (!hc)
        return 0;
    ok = mmio_emulate((PCONTEXT)ctx, xbox_va - hc->base, hc,
                      ohci_read_split, ohci_write_split);
    if (!ok && hc->decode_fail++ < 20) {
        const uint8_t *ip = (const uint8_t *)((PCONTEXT)ctx)->Rip;
        fprintf(stderr, "  [OHCI%d] undecoded access at +0x%03X: "
                        "%02X %02X %02X %02X %02X %02X\n",
                hc->index, xbox_va - hc->base,
                ip[0], ip[1], ip[2], ip[3], ip[4], ip[5]);
        fflush(stderr);
    }
    return ok;
#else
    (void)ctx; (void)xbox_va;
    return 0;
#endif
}

void xbox_OhciReport(void)
{
    int i;

    if (!s_enabled)
        return;
    for (i = 0; i < 2; i++)
        fprintf(stderr, "  [OHCI%d] %u reads, %u writes, %u undecoded; "
                        "HcControl=%08X HcIntStatus=%08X port1=%08X\n",
                i, s_hc[i].reads, s_hc[i].writes, s_hc[i].decode_fail,
                s_hc[i].reg[HcControl / 4],
                s_hc[i].reg[HcInterruptStatus / 4],
                s_hc[i].reg[HcRhPortStatus1 / 4]);
    fflush(stderr);
}

/* ---- save states (XBA-248, kernel/xbox_dev_state.h) --------------------
 *
 * Both register files (with the read counts the frame number is derived
 * from), the control pipes' state per pad, the pads' addresses and
 * configurations, which pads are plugged and the hotplug's bookkeeping, the
 * addresses of pads pulled out, a list kick not walked yet, and each pad's
 * rumble. Taken with the controller thread held between passes and no list
 * walk in progress. After a load the pads re-attach to the host's current
 * pads by themselves: the controller thread's next hotplug decision plugs
 * or pulls the difference, as when a controller comes or goes. */
#define OHCI_STATE_MAGIC 0x3149484Fu          /* "OHI1" */

int xbox_OhciStateHold(int hold)
{
    /* No controller thread (USB off, it gave up waiting for the driver, a test): nothing to hold, at once. */
    int r;

    if (!s_enabled || (hold && !__atomic_load_n(&s_thread_running, __ATOMIC_ACQUIRE)))
        return 0;
    if (hold)
        __atomic_store_n(&s_state_hold, 1, __ATOMIC_RELEASE);
    r = xbox_OhciHoldControllerForTest(hold);
    if (!hold)
        __atomic_store_n(&s_state_hold, 0, __ATOMIC_RELEASE);
    return r;
}

int xbox_OhciStateCapture(XdsWriter *w)
{
    uint8_t addr[USB_GAMEPAD_MAX], conf[USB_GAMEPAD_MAX];
    int i, spins = 0;

    xds_put_u32(w, OHCI_STATE_MAGIC);
    xds_put_u32(w, (uint32_t)s_enabled);
    if (!s_enabled)
        return !w->err;
    while (!list_try()) {
        if (++spins > 2000)
            return 0;                  /* a walk that never ends: refuse */
        Sleep(1);
    }
    xds_put_u32(w, (uint32_t)s_device_hc);
    xds_put_u32(w, s_ndp);
    for (i = 0; i < 2; i++) {
        xds_put_blob(w, s_hc[i].reg, sizeof s_hc[i].reg);
        xds_put_u32(w, s_hc[i].reads);
        xds_put_u32(w, (uint32_t)s_hc[i].periodic_seen);
        xds_put_u32(w, (uint32_t)s_hc[i].ple_seen);
    }
    xds_put_blob(w, g_setup_pending_, sizeof g_setup_pending_);
    xds_put_blob(w, g_setup_, sizeof g_setup_);
    xds_put_blob(w, g_ctrl_buf_, sizeof g_ctrl_buf_);
    xds_put_blob(w, g_ctrl_len_, sizeof g_ctrl_len_);
    xds_put_blob(w, g_ctrl_sent_, sizeof g_ctrl_sent_);
    usb_gamepad_state_get(addr, conf);
    xds_put_blob(w, addr, sizeof addr);
    xds_put_blob(w, conf, sizeof conf);
    xds_put_u32(w, __atomic_load_n(&s_present, __ATOMIC_ACQUIRE));
    for (i = 0; i < 4; i++)
        xds_put_u32(w, __atomic_load_n(&s_gone_addr[i], __ATOMIC_RELAXED));
    xds_put_blob(w, &s_hotplug, sizeof s_hotplug);
    xds_put_u32(w, (uint32_t)__atomic_load_n(&s_list_kick, __ATOMIC_ACQUIRE));
    xds_put_blob(w, s_rumble, sizeof s_rumble);
    list_leave();
    return !w->err;
}

int xbox_OhciStateRestore(XdsReader *r, uint32_t version)
{
    uint32_t reg[2][OHCI_REG_MAX / 4], reads[2], pseen[2], plseen[2];
    uint32_t setup_pending[USB_GAMEPAD_MAX], present, gone[4], kick;
    UsbSetup setup[USB_GAMEPAD_MAX];
    uint8_t ctrl_buf[USB_GAMEPAD_MAX][64], addr[USB_GAMEPAD_MAX], conf[USB_GAMEPAD_MAX];
    int ctrl_len[USB_GAMEPAD_MAX], ctrl_sent[USB_GAMEPAD_MAX];
    UsbHotplug hp;
    uint16_t rumble[USB_GAMEPAD_MAX][2];
    int i, spins = 0;

    if (version != XDS_USB_VERSION || xds_get_u32(r) != OHCI_STATE_MAGIC) {
        xds_fail(r);
        return 0;
    }
    if (!xds_get_u32(r))
        return !r->err;                /* captured with USB off: nothing to restore */
    /* Read whole before anything changes: a refused state leaves the model as it was. */
    if (!s_enabled || xds_get_u32(r) != (uint32_t)s_device_hc || xds_get_u32(r) != s_ndp) {
        xds_fail(r);
        return 0;
    }
    for (i = 0; i < 2; i++) {
        xds_get_blob(r, reg[i], sizeof reg[i]);
        reads[i] = xds_get_u32(r);
        pseen[i] = xds_get_u32(r);
        plseen[i] = xds_get_u32(r);
    }
    xds_get_blob(r, setup_pending, sizeof setup_pending);
    xds_get_blob(r, setup, sizeof setup);
    xds_get_blob(r, ctrl_buf, sizeof ctrl_buf);
    xds_get_blob(r, ctrl_len, sizeof ctrl_len);
    xds_get_blob(r, ctrl_sent, sizeof ctrl_sent);
    xds_get_blob(r, addr, sizeof addr);
    xds_get_blob(r, conf, sizeof conf);
    present = xds_get_u32(r);
    for (i = 0; i < 4; i++)
        gone[i] = xds_get_u32(r);
    xds_get_blob(r, &hp, sizeof hp);
    kick = xds_get_u32(r);
    xds_get_blob(r, rumble, sizeof rumble);
    if (r->err)
        return 0;

    while (!list_try()) {
        if (++spins > 2000)
            return 0;
        Sleep(1);
    }
    for (i = 0; i < 2; i++) {
        memcpy(s_hc[i].reg, reg[i], sizeof reg[i]);
        s_hc[i].reads = reads[i];
        s_hc[i].periodic_seen = (int)pseen[i];
        s_hc[i].ple_seen = (int)plseen[i];
    }
    memcpy(g_setup_pending_, setup_pending, sizeof setup_pending);
    memcpy(g_setup_, setup, sizeof setup);
    memcpy(g_ctrl_buf_, ctrl_buf, sizeof ctrl_buf);
    memcpy(g_ctrl_len_, ctrl_len, sizeof ctrl_len);
    memcpy(g_ctrl_sent_, ctrl_sent, sizeof ctrl_sent);
    usb_gamepad_state_set(addr, conf);
    __atomic_store_n(&s_present, present, __ATOMIC_RELEASE);
    for (i = 0; i < 4; i++)
        __atomic_store_n(&s_gone_addr[i], gone[i], __ATOMIC_RELAXED);
    s_hotplug = hp;
    __atomic_store_n(&s_list_kick, (int)kick, __ATOMIC_RELEASE);
    memcpy(s_rumble, rumble, sizeof rumble);
    list_leave();

    /* The motors as the state had them, on whatever pad is there now (0 stops one running). */
    for (i = 0; i < USB_GAMEPAD_MAX; i++)
        if (present & (1u << i)) {
            XBOX_VIBRATION v;
            v.wLeftMotorSpeed = rumble[i][0];
            v.wRightMotorSpeed = rumble[i][1];
            xbox_InputSetState((DWORD)i, &v);
        }
    return 1;
}
