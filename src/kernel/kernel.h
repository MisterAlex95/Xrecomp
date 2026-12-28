/*
 * kernel.h - Xbox Kernel Replacement Layer
 *
 * Master header for the Xbox kernel function replacements.
 * Defines Xbox NT types, status codes, and all xbox_* function prototypes.
 *
 * The original Xbox kernel uses a subset of the Windows NT kernel API
 * with some Xbox-specific extensions. Key differences from Windows NT:
 *   - OBJECT_ATTRIBUTES.ObjectName is PANSI_STRING (not PUNICODE_STRING)
 *   - File paths use Xbox device notation (\Device\CdRom0\, D:\, T:\, etc.)
 *   - 32-bit x86 only, __stdcall calling convention for kernel functions
 *   - IRQL levels used for synchronization (simulated on Windows)
 */

#ifndef XBOX_KERNEL_H
#define XBOX_KERNEL_H

/*
 * NT type vocabulary. On Windows this resolves to <windows.h>; on Linux it
 * provides the same types natively (see src/platform/xbox_winnt.h).
 */
#include "platform/xbox_winnt.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Xbox NT Type Definitions
 * ============================================================================ */

typedef LONG NTSTATUS;
typedef UCHAR KIRQL, *PKIRQL;
typedef CCHAR KPROCESSOR_MODE;
typedef LONG KPRIORITY;

/* Processor modes.
 *
 * Enum constants, not #defines. "KernelMode" and "UserMode" are ordinary
 * words, and the Windows SDK uses both as struct member names: WINBOOL
 * KernelMode in <rpcasync.h>, and the KernelMode/UserMode bitfields of
 * SYSTEM_SUPPORTED_PROCESSOR_ARCHITECTURES_INFORMATION in <winnt.h>. An
 * object-like macro rewrites those declarations to "WINBOOL 0;" in any
 * translation unit that reaches an SDK header after this one -- which is
 * every kernel .c file under MinGW. Enum constants sit in the ordinary
 * identifier namespace; struct members have their own, so the names coexist.
 * The values are what they were. */
enum {
    KernelMode = 0,
    UserMode   = 1
};

/* IRQL levels (Xbox uses same NT IRQL model) */
#define PASSIVE_LEVEL   0
#define APC_LEVEL       1
#define DISPATCH_LEVEL  2

/*
 * NTSTATUS codes - guard each against Windows SDK redefinition.
 * winnt.h defines a few of these (STATUS_PENDING, STATUS_INVALID_HANDLE, etc.)
 */
#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS                  ((NTSTATUS)0x00000000L)
#endif
#ifndef STATUS_ABANDONED
#define STATUS_ABANDONED                ((NTSTATUS)0x00000080L)
#endif
#ifndef STATUS_ALERTED
#define STATUS_ALERTED                  ((NTSTATUS)0x00000101L)
#endif
#ifndef STATUS_TIMEOUT
#define STATUS_TIMEOUT                  ((NTSTATUS)0x00000102L)
#endif
#ifndef STATUS_PENDING
#define STATUS_PENDING                  ((NTSTATUS)0x00000103L)
#endif
#ifndef STATUS_BUFFER_OVERFLOW
#define STATUS_BUFFER_OVERFLOW          ((NTSTATUS)0x80000005L)
#endif
#ifndef STATUS_INFO_LENGTH_MISMATCH
#define STATUS_INFO_LENGTH_MISMATCH     ((NTSTATUS)0xC0000004L)
#endif
#ifndef STATUS_NO_MORE_FILES
#define STATUS_NO_MORE_FILES            ((NTSTATUS)0x80000006L)
#endif
#ifndef STATUS_UNSUCCESSFUL
#define STATUS_UNSUCCESSFUL             ((NTSTATUS)0xC0000001L)
#endif
#ifndef STATUS_NOT_IMPLEMENTED
#define STATUS_NOT_IMPLEMENTED          ((NTSTATUS)0xC0000002L)
#endif
#ifndef STATUS_INVALID_HANDLE
#define STATUS_INVALID_HANDLE           ((NTSTATUS)0xC0000008L)
#endif
#ifndef STATUS_INVALID_INFO_CLASS
#define STATUS_INVALID_INFO_CLASS       ((NTSTATUS)0xC0000003L)
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER        ((NTSTATUS)0xC000000DL)
#endif
#ifndef STATUS_NO_SUCH_FILE
#define STATUS_NO_SUCH_FILE             ((NTSTATUS)0xC000000FL)
#endif
#ifndef STATUS_END_OF_FILE
#define STATUS_END_OF_FILE              ((NTSTATUS)0xC0000011L)
#endif
#ifndef STATUS_NO_MEMORY
#define STATUS_NO_MEMORY                ((NTSTATUS)0xC0000017L)
#endif
#ifndef STATUS_CONFLICTING_ADDRESSES
#define STATUS_CONFLICTING_ADDRESSES    ((NTSTATUS)0xC0000018L)
#endif
#ifndef STATUS_ALREADY_COMMITTED
#define STATUS_ALREADY_COMMITTED        ((NTSTATUS)0xC0000021L)
#endif
#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED            ((NTSTATUS)0xC0000022L)
#endif
#ifndef STATUS_OBJECT_NAME_INVALID
#define STATUS_OBJECT_NAME_INVALID      ((NTSTATUS)0xC0000033L)
#endif
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND    ((NTSTATUS)0xC0000034L)
#endif
#ifndef STATUS_OBJECT_NAME_COLLISION
#define STATUS_OBJECT_NAME_COLLISION    ((NTSTATUS)0xC0000035L)
#endif
#ifndef STATUS_DIRECTORY_NOT_EMPTY
#define STATUS_DIRECTORY_NOT_EMPTY      ((NTSTATUS)0xC0000101L)
#endif
#ifndef STATUS_OBJECT_PATH_NOT_FOUND
#define STATUS_OBJECT_PATH_NOT_FOUND    ((NTSTATUS)0xC000003AL)
#endif
#ifndef STATUS_MUTANT_NOT_OWNED
#define STATUS_MUTANT_NOT_OWNED         ((NTSTATUS)0xC0000046L)
#endif

#ifndef STATUS_INVALID_DEVICE_REQUEST
#define STATUS_INVALID_DEVICE_REQUEST   ((NTSTATUS)0xC0000010L)
#endif

#ifndef STATUS_INSUFFICIENT_RESOURCES
#define STATUS_INSUFFICIENT_RESOURCES   ((NTSTATUS)0xC000009AL)
#endif
#ifndef STATUS_NOT_SUPPORTED
#define STATUS_NOT_SUPPORTED            ((NTSTATUS)0xC00000BBL)
#endif
#ifndef STATUS_TOO_MANY_OPENED_FILES
#define STATUS_TOO_MANY_OPENED_FILES    ((NTSTATUS)0xC000011FL)
#endif
#ifndef STATUS_INTERNAL_ERROR
#define STATUS_INTERNAL_ERROR           ((NTSTATUS)0xC00000E5L)
#endif
#ifndef STATUS_CANCELLED
#define STATUS_CANCELLED                ((NTSTATUS)0xC0000120L)
#endif

#define NT_SUCCESS(Status)  (((NTSTATUS)(Status)) >= 0)

/* Xbox ANSI_STRING (Xbox kernel uses ANSI, not Unicode, for paths) */
typedef struct _XBOX_ANSI_STRING {
    USHORT Length;
    USHORT MaximumLength;
    PCHAR  Buffer;
} XBOX_ANSI_STRING, *PXBOX_ANSI_STRING;

/* Xbox UNICODE_STRING */
typedef struct _XBOX_UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    PWCHAR Buffer;
} XBOX_UNICODE_STRING, *PXBOX_UNICODE_STRING;

/* Xbox OBJECT_ATTRIBUTES - uses ANSI_STRING for ObjectName */
typedef struct _XBOX_OBJECT_ATTRIBUTES {
    HANDLE          RootDirectory;
    PXBOX_ANSI_STRING ObjectName;
    ULONG           Attributes;
} XBOX_OBJECT_ATTRIBUTES, *PXBOX_OBJECT_ATTRIBUTES;

/* I/O Status Block */
typedef struct _XBOX_IO_STATUS_BLOCK {
    union {
        NTSTATUS Status;
        PVOID    Pointer;
    };
    ULONG_PTR Information;
} XBOX_IO_STATUS_BLOCK, *PXBOX_IO_STATUS_BLOCK;

/* File information classes used by NtQueryInformationFile / NtSetInformationFile */
typedef enum _XBOX_FILE_INFORMATION_CLASS {
    XboxFileDirectoryInformation        = 1,
    XboxFileBasicInformation            = 4,
    XboxFileStandardInformation         = 5,
    XboxFileInternalInformation         = 6,
    XboxFilePositionInformation         = 14,
    XboxFileNetworkOpenInformation      = 34,
    XboxFileStreamInformation           = 36,
    XboxFileDispositionInformation      = 13,
    XboxFileRenameInformation           = 10,
    XboxFileEndOfFileInformation        = 20,
    XboxFileAllocationInformation       = 19,
} XBOX_FILE_INFORMATION_CLASS;

/* Volume information classes */
typedef enum _XBOX_FS_INFORMATION_CLASS {
    XboxFileFsVolumeInformation     = 1,
    XboxFileFsSizeInformation       = 3,
    XboxFileFsDeviceInformation     = 4,
    XboxFileFsAttributeInformation  = 5,
    XboxFileFsFullSizeInformation   = 7,
} XBOX_FS_INFORMATION_CLASS;

/* FILE_BASIC_INFORMATION */
typedef struct _XBOX_FILE_BASIC_INFORMATION {
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    ULONG         FileAttributes;
} XBOX_FILE_BASIC_INFORMATION, *PXBOX_FILE_BASIC_INFORMATION;

/* FILE_STANDARD_INFORMATION */
typedef struct _XBOX_FILE_STANDARD_INFORMATION {
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG         NumberOfLinks;
    BOOLEAN       DeletePending;
    BOOLEAN       Directory;
} XBOX_FILE_STANDARD_INFORMATION, *PXBOX_FILE_STANDARD_INFORMATION;

/* FILE_POSITION_INFORMATION */
typedef struct _XBOX_FILE_POSITION_INFORMATION {
    LARGE_INTEGER CurrentByteOffset;
} XBOX_FILE_POSITION_INFORMATION, *PXBOX_FILE_POSITION_INFORMATION;

/* FILE_END_OF_FILE_INFORMATION */
typedef struct _XBOX_FILE_END_OF_FILE_INFORMATION {
    LARGE_INTEGER EndOfFile;
} XBOX_FILE_END_OF_FILE_INFORMATION, *PXBOX_FILE_END_OF_FILE_INFORMATION;

/* FILE_DISPOSITION_INFORMATION */
typedef struct _XBOX_FILE_DISPOSITION_INFORMATION {
    BOOLEAN DeleteFile;
} XBOX_FILE_DISPOSITION_INFORMATION, *PXBOX_FILE_DISPOSITION_INFORMATION;

/* FILE_NETWORK_OPEN_INFORMATION (used by NtQueryFullAttributesFile) */
typedef struct _XBOX_FILE_NETWORK_OPEN_INFORMATION {
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG         FileAttributes;
} XBOX_FILE_NETWORK_OPEN_INFORMATION, *PXBOX_FILE_NETWORK_OPEN_INFORMATION;

/* FILE_DIRECTORY_INFORMATION (NtQueryDirectoryFile) */
typedef struct _XBOX_FILE_DIRECTORY_INFORMATION {
    ULONG         NextEntryOffset;
    ULONG         FileIndex;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER EndOfFile;
    LARGE_INTEGER AllocationSize;
    ULONG         FileAttributes;
    ULONG         FileNameLength;
    CHAR          FileName[1]; /* Variable length */
} XBOX_FILE_DIRECTORY_INFORMATION, *PXBOX_FILE_DIRECTORY_INFORMATION;

/* FS_SIZE_INFORMATION */
typedef struct _XBOX_FILE_FS_SIZE_INFORMATION {
    LARGE_INTEGER TotalAllocationUnits;
    LARGE_INTEGER AvailableAllocationUnits;
    ULONG         SectorsPerAllocationUnit;
    ULONG         BytesPerSector;
} XBOX_FILE_FS_SIZE_INFORMATION, *PXBOX_FILE_FS_SIZE_INFORMATION;

/* Memory statistics */
typedef struct _XBOX_MM_STATISTICS {
    ULONG Length;
    ULONG TotalPhysicalPages;
    ULONG AvailablePages;
    ULONG VirtualMemoryBytesCommitted;
    ULONG VirtualMemoryBytesReserved;
    ULONG CachePagesCommitted;
    ULONG PoolPagesCommitted;
    ULONG StackPagesCommitted;
    ULONG ImagePagesCommitted;
} XBOX_MM_STATISTICS, *PXBOX_MM_STATISTICS;

/* Xbox TIME_FIELDS (same as Windows) */
typedef struct _XBOX_TIME_FIELDS {
    SHORT Year;
    SHORT Month;
    SHORT Day;
    SHORT Hour;
    SHORT Minute;
    SHORT Second;
    SHORT Milliseconds;
    SHORT Weekday;
} XBOX_TIME_FIELDS, *PXBOX_TIME_FIELDS;

/* Xbox hardware info */
typedef struct _XBOX_HARDWARE_INFO {
    ULONG Flags;
    UCHAR GpuRevision;
    UCHAR McpRevision;
    UCHAR Reserved[2];
} XBOX_HARDWARE_INFO;

/* Xbox kernel version */
typedef struct _XBOX_KRNL_VERSION {
    USHORT Major;
    USHORT Minor;
    USHORT Build;
    USHORT Qfe;
} XBOX_KRNL_VERSION;

/* XBE Section Header (for XeLoadSection/XeUnloadSection) */
typedef struct _XBE_SECTION_HEADER {
    ULONG Flags;
    PVOID VirtualAddress;
    ULONG VirtualSize;
    ULONG RawAddress;
    ULONG RawSize;
    PCHAR SectionName;
    LONG  SectionReferenceCount;
    PUSHORT HeadSharedPageReferenceCount;
    PUSHORT TailSharedPageReferenceCount;
    BYTE  SectionDigest[20];
} XBE_SECTION_HEADER, *PXBE_SECTION_HEADER;

/* Launch data page */
typedef struct _XBOX_LAUNCH_DATA_PAGE {
    ULONG LaunchDataType;
    ULONG TitleId;
    CHAR  LaunchPath[520];
    ULONG Flags;
    UCHAR Pad[492];
    UCHAR LaunchData[3072];
} XBOX_LAUNCH_DATA_PAGE, *PXBOX_LAUNCH_DATA_PAGE;

/* Timer types */
typedef enum _XBOX_TIMER_TYPE {
    XboxNotificationTimer = 0,
    XboxSynchronizationTimer = 1
} XBOX_TIMER_TYPE;

/* Event types */
typedef enum _XBOX_EVENT_TYPE {
    XboxNotificationEvent = 0,
    XboxSynchronizationEvent = 1
} XBOX_EVENT_TYPE;

/* Forward declarations for kernel objects */
typedef struct _XBOX_KTIMER       XBOX_KTIMER, *PXBOX_KTIMER;
typedef struct _XBOX_KDPC         XBOX_KDPC, *PXBOX_KDPC;
typedef struct _XBOX_KINTERRUPT   XBOX_KINTERRUPT, *PXBOX_KINTERRUPT;

/* DPC routine prototype */
typedef VOID (*PKDEFERRED_ROUTINE)(
    PXBOX_KDPC Dpc,
    PVOID DeferredContext,
    PVOID SystemArgument1,
    PVOID SystemArgument2
);

/* Kernel Timer */
struct _XBOX_KTIMER {
    HANDLE      win32_timer;        /* Win32 timer-queue timer handle */
    HANDLE      win32_event;        /* Associated event for signaling */
    PXBOX_KDPC  Dpc;               /* Optional DPC to queue on expiry */
    BOOLEAN     Inserted;
    LONG        Period;
};

/* Deferred Procedure Call */
struct _XBOX_KDPC {
    PKDEFERRED_ROUTINE DeferredRoutine;
    PVOID              DeferredContext;
    PVOID              SystemArgument1;
    PVOID              SystemArgument2;
};

/* Interrupt object */
struct _XBOX_KINTERRUPT {
    PVOID   ServiceRoutine;
    PVOID   ServiceContext;
    ULONG   BusInterruptLevel;
    ULONG   Irql;
    BOOLEAN Connected;
};

/* Thread start routine (Xbox uses __stdcall) */
typedef VOID (__stdcall *PXBOX_SYSTEM_ROUTINE)(PVOID StartContext);

/* Pool types */
#define NonPagedPool    0
#define PagedPool       1

/* Contiguous / physical memory window. Mapped by xbox_MemoryLayoutInit;
 * MmAllocateContiguousMemory hands back addresses inside it, and
 * MmClaimGpuInstanceMemory reports GPU instance memory at its top. Shared so
 * the layout and the bridges cannot disagree about where it is. */
#define XBOX_CONTIG_BASE 0x80000000u
#ifndef XBOX_CONTIG_MB
#define XBOX_CONTIG_MB 64u
#endif
#define XBOX_CONTIG_SIZE (XBOX_CONTIG_MB * 1024u * 1024u)

/* Default GPU instance size, used when a caller asks to claim everything. */
#define XBOX_GPU_INSTANCE_DEFAULT (128u * 1024u)

/* File access masks */
#define XBOX_FILE_READ_DATA         0x0001
#define XBOX_FILE_WRITE_DATA        0x0002
#define XBOX_FILE_APPEND_DATA       0x0004
#define XBOX_FILE_READ_ATTRIBUTES   0x0080
#define XBOX_FILE_WRITE_ATTRIBUTES  0x0100
#define XBOX_SYNCHRONIZE            0x00100000
#define XBOX_GENERIC_READ           0x80000000
#define XBOX_GENERIC_WRITE          0x40000000
#define XBOX_GENERIC_ALL            0x10000000
#define XBOX_DELETE                  0x00010000

/* File create disposition */
#define XBOX_FILE_SUPERSEDE         0x00000000
#define XBOX_FILE_OPEN              0x00000001
#define XBOX_FILE_CREATE            0x00000002
#define XBOX_FILE_OPEN_IF           0x00000003
#define XBOX_FILE_OVERWRITE         0x00000004
#define XBOX_FILE_OVERWRITE_IF      0x00000005

/* File create options */
#define XBOX_FILE_DIRECTORY_FILE        0x00000001
#define XBOX_FILE_NON_DIRECTORY_FILE    0x00000040
#define XBOX_FILE_SYNCHRONOUS_IO_ALERT  0x00000010
#define XBOX_FILE_SYNCHRONOUS_IO_NONALERT 0x00000020
#define XBOX_FILE_NO_INTERMEDIATE_BUFFERING 0x00000008

/* File attributes */
#define XBOX_FILE_ATTRIBUTE_READONLY    0x00000001
#define XBOX_FILE_ATTRIBUTE_HIDDEN      0x00000002
#define XBOX_FILE_ATTRIBUTE_SYSTEM      0x00000004
#define XBOX_FILE_ATTRIBUTE_DIRECTORY   0x00000010
#define XBOX_FILE_ATTRIBUTE_ARCHIVE     0x00000020
#define XBOX_FILE_ATTRIBUTE_NORMAL      0x00000080

/* Wait constants */
#define XBOX_WAIT_OBJECT_0  0

/* SHA context for crypto */
typedef struct _XBOX_SHA_CONTEXT {
    ULONG State[5];
    ULONG Count[2];
    UCHAR Buffer[64];
} XBOX_SHA_CONTEXT, *PXBOX_SHA_CONTEXT;

/* RC4 key for crypto */
typedef struct _XBOX_RC4_CONTEXT {
    UCHAR S[256];
    UCHAR i;
    UCHAR j;
} XBOX_RC4_CONTEXT, *PXBOX_RC4_CONTEXT;

/* I/O completion callback */
typedef VOID (*PIO_APC_ROUTINE)(
    PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    ULONG Reserved
);

/* ============================================================================
 * Thunk Table
 * ============================================================================ */

/*
 * The kernel thunk table is an array of function pointers at a game-specific VA.
 * The address is parsed from the XBE header at runtime. Game code calls kernel
 * functions via: call [thunk_addr]. We fill this table with our xbox_* implementations.
 *
 * The initial value is 0, « not set »: xbox_MemoryLayoutInit() sets the
 * title's own address (xbox_kernel_set_thunk_address()) and
 * xbox_kernel_bridge_init() refuses to patch without one. (It used to be one
 * title's address, which patched whatever lived there for every other title.)
 */
#define XBOX_KERNEL_THUNK_TABLE_BASE  0x00000000  /* not set; set at runtime */
/* The real kernel's export directory has 378 slots, of which 371 are exported
 * (ordinals 367-373 are null). Verified identical in xboxkrnl.exe from builds
 * 3944, 4039 and 5455, so this is stable across the console's life. The old
 * value of 366 was short by 12 and bounds the per-slot arrays, so a title
 * importing more than 366 kernel functions would have overrun them.
 *
 * Note the kernel exports by ordinal only -- its export directory carries no
 * name table -- which is why ordinal->name mappings are reverse-engineered
 * (see KERNEL_EXPORTS in tools/xbe_parser). We have no names for 374-378.
 */
#define XBOX_KERNEL_THUNK_TABLE_SIZE  378  /* export slots in xboxkrnl.exe */

/**
 * Set the kernel thunk table address for the current game.
 * Call this BEFORE xbox_kernel_bridge_init(). The address is parsed
 * from the XBE header's KernelImageThunkAddress field.
 * If not called, xbox_kernel_bridge_init() finds no table and patches nothing.
 */
void xbox_kernel_set_thunk_address(uint32_t xbox_va, uint32_t count);

/**
 * Get the kernel thunk table address and entry count currently in effect.
 * Set during memory layout init from the XBE header. Both outputs are
 * zeroed if never configured.
 */
void xbox_kernel_get_thunk_address(uint32_t *xbox_va, uint32_t *count);

extern ULONG_PTR xbox_kernel_thunk_table[XBOX_KERNEL_THUNK_TABLE_SIZE];

/* Initialize the thunk table - must be called before game code runs */
void xbox_kernel_init(void);
void xbox_kernel_shutdown(void);

/* Resolve a kernel ordinal to a function/data pointer */
ULONG_PTR xbox_resolve_ordinal(ULONG ordinal);

/* Kernel bridge (kernel_bridge.c) - resolve kernel thunks in Xbox memory */
void xbox_kernel_bridge_init(void);

/* Set a KEVENT the title built by writing its header (a guest event: the
 * default, unless RECOMP_TITLE_KEVENTS=0, or adopted) from a host thread, as the console's interrupt handlers do: SignalState 1 in
 * guest memory and the host event set, so a guest KeWaitForSingleObject on it
 * returns. For title profiles and device models (D3D software method 5 sets
 * the fence event BlockOnTime sleeps on). Returns 1 when set, 0 when the
 * object is not such an event (switch off and not adopted, KeInitializeEvent'ed,
 * bad header); with the switch off an event header still gets SignalState 1,
 * so a later wait-spin promotion sees the set. */
int xbox_KeSetGuestEvent(uint32_t guest_va);

/* Treat the KEVENT at guest_va, which the title builds itself, as a guest
 * event even with RECOMP_TITLE_KEVENTS=0 (the default behaviour, for that one
 * object): waits on it block until something sets it instead of failing at
 * once. Only for an event whose setter the runtime models (D3D's fence event
 * with software method 5 serviced under the DMA walk). Returns 1 when adopted,
 * 0 when the table of such objects is full. */
int xbox_KeAdoptGuestEvent(uint32_t guest_va);

/**
 * Per-title kernel ordinal remap.
 *
 * The bridge routes ordinals with one table, xboxkrnl.exe's export ordinals.
 * Those do not depend on the XDK a title was built with -- the kernel lives in
 * the console's flash, not in the title -- so every title measured so far
 * needs no remap: Halo (XDK 3911), Crimson Skies (5659), Fable and Burnout 3
 * (5849) are identity for every import (Burnout 3 imports 49 as
 * HalReturnToFirmware like everyone else; an earlier note here said XDK 5849
 * moved HalRequestSoftwareInterrupt to 49, which was wrong). The hook stays
 * for a title whose thunk table does not follow the standard numbering.
 *
 * `map[title_ordinal] = canonical_ordinal` translates a title's ordinals into
 * the kernel's canonical space before every routing decision. An entry of 0
 * (or a title_ordinal past `count`) means identity -- no title needs a real
 * ordinal 0. Call BEFORE xbox_kernel_bridge_init. A title whose XDK already
 * matches the kernel calls nothing and gets identity, so existing titles are
 * unaffected. Generate the map with tools/kernel_audit/gen_ordinal_remap.py.
 */
void xbox_kernel_set_ordinal_remap(const unsigned short *map, int count);

/* ============================================================================
 * Path Translation (kernel_path.c)
 * ============================================================================ */

/* Initialize path translation with base directories */
void xbox_path_init(const char* game_dir, const char* save_dir);

/* The running title's ID (XBE certificate), set by xbox_MemoryLayoutInit as it
 * maps the image: the utility drive (Z:, Partition3-5) is per title, at
 * <user root>/Cache/<title id in lower case>, the user root being
 * RECOMP_SAVE_DIR when set and the save dir otherwise. */
void xbox_path_set_title_id(uint32_t title_id);
/* That ID, 0 before xbox_MemoryLayoutInit has read the certificate. */
uint32_t xbox_path_title_id(void);
/* That folder on the host (UTF-8), for host code that watches what the title
 * writes to Z: (Fable's data-preparation progress). */
const char *xbox_path_utility_dir_utf8(void);

/*
 * Character type of a translated host path. The Win32 file APIs take wide
 * chars; POSIX takes bytes. kernel_path.c and kernel_file.c are split on
 * _WIN32 and each side uses the matching type.
 */
#if defined(_WIN32)
typedef WCHAR xbox_host_char;
#else
typedef char  xbox_host_char;
#endif

/*
 * Translate an Xbox path to a host path.
 * Returns TRUE on success, FALSE if the path couldn't be translated.
 * host_path_buf must be at least MAX_PATH characters (not bytes).
 */
/* Host path produced by the most recent xbox_translate_path call. */
const wchar_t *xbox_LastHostPath(void);

BOOL xbox_translate_path(const char* xbox_path, xbox_host_char* host_path_buf, DWORD buf_size);

/* Nonzero when a guest path has a ".." component, which FATX and the object
 * manager do not have; xbox_translate_path and the relative-name join refuse
 * such a path so it cannot leave the game and save trees. */
int xbox_path_has_dot_dot(const char *path);
#if !defined(_WIN32)
/* POSIX: give each component of path after its first `keep` bytes the
 * spelling an entry in its directory has, ignoring case, as a translated
 * path gets (the Xbox's file systems ignore case). */
void xbox_path_fold_case(char *path, size_t keep);
#endif

/* Optional: a project sets this to see the guest paths the kernel translates
 * (for example to print who opened a file). NULL by default; called before the
 * path is translated, on the calling guest thread. Only paths a drive or
 * device rule matches reach it: partition images and unrecognised paths
 * do not. */
extern void (*g_xbox_path_hook)(const char *xbox_path);

/*
 * Which tree a guest path lands in, from the same rule that translates it
 * (after the title's own drive links). Prints nothing and creates nothing,
 * so the missing-file report can ask without side effects. A name that is
 * not absolute (relative to a RootDirectory handle) is UNKNOWN: no rule
 * translates it.
 */
enum {
    XBOX_TREE_UNKNOWN = 0,
    XBOX_TREE_GAME,     /* the game files directory: D:, CdRom0, E:, C:, Y: */
    XBOX_TREE_HDD,      /* the HDD root: T:, U:, Z:, the cache partitions   */
    XBOX_TREE_USER,     /* the UDATA/TDATA saves and the E:\CACHE scratch   */
    XBOX_TREE_DEVICE,   /* a bare device: CdRom0, a PartitionN image        */
};
int xbox_path_tree(const char *xbox_path);

/* 1 when the directory holding host_path exists (kernel_file.c, per backend). */
int xbox_host_parent_exists(const xbox_host_char *host_path);

/* ============================================================================
 * Pool Allocator (kernel_pool.c)
 * ============================================================================ */

PVOID   __stdcall xbox_ExAllocatePool(ULONG NumberOfBytes);
PVOID   __stdcall xbox_ExAllocatePoolWithTag(ULONG NumberOfBytes, ULONG Tag);
VOID    __stdcall xbox_ExFreePool(PVOID P);
ULONG   __stdcall xbox_ExQueryPoolBlockSize(PVOID PoolBlock);

/* ============================================================================
 * Runtime Library (kernel_rtl.c)
 * ============================================================================ */

VOID    __stdcall xbox_RtlInitAnsiString(PXBOX_ANSI_STRING DestinationString, const char* SourceString);
VOID    __stdcall xbox_RtlInitUnicodeString(PXBOX_UNICODE_STRING DestinationString, const WCHAR* SourceString);

NTSTATUS __stdcall xbox_RtlAnsiStringToUnicodeString(
    PXBOX_UNICODE_STRING DestinationString,
    PXBOX_ANSI_STRING SourceString,
    BOOLEAN AllocateDestinationString);

NTSTATUS __stdcall xbox_RtlUnicodeStringToAnsiString(
    PXBOX_ANSI_STRING DestinationString,
    PXBOX_UNICODE_STRING SourceString,
    BOOLEAN AllocateDestinationString);

BOOLEAN __stdcall xbox_RtlEqualString(PXBOX_ANSI_STRING String1, PXBOX_ANSI_STRING String2, BOOLEAN CaseInSensitive);
ULONG   __stdcall xbox_RtlCompareMemoryUlong(PVOID Source, ULONG Length, ULONG Pattern);

/* Name contended CRT locks by index instead of by address. */
void xbox_SetCrtLockTable(uint32_t table_va, uint32_t count);

/* Deliver file I/O APCs (ReadFileEx/WriteFileEx completions) at the issuing
 * thread's next alertable wait, which then returns STATUS_USER_APC, instead of
 * inline at the request. That is what the hardware does, and a title whose
 * completion routine clears a flag it sets *after* issuing the read needs it.
 * On by default (XBA-102); RECOMP_INLINE_APC=1 or xbox_SetDeferredIoApc(0)
 * runs them inline, the old default. A call wins over the variable. Call
 * before the guest runs. */
void xbox_SetDeferredIoApc(int on);
/* A title's Sleep(from_ms) whose call returns to ret_va sleeps to_ms instead
 * (kernel_bridge.c, KeDelayExecutionThread). Up to 8; call before the title
 * runs. */
void xbox_SetDelayOverride(uint32_t ret_va, uint32_t from_ms, uint32_t to_ms);

VOID    __stdcall xbox_RtlEnterCriticalSection(PRTL_CRITICAL_SECTION CriticalSection);
VOID    __stdcall xbox_RtlLeaveCriticalSection(PRTL_CRITICAL_SECTION CriticalSection);
BOOLEAN __stdcall xbox_RtlTryEnterCriticalSection(PRTL_CRITICAL_SECTION CriticalSection);
VOID    __stdcall xbox_RtlInitializeCriticalSection(PRTL_CRITICAL_SECTION CriticalSection);

ULONG   __stdcall xbox_RtlNtStatusToDosError(NTSTATUS Status);

BOOLEAN __stdcall xbox_RtlTimeFieldsToTime(PXBOX_TIME_FIELDS TimeFields, PLARGE_INTEGER Time);
VOID    __stdcall xbox_RtlTimeToTimeFields(PLARGE_INTEGER Time, PXBOX_TIME_FIELDS TimeFields);

VOID    __stdcall xbox_RtlUnwind(PVOID TargetFrame, PVOID TargetIp, PVOID ExceptionRecord, PVOID ReturnValue);
VOID    __stdcall xbox_RtlRaiseException(PVOID ExceptionRecord);
VOID    __stdcall xbox_RtlRip(PCHAR ApiName, PCHAR Expression, PCHAR Message);

int     __cdecl   xbox_RtlSnprintf(char* buffer, size_t count, const char* format, ...);
int     __cdecl   xbox_RtlSprintf(char* buffer, const char* format, ...);
int     __cdecl   xbox_RtlVsnprintf(char* buffer, size_t count, const char* format, va_list argptr);
int     __cdecl   xbox_RtlVsprintf(char* buffer, const char* format, va_list argptr);

/* ============================================================================
 * Memory Management (kernel_memory.c)
 * ============================================================================ */

PVOID   __stdcall xbox_MmAllocateContiguousMemory(ULONG NumberOfBytes);
PVOID   __stdcall xbox_MmAllocateContiguousMemoryEx(ULONG NumberOfBytes, ULONG_PTR LowestAcceptableAddress, ULONG_PTR HighestAcceptableAddress, ULONG Alignment, ULONG Protect);
VOID    __stdcall xbox_MmFreeContiguousMemory(PVOID BaseAddress);

PVOID   __stdcall xbox_MmAllocateSystemMemory(ULONG NumberOfBytes, ULONG Protect);
VOID    __stdcall xbox_MmFreeSystemMemory(PVOID BaseAddress, ULONG NumberOfBytes);

NTSTATUS __stdcall xbox_MmQueryStatistics(PXBOX_MM_STATISTICS MemoryStatistics);
PVOID   __stdcall xbox_MmMapIoSpace(ULONG_PTR PhysicalAddress, ULONG NumberOfBytes, ULONG Protect);
VOID    __stdcall xbox_MmUnmapIoSpace(PVOID BaseAddress, ULONG NumberOfBytes);
ULONG_PTR __stdcall xbox_MmGetPhysicalAddress(PVOID BaseAddress);

VOID    __stdcall xbox_MmPersistContiguousMemory(PVOID BaseAddress, ULONG NumberOfBytes, BOOLEAN Persist);
ULONG   __stdcall xbox_MmQueryAddressProtect(PVOID VirtualAddress);
VOID    __stdcall xbox_MmSetAddressProtect(PVOID BaseAddress, ULONG NumberOfBytes, ULONG NewProtect);
ULONG   __stdcall xbox_MmQueryAllocationSize(PVOID BaseAddress);
PVOID   __stdcall xbox_MmClaimGpuInstanceMemory(ULONG NumberOfBytes, PULONG NumberOfPaddingBytes);
VOID    __stdcall xbox_MmLockUnlockBufferPages(PVOID BaseAddress, ULONG NumberOfBytes, BOOLEAN UnlockPages);
VOID    __stdcall xbox_MmLockUnlockPhysicalPage(ULONG_PTR PhysicalAddress, BOOLEAN UnlockPage);
PVOID   __stdcall xbox_MmCreateKernelStack(ULONG NumberOfBytes, BOOLEAN DebuggerThread);
VOID    __stdcall xbox_MmDeleteKernelStack(PVOID StackBase, PVOID StackLimit);

NTSTATUS __stdcall xbox_NtAllocateVirtualMemory(PVOID* BaseAddress, ULONG_PTR ZeroBits, PSIZE_T RegionSize, ULONG AllocationType, ULONG Protect);
NTSTATUS __stdcall xbox_NtFreeVirtualMemory(PVOID* BaseAddress, PSIZE_T RegionSize, ULONG FreeType);
NTSTATUS __stdcall xbox_NtQueryVirtualMemory(PVOID BaseAddress, PVOID MemoryInformation, ULONG MemoryInformationLength, PULONG ReturnLength);

/* ============================================================================
 * File I/O (kernel_file.c)
 * ============================================================================ */

NTSTATUS __stdcall xbox_NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
    ULONG CreateDisposition, ULONG CreateOptions);

NTSTATUS __stdcall xbox_NtOpenFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    ULONG ShareAccess, ULONG OpenOptions);

/* While `keep` is set, this thread's reads and writes at an explicit offset
 * leave the handle's current position alone: NT moves it for a synchronous
 * handle only. */
void xbox_FileIoKeepPosition(int keep);

NTSTATUS __stdcall xbox_NtReadFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset);

NTSTATUS __stdcall xbox_NtWriteFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset);

NTSTATUS __stdcall xbox_NtClose(HANDLE Handle);
void xbox_dir_context_drop(HANDLE FileHandle);

NTSTATUS __stdcall xbox_NtDeleteFile(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes);

NTSTATUS __stdcall xbox_NtQueryInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass);

NTSTATUS __stdcall xbox_NtSetInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass);

NTSTATUS __stdcall xbox_NtQueryVolumeInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FsInformation, ULONG Length, XBOX_FS_INFORMATION_CLASS FsInformationClass);

/* NtSetInformationFile(FileRenameInformation), with the guest's
 * FILE_RENAME_INFORMATION already unpacked: its FileName is a guest pointer,
 * so only the bridge can read it. NewName->RootDirectory is a host HANDLE or
 * NULL; a bare name with no root renames within the file's own directory. */
NTSTATUS __stdcall xbox_RenameFileByHandle(
    HANDLE FileHandle, PXBOX_OBJECT_ATTRIBUTES NewName, BOOLEAN ReplaceIfExists);

NTSTATUS __stdcall xbox_NtFlushBuffersFile(HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock);

NTSTATUS __stdcall xbox_NtQueryFullAttributesFile(
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes,
    PXBOX_FILE_NETWORK_OPEN_INFORMATION FileInformation);

NTSTATUS __stdcall xbox_NtQueryDirectoryFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
    XBOX_FILE_INFORMATION_CLASS FileInformationClass,
    PXBOX_ANSI_STRING FileName, BOOLEAN RestartScan);

NTSTATUS __stdcall xbox_NtFsControlFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, ULONG FsControlCode,
    PVOID InputBuffer, ULONG InputBufferLength,
    PVOID OutputBuffer, ULONG OutputBufferLength);

NTSTATUS __stdcall xbox_NtDeviceIoControlFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, ULONG IoControlCode,
    PVOID InputBuffer, ULONG InputBufferLength,
    PVOID OutputBuffer, ULONG OutputBufferLength);

NTSTATUS __stdcall xbox_IoCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
    ULONG Disposition, ULONG CreateOptions, ULONG Options);

NTSTATUS __stdcall xbox_NtOpenSymbolicLinkObject(PHANDLE LinkHandle, PXBOX_OBJECT_ATTRIBUTES ObjectAttributes);
NTSTATUS __stdcall xbox_NtQuerySymbolicLinkObject(HANDLE LinkHandle, PXBOX_ANSI_STRING LinkTarget, PULONG ReturnedLength);

/* ============================================================================
 * Threading (kernel_thread.c)
 * ============================================================================ */

NTSTATUS __stdcall xbox_PsCreateSystemThreadEx(
    PHANDLE ThreadHandle, ULONG ThreadExtraSize, ULONG KernelStackSize,
    ULONG TlsDataSize, PULONG ThreadId, PVOID StartContext1, PVOID StartContext2,
    BOOLEAN CreateSuspended, BOOLEAN DebugStack,
    PXBOX_SYSTEM_ROUTINE StartRoutine);

NTSTATUS __stdcall xbox_PsTerminateSystemThread(NTSTATUS ExitStatus);

NTSTATUS __stdcall xbox_KeDelayExecutionThread(KPROCESSOR_MODE WaitMode, BOOLEAN Alertable, PLARGE_INTEGER Interval);
/* A timed host wait of a guest thread (kernel_sync.c, WP-1 of the KOTOR pad report): wait(ctx, ms) once, and
 * when it returns WAIT_TIMEOUT with a save-state freeze inside it, out of the freeze and again for the frozen
 * time (capped at ms), so time the game stood still does not count against the guest's timeout. who and h name
 * the wait for the expired-wait line (who NULL: a delay, no line). RECOMP_WAIT_FROZEN=0: one wait, as before. */
DWORD xbox_GuestTimedWait(DWORD (*wait)(void *ctx, DWORD ms), void *ctx, DWORD ms, const char *who, HANDLE h);
LONG     __stdcall xbox_KeSetBasePriorityThread(PVOID Thread, LONG Increment);
LONG     __stdcall xbox_KeQueryBasePriorityThread(PVOID Thread);
NTSTATUS __stdcall xbox_KeAlertThread(PVOID Thread, KPROCESSOR_MODE AlertMode);
NTSTATUS __stdcall xbox_NtYieldExecution(void);
NTSTATUS __stdcall xbox_NtDuplicateObject(HANDLE SourceHandle, PHANDLE TargetHandle, ULONG Options);

/* RECOMP_GUEST_CPUS=one or =<n>: the title's threads share one host core,
 * as they shared the console's one CPU (kernel_thread.c). xbox_GuestCpuMask
 * is the core as a mask, 0 when unset or =all leaves them on every core;
 * xbox_GuestThreadPin puts the calling thread on it. */
DWORD_PTR xbox_GuestCpuMask(void);
void      xbox_GuestThreadPin(const char *role);
/* A runtime thread that is not the title's (executor, APU, timer, vblank,
 * USB), as it starts: off the guest's core while a GPU back end draws
 * (XBA-305, kernel_thread.c). */
void      xbox_HostThreadFloat(const char *role);

/* The guest CPU (kernel_guest_cpu.c, RECOMP_GUEST_LOCK=1): one guest thread
 * runs guest code at a time, as on the console. A guest thread joins before
 * its first guest instruction and parts at its end; the kernel thunk
 * dispatch releases it for the length of every kernel call and takes it
 * back (a call that returns at once switches nobody; one past the thread's
 * quantum, a yield or a blocking call hands over); a loop back edge hands
 * it over when a waiter has waited its quantum (RECOMP_BACK_EDGE); a bridge
 * that runs guest code on a guest thread takes it around the call. ISRs and
 * DPCs never take it. Off, every call is a no-op. */
enum {
    XBOX_GUEST_CPU_KERNEL,      /* released at a kernel call: where = ordinal */
    XBOX_GUEST_CPU_CALLBACK,    /* the end of a bridge-run guest routine */
    XBOX_GUEST_CPU_PREEMPT,     /* a loop back edge past the quantum with a waiter: where = the jump's VA */
    XBOX_GUEST_CPU_EXIT         /* the thread ended */
};
int      xbox_GuestCpuOn(void);
void     xbox_GuestCpuReloadConfig(void);       /* tests, after changing the environment */
void     xbox_GuestCpuJoin(void);
int      xbox_RtlCriticalSectionsHeld(void);    /* how many the calling thread is in */
void     xbox_GuestThreadStopPoint(void);       /* waits here while another thread has this one suspended, unless it is in one */
void     xbox_GuestCpuAskStop(void);            /* the threads look at that at their next loop back edge */
void     xbox_GuestCpuPart(void);
int      xbox_GuestCpuHeld(void);
int      xbox_GuestCpuIsGuestThread(void);
int      xbox_GuestCpuRelease(int kind, uint32_t where);   /* 1 if it was held */
void     xbox_GuestCpuAcquire(void);
void     xbox_GuestCpuBlocked(void);   /* a bridge blocks inside a non-blocking ordinal */
void     xbox_GuestCpuLook(int on);     /* every thread calls xbox_GuestCpuPreempt at its back edges (kernel_wait_loop.c) */
/* Waiting loops put to sleep (kernel_wait_loop.c). Edge: a back edge with the flag up; 1: the loop only waits, sleep now,
 * then call Slept with the time it took. */
#define WL_NAP_US 200u
void     xbox_WaitLoopStart(void);
int      xbox_WaitLoopEdge(uint32_t va);
void     xbox_WaitLoopSlept(uint32_t va, uint64_t ns);
void     xbox_WaitLoopNap(void);
void     xbox_WaitLoopWake(void);         /* the timer thread: a vblank or a timer has run */
void     xbox_WaitLoopBlocked(void);      /* a wait of another kind begins */
void     xbox_WaitLoopThreadEnd(void);
void     xbox_WaitLoopStats(long *naps, long *slept_us, uint32_t *va);     /* since the last call */
void     xbox_GuestCpuPreempt(uint32_t va); /* RECOMP_BACK_EDGE with the flag set */
int      xbox_GuestCpuEnterCallback(void);      /* 1 when it took the CPU */
void     xbox_GuestCpuLeaveCallback(int took);
unsigned long xbox_GuestCpuOwner(void);         /* the holder's tid, 0 when free */
int      xbox_GuestCpuWaiting(void);            /* threads queued for it */
/* Read by RECOMP_BACK_EDGE: a waiter has waited its quantum; the holder
 * hands over at its next loop back edge. Only ever accessed atomically: a
 * relaxed load in lifted code (templates/runtime/recomp_types.h), the
 * Interlocked calls here. */
extern int32_t g_xbox_guest_cpu_preempt;
extern int32_t g_xbox_guest_cpu_yields;    /* the title's code has the back-edge check */
typedef struct {
    long turns;         /* turns ended by a hand-off or by another thread taking the CPU */
    long releases;      /* kernel calls that let go (soft) */
    long switches;      /* of those, ones a waiter took the CPU at */
    long waits;
    long preempts;      /* turns ended at a loop back edge (RECOMP_BACK_EDGE) */
    long max_turn_us, max_wait_us;
    int max_turn_kind;                  /* XBOX_GUEST_CPU_* */
    uint32_t max_turn_where;
    long poll_takes;    /* of the waits, ones that took the CPU at the waiter's own 2 ms look, not on a wake */
} XboxGuestCpuStats;
void     xbox_GuestCpuStatsGet(XboxGuestCpuStats *out, int reset);
void     xbox_GuestCpuReport(void);     /* the [GUEST] line, once per 600 vblanks */
int      xbox_GuestCpuMayBlock(uint32_t ordinal);       /* a kernel call that can block its caller */

/* A guest thread that raises its priority runs alone, but for those above it,
 * until it lowers itself or waits (kernel_guest_priority.c), with the guest CPU lock
 * or without. The kernel thunk dispatch brackets every call with Enter and
 * Leave (which takes the guest CPU back when `held`). */
void     xbox_GuestPriorityJoin(uint32_t obj);  /* obj: the thread's KTHREAD, 0 if not known yet */
void     xbox_GuestPriorityPart(void);
void     xbox_GuestPriorityEnter(int may_block);
void     xbox_GuestPriorityLeave(int held);
void     xbox_GuestPrioritySet(uint32_t obj, int self, int32_t priority);
int      xbox_GuestPriorityMine(void);          /* the caller runs alone */
int      xbox_GuestPriorityOther(void);         /* another thread does */
void     xbox_GuestPriorityReloadConfig(void);  /* tests, after changing the environment */

/* ============================================================================
 * Synchronization (kernel_sync.c)
 * ============================================================================ */

NTSTATUS __stdcall xbox_NtCreateEvent(PHANDLE EventHandle, PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, ULONG EventType, BOOLEAN InitialState);
NTSTATUS __stdcall xbox_NtSetEvent(HANDLE EventHandle, PLONG PreviousState);
NTSTATUS __stdcall xbox_NtCreateSemaphore(PHANDLE SemaphoreHandle, PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, LONG InitialCount, LONG MaximumCount);
NTSTATUS __stdcall xbox_NtReleaseSemaphore(HANDLE SemaphoreHandle, LONG ReleaseCount, PLONG PreviousCount);
NTSTATUS __stdcall xbox_NtWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, PLARGE_INTEGER Timeout);
NTSTATUS __stdcall xbox_NtWaitForSingleObjectEx(HANDLE Handle, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable, PLARGE_INTEGER Timeout);
NTSTATUS __stdcall xbox_NtWaitForMultipleObjectsEx(ULONG Count, HANDLE Handles[], ULONG WaitType, BOOLEAN Alertable, PLARGE_INTEGER Timeout);
NTSTATUS __stdcall xbox_NtSuspendThread(HANDLE ThreadHandle, PULONG PreviousSuspendCount);
NTSTATUS __stdcall xbox_NtResumeThread(HANDLE ThreadHandle, PULONG PreviousSuspendCount);
NTSTATUS __stdcall xbox_NtClearEvent(HANDLE EventHandle);
NTSTATUS __stdcall xbox_NtCreateMutant(PHANDLE MutantHandle, PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, BOOLEAN InitialOwner);
NTSTATUS __stdcall xbox_NtReleaseMutant(HANDLE MutantHandle, PLONG PreviousCount);

LONG     __stdcall xbox_KeSetEvent(PVOID Event, LONG Increment, BOOLEAN Wait);
NTSTATUS __stdcall xbox_KeWaitForSingleObject(PVOID Object, ULONG WaitReason, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable, PLARGE_INTEGER Timeout);
NTSTATUS __stdcall xbox_KeWaitForMultipleObjects(ULONG Count, PVOID Objects[], ULONG WaitType, ULONG WaitReason, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable, PLARGE_INTEGER Timeout, PVOID WaitBlockArray);

BOOLEAN  __stdcall xbox_KeCancelTimer(PXBOX_KTIMER Timer);
BOOLEAN  __stdcall xbox_KeSetTimer(PXBOX_KTIMER Timer, LARGE_INTEGER DueTime, PXBOX_KDPC Dpc);
BOOLEAN  __stdcall xbox_KeSetTimerEx(PXBOX_KTIMER Timer, LARGE_INTEGER DueTime, LONG Period, PXBOX_KDPC Dpc);
VOID     __stdcall xbox_KeInitializeTimerEx(PXBOX_KTIMER Timer, XBOX_TIMER_TYPE Type);

VOID     __stdcall xbox_KeInitializeDpc(PXBOX_KDPC Dpc, PKDEFERRED_ROUTINE DeferredRoutine, PVOID DeferredContext);
BOOLEAN  __stdcall xbox_KeInsertQueueDpc(PXBOX_KDPC Dpc, PVOID SystemArgument1, PVOID SystemArgument2);
BOOLEAN  __stdcall xbox_KeRemoveQueueDpc(PXBOX_KDPC Dpc);

BOOLEAN  __stdcall xbox_KeSynchronizeExecution(PXBOX_KINTERRUPT Interrupt, PVOID SynchronizeRoutine, PVOID SynchronizeContext);

/* ============================================================================
 * HAL & Hardware (kernel_hal.c)
 * ============================================================================ */

VOID    __stdcall xbox_HalReadWritePCISpace(ULONG BusNumber, ULONG SlotNumber, ULONG RegisterNumber, PVOID Buffer, ULONG Length, BOOLEAN WritePCISpace);
VOID    __stdcall xbox_HalReturnToFirmware(ULONG Routine);
ULONG   __stdcall xbox_HalReadSMCTrayState(PULONG TrayState, PULONG TrayStateChangeCount);
VOID    __stdcall xbox_HalClearSoftwareInterrupt(KIRQL RequestIrql);
VOID    __stdcall xbox_HalRequestSoftwareInterrupt(KIRQL RequestIrql);
VOID    __stdcall xbox_HalDisableSystemInterrupt(ULONG BusInterruptLevel, KIRQL Irql);
ULONG   __stdcall xbox_HalGetInterruptVector(ULONG BusInterruptLevel, PKIRQL Irql);
VOID    __stdcall xbox_HalInitiateShutdown(void);
BOOLEAN __stdcall xbox_HalIsResetOrShutdownPending(void);

KIRQL   __fastcall xbox_KfRaiseIrql(KIRQL NewIrql);
/* Non-zero while any thread holds IRQL at or above DISPATCH_LEVEL.
 * Device models ask before delivering an interrupt; raising IRQL masks the
 * line for the whole processor on hardware, not just for one thread. */
int     xbox_IrqlBlocksInterrupts(void);
int     xbox_IrqlRaisedCount(void);
int     xbox_IrqlEnterInterrupt(int level);     /* around host-run ISRs and DPCs */
/* The one-CPU DISPATCH gate (kernel_hal.c), on under RECOMP_DISPATCH_GATE=1.
 * Off (the default) the entries below succeed and take nothing. */
int     xbox_DispatchGateOn(void);
int     xbox_DispatchGateTryEnter(void);       /* the one-CPU gate: ISR delivery */
void    xbox_DispatchGateEnter(void);
void    xbox_DispatchGateLeave(void);
void    xbox_IrqlLeaveInterrupt(int saved);
/* This thread is at DISPATCH_LEVEL or above, or holds the one-CPU gate. */
int     xbox_IrqlThisThreadBlocksDpcs(void);
/* This thread's IRQL (KPCR.Irql), for tests and reports. */
int     xbox_IrqlCurrent(void);

/* Device interrupts on the one-CPU gate holder (kernel_hal.c).
 *
 * A device model whose interrupt finds the gate held posts it; the holder
 * runs it on its own thread at its next safe point (a kernel call or the
 * gate's release), never alongside. */
enum {
    XBOX_IRQ_VBLANK,
    XBOX_IRQ_APU,
    XBOX_IRQ_OHCI,
    XBOX_IRQ_LINES
};
/* What xbox_IrqPost tells the device model to do. */
enum {
    XBOX_IRQ_POSTED   = 0,  /* left for the holder (or already run) */
    XBOX_IRQ_GATED    = 1,  /* the caller has the gate: deliver, then
                               xbox_DispatchGateLeave */
    XBOX_IRQ_UNGATED  = 2   /* deliver without the gate (RECOMP_IRQ_SAFE_FORCE,
                               or RECOMP_IRQ_SAFE_POINTS=0) */
};
/* 1 only with the gate on and RECOMP_IRQ_SAFE_POINTS not 0. 0: the models'
 * hold-off, keyed on the gate when it is on and on the raised-IRQL count
 * (xbox_IrqlBlocksInterrupts) when it is off. */
int     xbox_IrqSafePointsOn(void);
/* The routine the holder runs for a line: it finds the connected ISR and
 * calls it on g_esp (a worker stack the caller set up) at the device IRQL. */
void    xbox_IrqSetHandler(int line, void (*run)(void));
int     xbox_IrqPost(int line);
void    xbox_IrqSafePoint(void);
/* A device model that fell behind its guest (see xbox_OhciCatchUp): the hook
 * runs on a guest thread at its release point, before the pending lines are
 * read, and raises its own line there with xbox_IrqRaiseHere. */
void    xbox_IrqSetCatchUpHook(void (*hook)(void));
void    xbox_IrqRaiseHere(int line);
/* The same model's side of a timed guest wait about to report STATUS_TIMEOUT
 * (xbox_IrqServiceTimedWait). hook(0) asks: -1 switched off, 0 the device
 * owes the guest nothing, 1 it owes work (a transfer queued and the model's
 * thread overdue or held), 2 it owes work and a save state holds the model
 * (its capture holds the gate too: the pass waits for it, up to 5 s).
 * hook(1) does that work and raises its line with xbox_IrqRaiseHere; it
 * returns 1 when it did. */
void    xbox_IrqSetWaitCatchUpHook(int (*hook)(int run));
/* A guest thread's timed wait timed out (a non-zero timeout, PASSIVE_LEVEL,
 * outside any ISR or DPC, not holding the gate): give the device models one
 * service pass before the timeout is reported, as on the console, where the
 * hardware completes a transfer whatever the host scheduler did. Takes the
 * gate (waiting for it at most RECOMP_IRQ_SAFE_MS while a model owes work or
 * something is queued, up to 5 s while a save state's capture holds it), runs the wait catch-up hook, the posted interrupts and
 * the queued DPCs, as a release point does. Returns 1 when it ran: the caller
 * then tests its object again with a zero timeout. 0 at once when there is
 * nothing to do or no wait hook is registered (RECOMP_OHCI_CATCHUP=0). */
int     xbox_IrqServiceTimedWait(void);
/* KeWaitForSingleObject on a host handle with that pass: a timed wait that
 * times out is served (xbox_IrqServiceTimedWait) and retested with a zero
 * timeout. The bridges' KeWaitForSingleObject and KeWaitForMultipleObjects
 * do the same around their own object resolution. */
NTSTATUS xbox_KeWaitServiced(PVOID Object, BOOLEAN Alertable, PLARGE_INTEGER Timeout);
/* Tests only: connect a KINTERRUPT (routine at +0, context at +4) on a vector,
 * as KeConnectInterrupt does, for a device model to find. */
void    xbox_ConnectInterruptForTest(uint32_t vector, uint32_t kinterrupt_va);
/* The [IRQ] summary line, once per 600 vblanks when anything was posted. */
void    xbox_IrqReport(void);
/* The thread holding the gate (0 when free), for the ungated-delivery logs. */
unsigned long xbox_DispatchGateOwner(void);
/* A model is about to run an ISR without the gate (RECOMP_IRQ_SAFE_POINTS=0,
 * or RECOMP_IRQ_SAFE_FORCE): one line naming the holder it runs beside (the
 * first 20 per line), and a count in the [IRQ] summary. */
void    xbox_IrqNoteUngated(int line);

/* DPCs queued by an interrupt (the queue in kernel_bridge.c). On the console
 * one runs when the processor drops below DISPATCH, before the interrupted
 * thread resumes; here a guest thread runs the queue on its raise to
 * DISPATCH and at its gate release (kernel_hal.c), and the timer thread
 * drains what no guest thread took, woken by KeInsertQueueDpc. */
int     xbox_DpcQueue(uint32_t dpc_va, uint32_t arg1, uint32_t arg2);
int     xbox_DpcQueueGuestCall(uint32_t routine, uint32_t context);   /* routine(context) at DPC level */
int     xbox_DpcPending(void);          /* an unlocked look */
int     xbox_DpcDrainHere(void);        /* the caller holds the gate; DPCs run */
/* The timer thread's drain: takes the gate only when it is free, never
 * waits; 1 when DPCs stayed queued on a busy gate. *ran counts what ran. */
int     xbox_DpcDrainTimer(int *ran);
/* The timer thread's firing pass at now_ms, for tests: how many fired;
 * *next_due_ms is the earliest still armed, -1 when none. */
int     xbox_TimerFireForTest(long long now_ms, long long *next_due_ms);
void    xbox_DpcMarkGuestThread(void);  /* this thread runs guest code */
int     xbox_DpcOnRaise(void);  /* gate on and RECOMP_DPC_ON_RAISE not 0 */
/* The deferred routine running now (1) and for how many ms, for stall
 * warnings; 0 when none is. */
int     xbox_DpcRunning(uint32_t *routine, unsigned long *ms);
/* Gate off: DPCs that started while another thread was at DISPATCH_LEVEL. */
long    xbox_DpcOverlapCount(void);

typedef struct {
    long posted[XBOX_IRQ_LINES];       /* posts that found the gate held */
    long on_holder[XBOX_IRQ_LINES];    /* run by the holder at a safe point */
    long second_try[XBOX_IRQ_LINES];   /* taken back by the poster's retry */
    long forced[XBOX_IRQ_LINES];       /* RECOMP_IRQ_SAFE_FORCE deliveries */
    long ungated[XBOX_IRQ_LINES];      /* run beside a holder (any mode) */
    long max_wait_us[XBOX_IRQ_LINES];  /* longest post-to-run wait */
    long wait_logs;                    /* holder-without-safe-point lines */
    long refused;                      /* safe points that could not run */
} XboxIrqStats;
void    xbox_IrqStatsGet(XboxIrqStats *out, int reset);
/* Tests: re-read RECOMP_DISPATCH_GATE, RECOMP_IRQ_SAFE_* and
 * RECOMP_DPC_ON_RAISE after changing the environment, and a
 * hook run between the poster's first try and its post (the lost-post
 * window). */
void    xbox_IrqReloadConfig(void);
void    xbox_IrqSetPostHook(void (*hook)(int line));
/* Tests: a hook run inside the lower that gives the gate back, after its
 * safe point and before the leave (the window the release point covers). */
void    xbox_IrqSetReleaseHook(void (*hook)(void));

/* Total crossings of the DISPATCH boundary, and who is holding it up.
 * A depth that is non-zero while this stops moving is stuck, not busy. */
int     xbox_IrqlTransitions(void);
void    xbox_IrqlDumpHolders(void);
VOID    __fastcall xbox_KfLowerIrql(KIRQL NewIrql);
KIRQL   __stdcall xbox_KeRaiseIrqlToDpcLevel(void);

VOID    __stdcall xbox_KeStallExecutionProcessor(ULONG MicroSeconds);
LARGE_INTEGER __stdcall xbox_KeQueryPerformanceCounter(void);
LARGE_INTEGER __stdcall xbox_KeQueryPerformanceFrequency(void);
VOID    __stdcall xbox_KeQuerySystemTime(PLARGE_INTEGER CurrentTime);

NTSTATUS __stdcall xbox_KeSaveFloatingPointState(PVOID FloatingPointState);
NTSTATUS __stdcall xbox_KeRestoreFloatingPointState(PVOID FloatingPointState);

VOID    __stdcall xbox_KeBugCheck(ULONG BugCheckCode);
VOID    __stdcall xbox_KeBugCheckEx(ULONG BugCheckCode, ULONG_PTR Param1, ULONG_PTR Param2, ULONG_PTR Param3, ULONG_PTR Param4);
/* Both end here (kernel_hal.c): one [BUGCHECK] line with the code, the
 * parameters (ex: KeBugCheckEx's four) and caller -- the guest return address
 * of the call, 0 for the runtime's own stops --, the discovery file flushed,
 * then xbox_title_stop. Does not return, on any thread. */
void xbox_BugCheckStop(int ex, uint32_t caller, ULONG BugCheckCode,
                       ULONG_PTR Param1, ULONG_PTR Param2,
                       ULONG_PTR Param3, ULONG_PTR Param4);

VOID    __stdcall xbox_KeInitializeInterrupt(PXBOX_KINTERRUPT Interrupt, PVOID ServiceRoutine, PVOID ServiceContext, ULONG Vector, KIRQL Irql, ULONG InterruptMode, BOOLEAN ShareVector);
BOOLEAN __stdcall xbox_KeConnectInterrupt(PXBOX_KINTERRUPT Interrupt);

/* KeTickCount - exported as a data pointer, not a function */
extern volatile ULONG xbox_KeTickCount;

/* ============================================================================
 * Xbox Identity & Stubs (kernel_xbox.c)
 * ============================================================================ */

extern XBOX_HARDWARE_INFO      xbox_HardwareInfo;
extern XBOX_KRNL_VERSION       xbox_KrnlVersion;

/* Override the reported kernel version (ordinal 324). */
void xbox_kernel_set_version(USHORT major, USHORT minor, USHORT build, USHORT qfe);
extern UCHAR                   xbox_EEPROMKey[16];
extern UCHAR                   xbox_HDKey[16];
extern UCHAR                   xbox_SignatureKey[16];
extern UCHAR                   xbox_LANKey[16];
extern UCHAR                   xbox_AlternateSignatureKeys[16][16];
extern XBOX_ANSI_STRING        xbox_XeImageFileName;
extern UCHAR                   xbox_XePublicKeyData[284];
extern XBOX_LAUNCH_DATA_PAGE*  xbox_LaunchDataPage;

NTSTATUS __stdcall xbox_XeLoadSection(PXBE_SECTION_HEADER Section);
NTSTATUS __stdcall xbox_XeUnloadSection(PXBE_SECTION_HEADER Section);

ULONG   __stdcall xbox_PhyGetLinkState(BOOLEAN Verify);
NTSTATUS __stdcall xbox_PhyInitialize(BOOLEAN ForceReset, PVOID Param2);

/* ============================================================================
 * Object Manager (kernel_ob.c)
 * ============================================================================ */

VOID    __fastcall xbox_ObfDereferenceObject(PVOID Object);
VOID    __fastcall xbox_ObfReferenceObject(PVOID Object);
NTSTATUS __stdcall xbox_ObReferenceObjectByHandle(HANDLE Handle, PVOID ObjectType, PVOID* Object);
NTSTATUS __stdcall xbox_ObReferenceObjectByName(PXBOX_ANSI_STRING ObjectName, ULONG Attributes, PVOID ObjectType, PVOID ParseContext, PVOID* Object);

extern PVOID xbox_PsThreadObjectType;
extern PVOID xbox_ExEventObjectType;

/* ============================================================================
 * I/O Manager (kernel_io.c)
 * ============================================================================ */

NTSTATUS __stdcall xbox_IoCreateDevice(PVOID DriverObject, ULONG DeviceExtensionSize, PXBOX_ANSI_STRING DeviceName, ULONG DeviceType, BOOLEAN Exclusive, PVOID* DeviceObject);
VOID     __stdcall xbox_IoDeleteDevice(PVOID DeviceObject);

extern PVOID xbox_IoDeviceObjectType;
extern PVOID xbox_IoCompletionObjectType;
extern PVOID xbox_IoFileObjectType;

VOID    __stdcall xbox_IoInitializeIrp(PVOID Irp, USHORT PacketSize, CCHAR StackSize);
VOID    __stdcall xbox_IoStartNextPacket(PVOID DeviceObject, BOOLEAN Cancelable);
VOID    __stdcall xbox_IoStartNextPacketByKey(PVOID DeviceObject, BOOLEAN Cancelable, ULONG Key);
VOID    __stdcall xbox_IoStartPacket(PVOID DeviceObject, PVOID Irp, PULONG Key, PVOID CancelFunction);
NTSTATUS __stdcall xbox_IoSetIoCompletion(PVOID IoCompletion, PVOID KeyContext, PVOID ApcContext, NTSTATUS IoStatus, ULONG_PTR IoStatusInformation);
VOID    __stdcall xbox_IoMarkIrpMustComplete(PVOID Irp);
NTSTATUS __stdcall xbox_IoSynchronousDeviceIoControlRequest(ULONG IoControlCode, PVOID DeviceObject, PVOID InputBuffer, ULONG InputBufferLength, PVOID OutputBuffer, ULONG OutputBufferLength, PULONG ReturnedOutputBufferLength, BOOLEAN InternalDeviceIoControl);
NTSTATUS __stdcall xbox_IoBuildDeviceIoControlRequest(ULONG IoControlCode, PVOID DeviceObject, PVOID InputBuffer, ULONG InputBufferLength, PVOID OutputBuffer, ULONG OutputBufferLength, BOOLEAN InternalDeviceIoControl, HANDLE Event, PXBOX_IO_STATUS_BLOCK IoStatusBlock);
NTSTATUS __stdcall xbox_IoSynchronousFsdRequest(ULONG MajorFunction, PVOID DeviceObject, PVOID Buffer, ULONG Length, PLARGE_INTEGER StartingOffset);
PVOID   __stdcall xbox_IoBuildSynchronousFsdRequest(ULONG MajorFunction, PVOID DeviceObject, PVOID Buffer, ULONG Length, PLARGE_INTEGER StartingOffset, HANDLE Event, PXBOX_IO_STATUS_BLOCK IoStatusBlock);
NTSTATUS __stdcall xbox_IoInvalidDeviceRequest(PVOID DeviceObject, PVOID Irp);

/* __fastcall on Xbox -- the 'f' suffix. Wrong convention corrupts the stack. */
NTSTATUS __fastcall xbox_IofCallDriver(PVOID DeviceObject, PVOID Irp);
VOID     __fastcall xbox_IofCompleteRequest(PVOID Irp, CCHAR PriorityBoost);

NTSTATUS __stdcall xbox_IoCreateSymbolicLink(PXBOX_ANSI_STRING SymbolicLinkName, PXBOX_ANSI_STRING DeviceName);
/* Target of a link registered by xbox_IoCreateSymbolicLink, or NULL.
 * Looked up by exact link name, e.g. "\\??\\Z:". */
const char* xbox_LookupSymbolicLink(const char* link);
int xbox_SymbolicLinkAt(int index, const char **link, const char **target);
NTSTATUS __stdcall xbox_IoDeleteSymbolicLink(PXBOX_ANSI_STRING SymbolicLinkName);

/* ============================================================================
 * Crypto (kernel_crypto.c)
 * ============================================================================ */

VOID    __stdcall xbox_XcSHAInit(PXBOX_SHA_CONTEXT ShaContext);
VOID    __stdcall xbox_XcSHAUpdate(PXBOX_SHA_CONTEXT ShaContext, const UCHAR* Input, ULONG InputLength);
VOID    __stdcall xbox_XcSHAFinal(PXBOX_SHA_CONTEXT ShaContext, UCHAR* Digest);

VOID    __stdcall xbox_XcRC4Key(PXBOX_RC4_CONTEXT Rc4Context, ULONG KeyLength, const UCHAR* Key);
VOID    __stdcall xbox_XcRC4Crypt(PXBOX_RC4_CONTEXT Rc4Context, ULONG Length, UCHAR* Data);

VOID    __stdcall xbox_XcHMAC(const UCHAR* Key, ULONG KeyLength, const UCHAR* Data1, ULONG Data1Length, const UCHAR* Data2, ULONG Data2Length, UCHAR* Digest);

ULONG   __stdcall xbox_XcPKGetKeyLen(PVOID PublicKey);
ULONG   __stdcall xbox_XcPKDecPrivate(PVOID PrivateKey, PVOID Input, PVOID Output);
ULONG   __stdcall xbox_XcPKEncPublic(PVOID PublicKey, PVOID Input, PVOID Output);
BOOLEAN __stdcall xbox_XcVerifyPKCS1Signature(PVOID Signature, PVOID PublicKey, PVOID Digest);
ULONG   __stdcall xbox_XcModExp(PULONG Result, PULONG Base, PULONG Exponent, PULONG Modulus, ULONG ModulusLength);

VOID    __stdcall xbox_XcDESKeyParity(PUCHAR Key, ULONG KeyLength);
VOID    __stdcall xbox_XcKeyTable(ULONG CipherSelect, PVOID KeyTable, const UCHAR* Key);
VOID    __stdcall xbox_XcBlockCrypt(ULONG CipherSelect, PVOID Output, PVOID Input, PVOID KeyTable, ULONG Operation);
VOID    __stdcall xbox_XcBlockCryptCBC(ULONG CipherSelect, ULONG OutputLength, PVOID Output, PVOID Input, PVOID KeyTable, ULONG Operation, PVOID FeedbackVector);
ULONG   __stdcall xbox_XcCryptService(ULONG Operation, PVOID Param);
VOID    __stdcall xbox_XcUpdateCrypto(PVOID NewVector, PVOID RomVector);

/* ============================================================================
 * Miscellaneous stubs
 * ============================================================================ */

VOID    __stdcall xbox_WRITE_PORT_BUFFER_ULONG(PULONG Port, PULONG Buffer, ULONG Count);
VOID    __stdcall xbox_WRITE_PORT_BUFFER_USHORT(PUSHORT Port, PUSHORT Buffer, ULONG Count);
NTSTATUS __stdcall xbox_NtSetSystemTime(PLARGE_INTEGER SystemTime, PLARGE_INTEGER PreviousTime);

/* Display / AV - handled by D3D layer but declared here for thunk table */
ULONG   __stdcall xbox_AvGetSavedDataAddress(void);
VOID    __stdcall xbox_AvSendTVEncoderOption(PVOID RegisterBase, ULONG Option, ULONG Param, PULONG Result);
VOID    __stdcall xbox_AvSetSavedDataAddress(ULONG Address);
VOID    __stdcall xbox_AvSetDisplayMode(PVOID RegisterBase, ULONG Step, ULONG Mode, ULONG Format, ULONG Pitch, ULONG FrameBuffer);

/* SMBus (HalReadSMBusValue / HalWriteSMBusValue) */
NTSTATUS __stdcall xbox_HalReadSMBusValue(UCHAR SlaveAddress, UCHAR CommandCode, BOOLEAN ReadWordValue, PULONG DataValue);
NTSTATUS __stdcall xbox_HalWriteSMBusValue(UCHAR SlaveAddress, UCHAR CommandCode, BOOLEAN WriteWordValue, ULONG DataValue);

VOID    __stdcall xbox_HalRegisterShutdownNotification(PVOID ShutdownRegistration, BOOLEAN Register);
VOID       __stdcall xbox_DbgBreakPoint(void);
ULONGLONG  __stdcall xbox_KeQueryInterruptTime(void);
BOOLEAN __stdcall xbox_KeDisconnectInterrupt(PXBOX_KINTERRUPT Interrupt);

/* HAL data exports -- ordinals 40/41/42 and 356/357 are variables, not calls. */
extern ULONG            xbox_HalDiskCachePartitionCount;
extern XBOX_ANSI_STRING xbox_HalDiskModelNumber;
extern XBOX_ANSI_STRING xbox_HalDiskSerialNumber;
extern ULONG            xbox_HalBootSMCVideoMode;
extern PVOID            xbox_IdexChannelObject;

/* EEPROM / Non-Volatile Settings */
NTSTATUS __stdcall xbox_ExQueryNonVolatileSetting(ULONG ValueIndex, PULONG Type, PVOID Value, ULONG ValueLength, PULONG ResultLength);
NTSTATUS __stdcall xbox_ExSaveNonVolatileSetting(ULONG ValueIndex, ULONG Type, PVOID Value, ULONG ValueLength);

/* ---- AV Pack types (returned by AvSendTVEncoderOption) ---- */
#define AV_PACK_NONE            0x00
#define AV_PACK_STANDARD        0x01
#define AV_PACK_RFU             0x02
#define AV_PACK_SCART           0x03
#define AV_PACK_HDTV            0x04
#define AV_PACK_VGA             0x05
#define AV_PACK_SVIDEO          0x06

/* ---- Video standard, the second byte of the AVPACK query result ----
 *
 * AvSendTVEncoderOption(AV_OPTION_QUERY_AVPACK) does not return the pack type
 * alone: D3D reads the same word for the pack (0x000000FF), the video standard
 * (0x0000FF00) and the refresh rate (0x00C00000), and its mode table is keyed
 * on all three. Returning a bare pack byte leaves the standard as 0, which
 * matches no row in that table and fails device creation. */
#define AV_STANDARD_NTSC_M      0x01
#define AV_STANDARD_NTSC_J      0x02
#define AV_STANDARD_PAL_I       0x03
#define AV_STANDARD_SHIFT       8
#define AV_REFRESH_60Hz         0x00400000
#define AV_REFRESH_50Hz         0x00800000

/* ---- AV option codes for AvSendTVEncoderOption ----
 *
 * The XDK's numbering (XBA-133). nxdk's hal/video.h pins 6, 9, 11 and 14
 * (VIDEO_ENC_GET_SETTINGS, _VIDEOENABLE, _FLICKERFILTER, _SOFTEN_FILTER);
 * the rest follow the public list Cxbx-Reloaded keeps (EmuKrnlAv), which
 * agrees on those four. The old table had its own numbers: option 2 is
 * "enable closed captions", and its parameter was taken as a display mode. */
#define AV_OPTION_MACROVISION_MODE      1
#define AV_OPTION_ENABLE_CC             2
#define AV_OPTION_DISABLE_CC            3
#define AV_OPTION_SEND_CC_DATA          4
#define AV_QUERY_CC_STATUS              5
#define AV_QUERY_AV_CAPABILITIES        6
#define AV_OPTION_BLANK_SCREEN          9
#define AV_OPTION_MACROVISION_COMMIT    10
#define AV_OPTION_FLICKER_FILTER        11
#define AV_OPTION_ZERO_MODE             12
#define AV_OPTION_QUERY_MODE            13
#define AV_OPTION_ENABLE_LUMA_FILTER    14
#define AV_OPTION_GUESS_FIELD           15
#define AV_QUERY_ENCODER_TYPE           16
#define AV_QUERY_MODE_TABLE_VERSION     17
#define AV_OPTION_CGMS                  18
#define AV_OPTION_WIDESCREEN            19
/* The capabilities word carries the pack (see above): the name callers used. */
#define AV_OPTION_QUERY_AVPACK          AV_QUERY_AV_CAPABILITIES

/* ---- AV flags (for capabilities / display mode) ---- */
#define AV_FLAGS_HDTV_480i      0x00000001
#define AV_FLAGS_HDTV_480p      0x00000002
#define AV_FLAGS_HDTV_720p      0x00000004
#define AV_FLAGS_HDTV_1080i     0x00000008
#define AV_FLAGS_WIDESCREEN     0x00000010
#define AV_FLAGS_LETTERBOX      0x00000020
#define AV_FLAGS_60Hz           0x00000040
#define AV_FLAGS_50Hz           0x00000080
#define AV_FLAGS_INTERLACED     0x00000100

/* ---- SMBus slave addresses ---- */
#define SMC_SLAVE_ADDRESS       0x20    /* System Management Controller */
#define EEPROM_SLAVE_ADDRESS    0xA8    /* EEPROM */
#define TEMP_SLAVE_ADDRESS      0x98    /* Temperature sensor (ADM1032) */
#define ENCODER_SLAVE_ADDRESS   0xD4    /* TV encoder (Conexant/Focus) */

/* ---- SMC command codes ---- */
#define SMC_CMD_FIRMWARE_VER    0x01    /* SMC firmware version */
#define SMC_CMD_TRAY_STATE      0x03    /* DVD tray state */
#define SMC_CMD_AV_PACK         0x04    /* AV pack type */
/* The AV pack the SMC reports (its own numbering: 0 SCART, 1 HDTV, 2 VGA,
 * 3 RFU, 4 S-Video, 6 standard, 7 none): the HDTV pack (XBA-121). The same
 * value is HalBootSMCVideoMode, the word the kernel read from the SMC at boot. */
#define XBOX_SMC_AV_PACK        0x01u
#define SMC_CMD_CPU_TEMP        0x09    /* CPU temperature */
#define SMC_CMD_MB_TEMP         0x0A    /* Motherboard temperature */
#define SMC_CMD_FAN_SPEED       0x10    /* Fan speed */
#define SMC_CMD_INTERRUPT_REASON 0x11   /* Interrupt reason */
#define SMC_CMD_ERROR_CODE      0x0E    /* System error code */
#define SMC_CMD_POWER_FAN_MODE  0x05    /* Power/fan mode */
#define SMC_CMD_LED_OVERRIDE    0x07    /* LED override */
#define SMC_CMD_LED_STATES      0x08    /* LED states */
#define SMC_CMD_SCRATCH         0x1B    /* Scratch register */

/* ---- EEPROM non-volatile setting indices ----
 *
 * XC_VALUE_INDEX, as the kernel numbers them. The block from TIMEZONE_BIAS
 * through the parental-control entries used to be listed one higher than it
 * actually is, while ONLINE_IP_ADDRESS onward were already right - so a title
 * asking for 0x0A (parental control: games) was answered with XC_AUDIO's
 * flags. Halo compares its XBE certificate's GameRatings against that value
 * and boots to the dashboard when it loses the comparison, which it always
 * did against 0x00010001.
 */
/* The time-zone indices are nxdk's (xboxkrnl.h, XC_TZ_*): the standard
 * name, date and bias come first, then the daylight ones. They were listed
 * as name, name, date, date, so 2-5 answered the wrong field (XBA-133). */
#define XC_TIMEZONE_BIAS          0x00
#define XC_TZ_STD_NAME            0x01
#define XC_TZ_STD_DATE            0x02
#define XC_TZ_STD_BIAS            0x03
#define XC_TZ_DLT_NAME            0x04
#define XC_TZ_DLT_DATE            0x05
#define XC_TZ_DLT_BIAS            0x06
#define XC_LANGUAGE               0x07
#define XC_VIDEO                  0x08
#define XC_AUDIO                  0x09
#define XC_P_CONTROL_GAMES        0x0A
#define XC_P_CONTROL_PASSWORD     0x0B
#define XC_P_CONTROL_MOVIES       0x0C
#define XC_ONLINE_IP_ADDRESS      0x0D
#define XC_ONLINE_DNS_ADDRESS     0x0E
#define XC_ONLINE_DEFAULT_GATEWAY 0x0F
#define XC_ONLINE_SUBNET_MASK     0x10
#define XC_MISC                   0x11
#define XC_DVD_REGION             0x12
#define XC_MAX_OS                 0xFF
/* The factory section (nxdk xboxkrnl.h): the console's video standard and
 * refresh (AV region) and the game regions it plays (XGetGameRegion). */
#define XC_FACTORY_ETHERNET_ADDR  0x101   /* 6 bytes: the NIC's MAC (XBA-117) */
#define XC_FACTORY_AV_REGION      0x103
#define XC_FACTORY_GAME_REGION    0x104

/* Game regions: XC_FACTORY_GAME_REGION, and the XBE certificate's allowed
 * regions (+0xA0) use the same bits. */
#define XC_GAME_REGION_NA            0x00000001
#define XC_GAME_REGION_JAPAN         0x00000002
#define XC_GAME_REGION_RESTOFWORLD   0x00000004
#define XC_GAME_REGION_MANUFACTURING 0x80000000

/* XC_FACTORY_AV_REGION: the video standard (AV_STANDARD_* << 8) and refresh
 * (AV_REFRESH_*), the same fields as the AV capabilities word. */
#define XC_AV_REGION_NTSC_M       0x00400100
#define XC_AV_REGION_NTSC_J       0x00400200
#define XC_AV_REGION_PAL_I        0x00800300

/* The console's region and video settings (kernel_xbox.c, XBA-121), one
 * source for ExQueryNonVolatileSetting, the AV capabilities and the vblank:
 *  - region: RECOMP_GAME_REGION, else the first the title's certificate
 *    allows of NA, Japan, rest of world (NA when it names none);
 *  - standard and refresh: NTSC-M 60 Hz, NTSC-J 60 Hz, PAL-I 50 Hz;
 *  - XC_VIDEO: 60Hz (on NTSC, on PAL with RECOMP_PAL60=1), widescreen
 *    (RECOMP_WIDESCREEN=1), 480p (RECOMP_480P=1). */
void  xbox_ConsoleSetTitleRegions(ULONG CertGameRegions);
ULONG xbox_ConsoleGameRegion(void);
ULONG xbox_ConsoleAvRegion(void);
ULONG xbox_ConsoleVideoFlags(void);
/* The AV capabilities word (AV query 6): pack, standard, refresh, user flags. */
ULONG xbox_AvCapabilities(void);
/* The refresh the title's display runs at: 50 for a PAL-I 576-line mode set
 * by AvSetDisplayMode, else 60; before any mode, the console's refresh. */
ULONG xbox_AvRefreshHz(void);
/* The lines that display shows: 480, 576 at 50 Hz, 720 or 1080 in those HDTV
 * modes. What the scanline register counts up to (nv2a_raster_line.h). */
ULONG xbox_AvActiveLines(void);

/* Older spellings kept so existing call sites still build. */
#define XC_PARENTAL_CONTROL       XC_P_CONTROL_GAMES
#define XC_PARENTAL_PASSWORD      XC_P_CONTROL_PASSWORD

/* Video flags in XC_VIDEO: raw EEPROM bits in the high half-word (XAPI reads raw >> 16 & 0x5F). */
#define XC_VIDEO_FLAGS_WIDESCREEN   0x00010000
#define XC_VIDEO_FLAGS_HDTV_720p    0x00020000
#define XC_VIDEO_FLAGS_HDTV_1080i   0x00040000
#define XC_VIDEO_FLAGS_HDTV_480p    0x00080000
#define XC_VIDEO_FLAGS_LETTERBOX    0x00100000
#define XC_VIDEO_FLAGS_60Hz         0x00400000

/* Unknown ordinals - stub */
VOID    __stdcall xbox_Unknown_8(void);
VOID    __stdcall xbox_Unknown_23(void);
VOID    __stdcall xbox_Unknown_42(void);

/* ============================================================================
 * Debug/Logging
 * ============================================================================ */

/* Log levels */
#define XBOX_LOG_ERROR   0
#define XBOX_LOG_WARN    1
#define XBOX_LOG_INFO    2
#define XBOX_LOG_DEBUG   3
#define XBOX_LOG_TRACE   4

void xbox_log(int level, const char* subsystem, const char* fmt, ...);

#ifdef _DEBUG
#define XBOX_TRACE(subsystem, fmt, ...) xbox_log(XBOX_LOG_TRACE, subsystem, fmt, ##__VA_ARGS__)
#else
#define XBOX_TRACE(subsystem, fmt, ...) ((void)0)
#endif

#define XBOX_LOG_FILE    "FILE"
#define XBOX_LOG_MEM     "MEM"
#define XBOX_LOG_THREAD  "THREAD"
#define XBOX_LOG_SYNC    "SYNC"
#define XBOX_LOG_HAL     "HAL"
#define XBOX_LOG_RTL     "RTL"
#define XBOX_LOG_POOL    "POOL"
#define XBOX_LOG_IO      "IO"
#define XBOX_LOG_OB      "OB"
#define XBOX_LOG_CRYPTO  "CRYPTO"
#define XBOX_LOG_XBOX    "XBOX"
#define XBOX_LOG_THUNK   "THUNK"
#define XBOX_LOG_PATH    "PATH"

/* Vblanks the runtime has raised since start (0 while RECOMP_VBLANK is off):
 * the clock a held flip waits on (nv2a_flip_hold.h). Interlaced output shows
 * one field per vblank, so its low bit is the field parity that the field pin
 * (port 0x80C0) reports. */
uint32_t xbox_VblankCount(void);
uint64_t xbox_VblankStartNs(void);   /* when the last one was, 0 before any (nv2a_raster_line.h) */
/* A function to run on every vblank, on the timer thread right after the
 * count (either schedule); NULL removes it. One hook: a later call replaces
 * it. It must be short and must not wait on guest threads -- the vblank's
 * interrupt follows it. The POSIX overlay scan-out (src/video/pvideo_posix.c)
 * registers here, so the kernel does not link against the window. */
void xbox_VblankHookSet(void (*hook)(void));

/* cpuid for lifted code (kernel_hal.c): the Xbox's Pentium III. Also declared
 * in templates/runtime/recomp_types.h for generated code. */
void xbox_Cpuid(uint32_t leaf, uint32_t subleaf, uint32_t out[4]);
/* RECOMP_VBLANK's mode (kernel_bridge.c): off when unset, empty or "0",
 * even with paced_wanted; the 60 Hz schedule with the vblank-ack thread when
 * it is "paced" or paced_wanted (the gate or the flip hold is on); otherwise
 * the tick v0.14.0 had. Pure, for tests/vblank_ack. */
enum { XBOX_VBLANK_OFF, XBOX_VBLANK_TICK, XBOX_VBLANK_PACED };
int xbox_VblankMode(const char *env, int paced_wanted);

/* One vblank's acknowledgement (kernel_bridge.c, the vblank-ack thread):
 * waits for the DPC's write of the PCRTC_INTR_0 vblank bit and clears it and
 * PMC_INTR_0's PCRTC bit. Yields for 2 ms, then waits on `rearm` in 1 ms
 * steps, and past a second in 16 ms ones, for as long as the PMC bit is up.
 * While *tick_busy is set the PCRTC bit is a vblank being raised, not an
 * ack, and is left. late_ms is how late a late ack came. Not static so
 * tests/vblank_ack can drive it against plain words. */
enum { XBOX_VBL_ACK_ON_TIME, XBOX_VBL_ACK_LATE, XBOX_VBL_ACK_REARMED,
       XBOX_VBL_ACK_NONE };
int xbox_VblankAckWait(volatile uint32_t *pcrtc_intr, volatile uint32_t *pmc_intr,
                       volatile LONG *tick_busy, HANDLE rearm, long *late_ms);
/* One vblank's status bits (kernel_bridge.c, kernel_vblank_raise): latches
 * PMC_INTR_0's PCRTC bit and returns whether the NV2A's interrupt line goes
 * up. With PMC_INTR_EN_0 at 0 (the XDK ISR's mask while its DPC is queued or
 * running) it stays down: 0, PCRTC_INTR_0 and *tick_busy are left, and no
 * ISR is to be posted. Otherwise 1, with PCRTC_INTR_0's bit and *tick_busy
 * set for the ISR. Not static so tests/vblank_ack can drive it. */
int xbox_VblankRaiseBits(volatile uint32_t *pcrtc_intr, volatile uint32_t *pmc_intr,
                         volatile uint32_t *pmc_intr_en, volatile LONG *tick_busy);
/* The bits half of arming the vblank ack watch (kernel_bridge.c): with
 * `raised` (this tick set PCRTC_INTR_0's vblank bit for the ISR) the bit is
 * cleared, then *tick_busy is dropped. A masked tick passes 0: it set no
 * PCRTC bit, so one that is up is the DPC's ack, and it is left for the
 * watch. Not static so tests/vblank_ack can drive it. */
void xbox_VblankArmBits(volatile uint32_t *pcrtc_intr, volatile LONG *tick_busy,
                        int raised);
/* Whether the nv2a-ack thread should leave PMC_INTR_0's PCRTC bit and
 * PCRTC_INTR_0's vblank bit to the vblank-ack thread: it runs, and an ack
 * has come (or a vblank is being raised) within the last second. */
int xbox_VblankAckHeld(void);

/* ============================================================================
 * Quick reboot into the running title (kernel_reboot.c)
 *
 * HalReturnToFirmware(2) after XLaunchNewImage is how a title hands off to an
 * image -- and a title that names its own default.xbe is restarting itself
 * (Fable's Pause -> Quit -> Confirm goes back to its main menu that way). The
 * bridge then writes the launch data page to <save dir>/launch_data.bin and
 * calls the restart handler; the next process's kernel init loads the page
 * back into LaunchDataPage (export 164) and deletes the file, so
 * XGetLaunchInfo returns what the previous run left. docs/runtime/README.md
 * « Quick reboot ».
 * ============================================================================ */

#define XBOX_LAUNCH_PAGE_BYTES   4096   /* header 0x400 + 3072 bytes of data */
#define XBOX_LAUNCH_DATA_FILE    "launch_data.bin"
#define XBOX_RESTART_MAX         3      /* restarts allowed ... */
#define XBOX_RESTART_WINDOW_S    30     /* ... within this many seconds */

/* Starts the title again from scratch. Returns only when it could not; the
 * caller then exits as before. The desktop default re-executes the running
 * binary with the same arguments (execv; on Windows CreateProcess and
 * ExitProcess). Android's shell installs one that asks the launcher process
 * to start the game activity again. NULL restores the default. Any thread. */
typedef void (*xbox_restart_handler)(void);
void xbox_SetRestartHandler(xbox_restart_handler fn);

/* The launch data file: magic "XBLD", version 1, the restart times (Unix
 * seconds, oldest first, at most XBOX_RESTART_MAX) and the 4096-byte page.
 * write: 0 on success. read: 0 on success, the page and times filled; the
 * file is left in place (xbox_launch_data_take deletes it). */
int xbox_launch_data_write(const char *path, const uint8_t *page,
                           const int64_t *times, int ntimes);
int xbox_launch_data_read(const char *path, uint8_t *page,
                          int64_t *times, int *ntimes);

/* Kernel init: <save dir>/launch_data.bin into page, then the file deleted;
 * the restart times are kept for the cap. 0 when there was a page. */
int xbox_launch_data_take(uint8_t *page);

/* Whether a launch path ("\Device\CdRom0;default.xbe": directory, ';',
 * file, as XLaunchNewImage writes it) names image ("\Device\CdRom0\
 * default.xbe", XeImageFileName). Case-insensitive. */
int xbox_launch_path_is_image(const char *launch_path, const char *image_path);

/* How many of times[0..n) fall within XBOX_RESTART_WINDOW_S before now. */
int xbox_restart_recent(const int64_t *times, int n, int64_t now);

/* The quick reboot itself: refuses past the cap, writes the page and calls the
 * handler. Returns only when the title was not restarted. */
void xbox_quick_reboot(const uint8_t *page);

/* XBA-82: XLaunchNewImage to another image of the disc. Looks the disc path
 * up in $RECOMP_IMAGE_MAP (lines "<disc path>\t<target>", written by
 * tools.prepare or the Android pack loader), writes the launch data page as a
 * quick reboot does, and hands over: the image handler when one is set, else
 * (desktop POSIX) an exec of the target executable in this process. Returns
 * only when it could not (no map, no line, exec failed): the caller exits as
 * before. */
int  xbox_launch_image(const char *launch_path, const uint8_t *page);
void xbox_launch_rel_path(const char *launch_path, char *out, size_t n);

/* A host with no exec hand-over (Android) takes the launch itself: the map's
 * target for the image ("<disc path>\t<target>"), called after the launch data
 * page is written; returns only when it could not hand over. Set, it is used
 * on every host instead of the exec. NULL: none. */
typedef void (*xbox_image_handler)(const char *target);
void xbox_SetImageHandler(xbox_image_handler fn);

/* XeImageFileName's text for the running image: "\Device\CdRom0\" and
 * $RECOMP_IMAGE (the image's disc path, set by whoever started a secondary
 * image), else "\Device\CdRom0\default.xbe". */
const char *xbox_image_file_name(void);
/* Kernel init: xbox_XeImageFileName (the host copy) set to it. */
void xbox_image_file_name_init(void);

/* ============================================================================
 * The title leaving by itself (kernel_reboot.c, XBA K-2)
 *
 * HalReturnToFirmware with nothing to hand over to (the dashboard, an image
 * this build cannot start, a refused restart) and HalInitiateShutdown end the
 * run. They are called on a guest thread while the window, audio and the other
 * guest threads still run, so exit() there runs atexit handlers and C++
 * destructors under them: on Android that ended in « FORTIFY:
 * pthread_mutex_lock called on a destroyed mutex », SIGABRT and a crash report
 * for a title that merely quit. docs/runtime/README.md « The title leaving ».
 * ============================================================================ */

/* Called with a one-line reason (xbox_exit_reason) before the process ends.
 * Android's shell installs one that opens the launcher saying why
 * (shell_main.c). Returns only when it could not hand over; the process then
 * ends as below. NULL: none (desktop default). Any thread. */
typedef void (*xbox_exit_handler)(const char *why);
void xbox_SetExitHandler(xbox_exit_handler fn);

/* The reason, for the player: "the game returned to the dashboard (routine
 * 2)", "... (routine 2, dashboard reason 3)", "the game asked to start
 * d:\x.xbe, which this build cannot start (routine 2)", "the game shut the
 * console down". launch_path: the launch data page's path, or NULL when there
 * is no page; dash_reason: the first dword of its launch data (XapiBootToDash
 * puts its reason there), 0 when none. */
void xbox_exit_reason(char *out, size_t n, int shutdown, unsigned routine,
                      const char *launch_path, uint32_t dash_reason);

/* Ends the run: "[EXIT] <why>" on stderr, the exit handler, then on Android
 * recomp_quit(0) (exit hook, flush, log drain, _exit: no atexit, no
 * destructors), elsewhere ExitProcess(0) as before. why NULL: the routine's
 * default reason. Does not return. */
void xbox_title_exit(unsigned routine, const char *why);

/* xbox_title_exit with the process's exit status given: the same "[EXIT]
 * <why>" line, exit handler and ending, with `status` in place of 0. A title
 * that stops on an error (KeBugCheck) ends here with a non-zero status, so a
 * script or the compat runner sees a failure, and on Android the launcher
 * still shows the reason. why NULL or empty: "the game stopped". Does not
 * return. */
void xbox_title_stop(int status, const char *why);

/* xbox_HalReturnToFirmware with the bridge's reason (kernel_hal.c). */
void xbox_HalReturnToFirmwareWhy(ULONG Routine, const char *why);

/* The save directory as a UTF-8 path (kernel_path.c). */
const char *xbox_path_save_dir_utf8(void);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_KERNEL_H */
