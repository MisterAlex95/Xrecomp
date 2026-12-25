/*
 * kernel_file.c - Xbox File I/O
 *
 * Implements the Nt*File kernel functions. All Xbox device paths are
 * translated through kernel_path.c before use.
 *
 * The Xbox kernel uses NT-style file I/O with ANSI strings in
 * OBJECT_ATTRIBUTES (unlike Windows NT, which uses Unicode).
 *
 * Two backends:
 *   _WIN32  -> Win32 CreateFileW / ReadFile / FindFirstFileW ...
 *   POSIX   -> open / read / write / stat / opendir ...
 * The Xbox semantics (disposition mapping, IO_STATUS_BLOCK, info classes)
 * are identical on both; only the host syscalls differ.
 */

#define _GNU_SOURCE   /* FNM_CASEFOLD */
#include "kernel.h"
#include "prep_progress.h"
#include "xbox_memory_layout.h"     /* RECOMP_TLS */
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <dirent.h>
#include <fnmatch.h>
#include "kernel_disc.h"
#include "kernel_kobj_state.h"
#endif

/* xbox_FileIoKeepPosition (kernel.h). */
static RECOMP_TLS int s_keep_position;

void xbox_FileIoKeepPosition(int keep)
{
    s_keep_position = keep;
}

/* Get the ANSI path from OBJECT_ATTRIBUTES (platform-independent). */
static const char* get_xbox_path(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes)
{
    if (!ObjectAttributes || !ObjectAttributes->ObjectName ||
        !ObjectAttributes->ObjectName->Buffer)
        return NULL;
    return ObjectAttributes->ObjectName->Buffer;
}

/* Xbox volume geometry.
 *
 * FATX uses 16 KB clusters: 512-byte sectors, 32 sectors per cluster. That is
 * not cosmetic. A title's CRT startup asks for FileFsSizeInformation and
 * multiplies SectorsPerAllocationUnit by BytesPerSector, then *requires* the
 * product to equal the cluster size it was built for. Half-Life 2 checks for
 * 0x4000 and returns STATUS_DEVICE_NOT_READY (0xC000014F) otherwise, which
 * aborts CRT init before main ever runs -- the process then exits cleanly,
 * which reads as a title that did nothing rather than one that failed.
 *
 * Reporting the host's PC-typical 4 KB cluster (512 x 8) fails that check.
 *
 * The utility drive is the exception: XMountUtilityDrive formats it with the
 * cluster size the XBE's init flags ask for (16, 32, 64 or 128 KB), then asks
 * for the size back and gives up when it differs. So a partition image answers
 * what its own FATX header says (fatx_header_spc). */
#define XBOX_BYTES_PER_SECTOR       512u
#define XBOX_SECTORS_PER_CLUSTER    32u      /* 512 * 32 = 16384 */

/* Sectors per cluster from a volume's first bytes: "FATX", serial number,
 * sectors per cluster. The default for anything that is not a FATX header (a
 * file of the title's, an image not formatted yet) or not a size FATX has. */
#define FATX_HEADER_BYTES 12u
static ULONG fatx_header_spc(const uint8_t *h, size_t n)
{
    uint32_t spc;
    if (n < FATX_HEADER_BYTES || memcmp(h, "FATX", 4) != 0)
        return XBOX_SECTORS_PER_CLUSTER;
    memcpy(&spc, h + 8, 4);
    if (spc < 1u || spc > 256u || (spc & (spc - 1u)))
        return XBOX_SECTORS_PER_CLUSTER;
    return spc;
}

/* 1 for "Partition<digit>.img", the name kernel_path.c gives a bare
 * partition's image: a title's own file is never read as a volume. */
static int is_partition_image(const char *name)
{
    return strncmp(name, "Partition", 9) == 0 && name[9] >= '0' && name[9] <= '9' &&
           strcmp(name + 10, ".img") == 0;
}

/* A partition opened as a directory gets the directory its image is in (see
 * NtCreateFile), which does not say which partition: the digit of the last one
 * opened so. XAPI opens the volume, asks for its size and closes it. */
static volatile char s_volume_digit;

static void note_volume_open(const char *image)
{
    if (is_partition_image(image))
        s_volume_digit = image[9];
}

/* ======================================================================== */
/* Shared by both backends. kernel_bridge.c calls xbox_LastFileError()
 * unconditionally, so defining it only under _WIN32 leaves every POSIX link
 * with an undefined symbol -- invisible until something links an executable,
 * because a static archive never resolves its own references.
 *
 * Both backends set it on a failed open: the Win32 error, or on POSIX the
 * Win32 code its errno corresponds to (NtCreateFile only). */
uint32_t g_xbox_last_file_error;

uint32_t xbox_LastFileError(void)
{
    return g_xbox_last_file_error;
}

/* NtQueryVolumeInformationFile's classes other than the size, shared by both
 * backends. Xbox layouts (32-bit, OCHAR strings):
 *   1 FileFsVolumeInformation: VolumeCreationTime (8), VolumeSerialNumber,
 *     VolumeLabelLength, SupportsObjects (BOOLEAN), VolumeLabel[] at 17;
 *   4 FileFsDeviceInformation: DeviceType, Characteristics;
 *   5 FileFsAttributeInformation: FileSystemAttributes,
 *     MaximumComponentNameLength, FileSystemNameLength, FileSystemName[] at 12.
 * Class 1 is what XFONT asks right after it opens a bitmap font: answered
 * STATUS_NOT_IMPLEMENTED it gives the font up without reading a byte, and a
 * title drawing its text with XFONT (SpikeOut: Battle Street) shows none.
 * Returns 0 for a class it does not know (the caller logs it). */
static NTSTATUS fs_query_common(int disc, PVOID buf, ULONG len, int cls, ULONG *info, int *known)
{
    uint8_t *b = (uint8_t *)buf;
    *known = 1;
    switch (cls) {
    case XboxFileFsVolumeInformation: {
        uint32_t serial = disc ? 0x58424F58u : 0x46415458u;   /* "XBOX" / "FATX" */
        if (len < 17)
            return STATUS_INFO_LENGTH_MISMATCH;
        memset(b, 0, len < 24 ? len : 24);
        memcpy(b + 8, &serial, 4);                 /* VolumeLabelLength 0, SupportsObjects FALSE */
        *info = 17;
        return STATUS_SUCCESS;
    }
    case XboxFileFsDeviceInformation: {
        uint32_t type = disc ? 0x02u : 0x07u;      /* FILE_DEVICE_CD_ROM / FILE_DEVICE_DISK */
        uint32_t chars = disc ? 0x01u | 0x02u : 0; /* removable, read-only */
        if (len < 8)
            return STATUS_INFO_LENGTH_MISMATCH;
        memcpy(b, &type, 4);
        memcpy(b + 4, &chars, 4);
        *info = 8;
        return STATUS_SUCCESS;
    }
    case XboxFileFsAttributeInformation: {
        const char *name = disc ? "CDFS" : "FATX";
        uint32_t attrs = disc ? 0x00080000u : 0;   /* FILE_READ_ONLY_VOLUME */
        uint32_t maxlen = disc ? 255u : 42u, nlen = 4, n;
        if (len < 12)
            return STATUS_INFO_LENGTH_MISMATCH;
        memcpy(b, &attrs, 4);
        memcpy(b + 4, &maxlen, 4);
        n = len - 12 < nlen ? len - 12 : nlen;
        memcpy(b + 8, &nlen, 4);
        memcpy(b + 12, name, n);
        *info = 12 + n;
        return n < nlen ? STATUS_BUFFER_OVERFLOW : STATUS_SUCCESS;
    }
    default:
        *known = 0;
        return STATUS_NOT_IMPLEMENTED;
    }
}

/* IoStatusBlock->Information after a successful create: what happened, as
 * NT reports it (FILE_SUPERSEDED 0, FILE_OPENED 1, FILE_CREATED 2,
 * FILE_OVERWRITTEN 3). XAPI's CreateFile derives its last error from it:
 * OPEN_ALWAYS + FILE_OPENED and CREATE_ALWAYS + FILE_OVERWRITTEN set
 * ERROR_ALREADY_EXISTS. It was "2 for FILE_CREATE, else 1", so an
 * OPEN_ALWAYS that created the file said it already existed. */
static ULONG create_information(ULONG disposition, int existed)
{
    if (!existed)
        return 2;                                   /* FILE_CREATED */
    switch (disposition) {
        case XBOX_FILE_SUPERSEDE:    return 0;      /* FILE_SUPERSEDED */
        case XBOX_FILE_OVERWRITE:
        case XBOX_FILE_OVERWRITE_IF: return 3;      /* FILE_OVERWRITTEN */
        default:                     return 1;      /* FILE_OPENED */
    }
}

/* NtQueryDirectoryFile's buffer rules, for every backend. A buffer smaller
 * than the entry header is STATUS_INFO_LENGTH_MISMATCH before anything is
 * consumed; the header was written whatever Length said, past the end of a
 * short buffer. A name that does not fit is copied as far as it goes and
 * the call answers STATUS_BUFFER_OVERFLOW with the bytes actually returned;
 * it answered success and counted a name it had not copied. */
#define DIR_ENTRY_HEADER ((ULONG)offsetof(XBOX_FILE_DIRECTORY_INFORMATION, FileName))

static NTSTATUS dir_entry_name(PXBOX_FILE_DIRECTORY_INFORMATION entry, ULONG Length,
                               const char *name, ULONG name_len,
                               PXBOX_IO_STATUS_BLOCK IoStatusBlock)
{
    ULONG room = Length - DIR_ENTRY_HEADER;
    ULONG copy = name_len < room ? name_len : room;
    NTSTATUS st = copy < name_len ? STATUS_BUFFER_OVERFLOW : STATUS_SUCCESS;
    entry->FileNameLength = name_len;
    if (copy)
        memcpy(entry->FileName, name, copy);
    IoStatusBlock->Status = st;
    IoStatusBlock->Information = DIR_ENTRY_HEADER + copy;
    return st;
}

#if defined(_WIN32)
/* ====================  Win32 backend  =================================== */
/* ======================================================================== */

/* Convert Xbox create disposition to Win32 */
static DWORD xbox_disposition_to_win32(ULONG Disposition)
{
    switch (Disposition) {
        case XBOX_FILE_SUPERSEDE:    return CREATE_ALWAYS;
        case XBOX_FILE_OPEN:         return OPEN_EXISTING;
        case XBOX_FILE_CREATE:       return CREATE_NEW;
        case XBOX_FILE_OPEN_IF:      return OPEN_ALWAYS;
        case XBOX_FILE_OVERWRITE:    return TRUNCATE_EXISTING;
        case XBOX_FILE_OVERWRITE_IF: return CREATE_ALWAYS;
        default:                     return OPEN_EXISTING;
    }
}

/* Convert Xbox access mask to Win32 */
static DWORD xbox_access_to_win32(ACCESS_MASK Access)
{
    DWORD result = 0;
    if (Access & XBOX_GENERIC_READ)           result |= GENERIC_READ;
    if (Access & XBOX_GENERIC_WRITE)          result |= GENERIC_WRITE;
    if (Access & XBOX_GENERIC_ALL)            result |= GENERIC_ALL;
    if (Access & XBOX_FILE_READ_DATA)         result |= FILE_READ_DATA;
    if (Access & XBOX_FILE_WRITE_DATA)        result |= FILE_WRITE_DATA;
    if (Access & XBOX_FILE_APPEND_DATA)       result |= FILE_APPEND_DATA;
    if (Access & XBOX_FILE_READ_ATTRIBUTES)   result |= FILE_READ_ATTRIBUTES;
    if (Access & XBOX_FILE_WRITE_ATTRIBUTES)  result |= FILE_WRITE_ATTRIBUTES;
    if (Access & XBOX_SYNCHRONIZE)            result |= SYNCHRONIZE;
    if (Access & XBOX_DELETE)                  result |= DELETE;
    if (result == 0 || result == SYNCHRONIZE)
        result |= GENERIC_READ;
    return result;
}

/* Convert Xbox share access to Win32 */
static DWORD xbox_share_to_win32(ULONG Share)
{
    DWORD result = 0;
    if (Share & 0x01) result |= FILE_SHARE_READ;
    if (Share & 0x02) result |= FILE_SHARE_WRITE;
    if (Share & 0x04) result |= FILE_SHARE_DELETE;
    return result;
}

/* FATX overwrite semantics (Win32 side; the POSIX backend below has the
 * same rule and the long story, at s_overwrite_pending).
 *
 * An overwrite open (FILE_SUPERSEDE, FILE_OVERWRITE, FILE_OVERWRITE_IF) of an
 * existing file sets its size to 0 on FATX, but FATX keeps no valid-data
 * length, so a later SetEndOfFile that grows the file brings back the bytes
 * already on disk. A title's z: texture cache can depend on it: it writes
 * x.tmp, reopens it with CREATE_ALWAYS, only sets the end of file to the true
 * size, and renames it to x.dat. CREATE_ALWAYS / TRUNCATE_EXISTING on NTFS (and
 * Wine's ftruncate) zero-fill on the regrow, so every cache file came out as
 * zeros of the right length.
 *
 * So an overwrite of an existing non-empty file opens it with OPEN_EXISTING
 * and marks the handle pending. If the first thing done with it is setting
 * the end of file, that is a plain SetEndOfFile to the new size, which keeps
 * the bytes below it. Anything else (read, write, size query, allocation,
 * close) first truncates to 0, the normal overwrite. A position query does
 * not settle: XAPI SetEndOfFile makes one before it sets the end of file. */
#define FATX_PENDING_MAX 64
static HANDLE s_overwrite_pending[FATX_PENDING_MAX];
static SRWLOCK s_overwrite_lock = SRWLOCK_INIT;

static int disposition_overwrites(ULONG disposition)
{
    return disposition == XBOX_FILE_SUPERSEDE
        || disposition == XBOX_FILE_OVERWRITE
        || disposition == XBOX_FILE_OVERWRITE_IF;
}

/* Mark h pending. Returns 0 if the table is full. */
static int overwrite_mark(HANDLE h)
{
    int i, ok = 0;
    AcquireSRWLockExclusive(&s_overwrite_lock);
    for (i = 0; i < FATX_PENDING_MAX; i++)
        if (!s_overwrite_pending[i]) { s_overwrite_pending[i] = h; ok = 1; break; }
    ReleaseSRWLockExclusive(&s_overwrite_lock);
    return ok;
}

/* Take the pending mark without truncating. Returns 1 if h was pending. */
static int overwrite_take(HANDLE h)
{
    int i, was = 0;
    if (!h || h == INVALID_HANDLE_VALUE)
        return 0;
    AcquireSRWLockExclusive(&s_overwrite_lock);
    for (i = 0; i < FATX_PENDING_MAX; i++)
        if (s_overwrite_pending[i] == h) { s_overwrite_pending[i] = NULL; was = 1; break; }
    ReleaseSRWLockExclusive(&s_overwrite_lock);
    return was;
}

/* Truncate to 0, keeping the file pointer where it was. */
static void truncate_to_zero(HANDLE h)
{
    LARGE_INTEGER cur, zero;
    zero.QuadPart = 0;
    if (!SetFilePointerEx(h, zero, &cur, FILE_CURRENT))
        cur.QuadPart = 0;
    SetFilePointerEx(h, zero, NULL, FILE_BEGIN);
    if (!SetEndOfFile(h))
        xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                 "overwrite: truncate failed err=%u", GetLastError());
    SetFilePointerEx(h, cur, NULL, FILE_BEGIN);
}

/* Finish a pending overwrite: truncate to 0. */
static void overwrite_settle(HANDLE h)
{
    if (overwrite_take(h))
        truncate_to_zero(h);
}

/* The access a handle was granted (0 if it cannot be read), for failure
 * reports: ERROR_ACCESS_DENIED on a handle says little without it. */
static ULONG handle_granted_access(HANDLE h)
{
    typedef LONG (WINAPI *query_object_fn)(HANDLE, int, PVOID, ULONG, PULONG);
    static query_object_fn query;
    ULONG info[14];                 /* PUBLIC_OBJECT_BASIC_INFORMATION */
    if (!query)
        query = (query_object_fn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),
                                                "NtQueryObject");
    if (!query || query(h, 0 /* ObjectBasicInformation */, info, sizeof info, NULL) < 0)
        return 0;
    return info[1];                 /* GrantedAccess */
}

/* Setting a file's end or its allocation needs write access, on the Xbox as
 * on NT: the I/O manager answers STATUS_ACCESS_DENIED for a handle opened
 * without FILE_WRITE_DATA before the file system sees the call. XAPI's
 * SetEndOfFile on a save a title opened only to read (one did that for every
 * slot it loaded) used to reach the host call, fail with err=5 and print a
 * warning each time. Unknown access (the query failed) is treated as
 * writable, so the host call still decides. */
static int handle_may_write(HANDLE h)
{
    ULONG granted = handle_granted_access(h);
    return !granted || (granted & (FILE_WRITE_DATA | GENERIC_WRITE | GENERIC_ALL)) != 0;
}

/* The missing-file report's high/low split: a miss under a directory that
 * exists is a file the dump lacks; one under a directory that does not is
 * usually a title probing a loose-file layout it never shipped. Same answer
 * as the POSIX version below for the same tree. */
int xbox_host_parent_exists(const xbox_host_char *host_path)
{
    WCHAR dir[MAX_PATH];
    const WCHAR *cut;
    DWORD attrs;

    if (!host_path)
        return 0;
    cut = wcsrchr(host_path, L'\\');
    {
        const WCHAR *fwd = wcsrchr(host_path, L'/');
        if (fwd && (!cut || fwd > cut)) cut = fwd;
    }
    if (!cut || cut == host_path || (size_t)(cut - host_path) >= MAX_PATH)
        return 0;
    memcpy(dir, host_path, (size_t)(cut - host_path) * sizeof(WCHAR));
    dir[cut - host_path] = 0;
    attrs = GetFileAttributesW(dir);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

/* Translate an Xbox OBJECT_ATTRIBUTES path to a Win32 wide path */
static BOOL translate_obj_path(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes,
                               WCHAR* win_path, DWORD buf_size)
{
    const char* xbox_path = get_xbox_path(ObjectAttributes);
    if (!xbox_path)
        return FALSE;
    if (ObjectAttributes->RootDirectory && xbox_path[0] != '\\' &&
        !(xbox_path[0] && xbox_path[1] == ':')) {
        /* XDeleteSaveGame opens each child relative to its save directory.
         * No "..": it would climb out of the directory (KRN-7). */
        if (xbox_path_has_dot_dot(xbox_path))
            return FALSE;
        DWORD used = GetFinalPathNameByHandleW(ObjectAttributes->RootDirectory,
            win_path, buf_size, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!used || used >= buf_size || used + 1 >= buf_size) return FALSE;
        if (win_path[used - 1] != L'\\') win_path[used++] = L'\\';
        int count = MultiByteToWideChar(CP_ACP, 0, xbox_path, -1,
            win_path + used, (int)(buf_size - used));
        return count != 0;
    }
    return xbox_translate_path(xbox_path, win_path, buf_size);
}

NTSTATUS __stdcall xbox_NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
    ULONG CreateDisposition, ULONG CreateOptions)
{
    WCHAR win_path[MAX_PATH];
    HANDLE h;
    DWORD flags_and_attrs = FILE_ATTRIBUTE_NORMAL;
    int existed = 1, device_dir = 0;
    (void)AllocationSize;

    if (!FileHandle || !ObjectAttributes)
        return STATUS_INVALID_PARAMETER;

    if (!translate_obj_path(ObjectAttributes, win_path, MAX_PATH)) {
        xbox_log(XBOX_LOG_ERROR, XBOX_LOG_FILE, "NtCreateFile: path translation failed");
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }

    /* A partition device opened as a directory.
     *
     * The path layer maps \Device\Harddisk0\PartitionN to a PartitionN.img
     * backing file, but a title asking for free space opens the partition with
     * FILE_DIRECTORY_FILE | FILE_OPEN_FOR_FREE_SPACE_QUERY -- it wants the
     * volume, not the bytes. Opening a regular file as a directory fails, and
     * the title reads STATUS_OBJECT_PATH_NOT_FOUND as "no such volume".
     *
     * Half-Life 2's CRT probes partition0 this way during startup and treats
     * the failure as fatal. Redirecting to the directory that holds the image
     * gives a handle that is valid for exactly what the caller is going to do
     * with it, which is NtQueryVolumeInformationFile. */
    if ((CreateOptions & XBOX_FILE_DIRECTORY_FILE) &&
        GetFileAttributesW(win_path) != INVALID_FILE_ATTRIBUTES &&
        !(GetFileAttributesW(win_path) & FILE_ATTRIBUTE_DIRECTORY)) {
        WCHAR *slash = wcsrchr(win_path, L'\\');
        if (slash && slash != win_path) {
            char image[24];
            if (WideCharToMultiByte(CP_UTF8, 0, slash + 1, -1, image, sizeof image, NULL, NULL))
                note_volume_open(image);
            *slash = 0;
            device_dir = 1;
            xbox_log(XBOX_LOG_INFO, XBOX_LOG_FILE,
                     "NtCreateFile: directory open of a device image, "
                     "using its containing directory instead");
        }
    }

    /* An existing directory opens without FILE_DIRECTORY_FILE too, but Win32
     * only allows that with backup semantics. */
    if (!(CreateOptions & (XBOX_FILE_DIRECTORY_FILE | XBOX_FILE_NON_DIRECTORY_FILE))) {
        DWORD existing = GetFileAttributesW(win_path);
        if (existing != INVALID_FILE_ATTRIBUTES && (existing & FILE_ATTRIBUTE_DIRECTORY))
            CreateOptions |= XBOX_FILE_DIRECTORY_FILE;
    }

    if (CreateOptions & XBOX_FILE_DIRECTORY_FILE) {
        if (CreateDisposition == XBOX_FILE_CREATE || CreateDisposition == XBOX_FILE_OPEN_IF) {
            if (CreateDirectoryW(win_path, NULL))
                existed = 0;
            else if (GetLastError() == ERROR_ALREADY_EXISTS
                     && CreateDisposition == XBOX_FILE_CREATE && !device_dir) {
                /* CreateDirectory / XCreateSaveGame(CREATE_NEW) on an
                 * existing one must fail, as on the console. */
                g_xbox_last_file_error = ERROR_ALREADY_EXISTS;
                if (IoStatusBlock) {
                    IoStatusBlock->Status = STATUS_OBJECT_NAME_COLLISION;
                    IoStatusBlock->Information = 0;
                }
                return STATUS_OBJECT_NAME_COLLISION;
            }
        }
        h = CreateFileW(win_path, xbox_access_to_win32(DesiredAccess),
            xbox_share_to_win32(ShareAccess), NULL, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS, NULL);
    } else {
        if (CreateOptions & XBOX_FILE_NO_INTERMEDIATE_BUFFERING)
            flags_and_attrs |= FILE_FLAG_NO_BUFFERING;
        if (FileAttributes & XBOX_FILE_ATTRIBUTE_READONLY)
            flags_and_attrs |= FILE_ATTRIBUTE_READONLY;
        DWORD access = xbox_access_to_win32(DesiredAccess);
        WIN32_FILE_ATTRIBUTE_DATA fad;
        /* An overwrite of an existing non-empty file is deferred (see
         * s_overwrite_pending). It needs write access to settle later. */
        int defer = disposition_overwrites(CreateDisposition)
                 && (access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA))
                 && GetFileAttributesExW(win_path, GetFileExInfoStandard, &fad)
                 && !(fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                 && (fad.nFileSizeHigh || fad.nFileSizeLow);
        h = INVALID_HANDLE_VALUE;
        if (defer) {
            h = CreateFileW(win_path, access, xbox_share_to_win32(ShareAccess),
                NULL, OPEN_EXISTING, flags_and_attrs, NULL);
            if (h != INVALID_HANDLE_VALUE)
                overwrite_take(h);          /* a stale mark; see below */
            if (h != INVALID_HANDLE_VALUE && !overwrite_mark(h))
                truncate_to_zero(h);        /* no slot to defer in */
            else if (h != INVALID_HANDLE_VALUE)
                XBOX_TRACE(XBOX_LOG_FILE, "NtCreateFile: overwrite of %S deferred", win_path);
        }
        if (h == INVALID_HANDLE_VALUE) {    /* not deferred, or it vanished */
            h = CreateFileW(win_path, access,
                xbox_share_to_win32(ShareAccess), NULL,
                xbox_disposition_to_win32(CreateDisposition), flags_and_attrs, NULL);
            /* OPEN_ALWAYS / CREATE_ALWAYS say ERROR_ALREADY_EXISTS on success
             * when the file was there; CREATE_NEW always creates. */
            if (h != INVALID_HANDLE_VALUE) {
                DWORD how = xbox_disposition_to_win32(CreateDisposition);
                if (how == CREATE_NEW)
                    existed = 0;
                else if (how == OPEN_ALWAYS || how == CREATE_ALWAYS)
                    existed = GetLastError() == ERROR_ALREADY_EXISTS;
            }
            /* A HANDLE value is reused once closed, and a pending handle
             * closed by DuplicateHandle(DUPLICATE_CLOSE_SOURCE) never went
             * through xbox_NtClose, so its mark may still be in the table.
             * Clear it, or this unrelated file is truncated on first use. */
            if (h != INVALID_HANDLE_VALUE)
                overwrite_take(h);
        }
    }

    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        /* Kept for the caller's trace. An NTSTATUS says "it did not open";
         * only the Win32 error distinguishes a title probing for a file that
         * is genuinely absent from one it cannot open because this runtime
         * already holds it open with a share mode the second open forbids --
         * and those need opposite responses. */
        g_xbox_last_file_error = (uint32_t)err;
        /* A warning, not a compiled-out trace: a failed open is how a title
         * silently decides a volume or asset is missing, and in a Release
         * build that decision was invisible. */
        xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                 "NtCreateFile FAILED: %S (err=%u)", win_path, err);
        NTSTATUS st;
        switch (err) {
            case ERROR_FILE_NOT_FOUND: st = STATUS_OBJECT_NAME_NOT_FOUND; break;
            case ERROR_PATH_NOT_FOUND: st = STATUS_OBJECT_PATH_NOT_FOUND; break;
            case ERROR_ACCESS_DENIED:  st = STATUS_ACCESS_DENIED; break;
            case ERROR_ALREADY_EXISTS: st = STATUS_OBJECT_NAME_COLLISION; break;
            case ERROR_TOO_MANY_OPEN_FILES: st = STATUS_TOO_MANY_OPENED_FILES; break;
            default:                   st = STATUS_UNSUCCESSFUL; break;
        }
        if (IoStatusBlock) {
            IoStatusBlock->Status = st;
            IoStatusBlock->Information = 0;
        }
        return st;
    }

    *FileHandle = h;
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = create_information(CreateDisposition, existed);
    }
    XBOX_TRACE(XBOX_LOG_FILE, "NtCreateFile: %S -> handle=%p", win_path, h);
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtReadFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset)
{
    DWORD bytes_read = 0;
    BOOL result;
    OVERLAPPED ov;
    (void)ApcRoutine; (void)ApcContext;

    if (!IoStatusBlock)
        return STATUS_INVALID_PARAMETER;

    overwrite_settle(FileHandle);
    if (ByteOffset && ByteOffset->QuadPart >= 0) {
        memset(&ov, 0, sizeof(ov));
        ov.Offset = ByteOffset->LowPart;
        ov.OffsetHigh = ByteOffset->HighPart;
        LARGE_INTEGER zero = {0}, was;
        BOOL keep = s_keep_position && SetFilePointerEx(FileHandle, zero, &was, FILE_CURRENT);
        result = ReadFile(FileHandle, Buffer, Length, &bytes_read, &ov);
        if (keep) {                         /* the host's handle is synchronous */
            DWORD err = GetLastError();
            SetFilePointerEx(FileHandle, was, NULL, FILE_BEGIN);
            SetLastError(err);
        }
    } else {
        result = ReadFile(FileHandle, Buffer, Length, &bytes_read, NULL);
    }

    if (result || GetLastError() == ERROR_HANDLE_EOF) {
        IoStatusBlock->Information = bytes_read;
        if (bytes_read == 0 && Length > 0) {
            IoStatusBlock->Status = STATUS_END_OF_FILE;
            return STATUS_END_OF_FILE;
        }
        IoStatusBlock->Status = STATUS_SUCCESS;
        if (Event) SetEvent(Event);
        return STATUS_SUCCESS;
    }

    XBOX_TRACE(XBOX_LOG_FILE, "NtReadFile(handle=%p, len=%u) failed err=%u",
               FileHandle, Length, GetLastError());
    IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
    IoStatusBlock->Information = 0;
    return STATUS_UNSUCCESSFUL;
}

NTSTATUS __stdcall xbox_NtWriteFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset)
{
    DWORD bytes_written = 0;
    BOOL result;
    OVERLAPPED ov;
    (void)ApcRoutine; (void)ApcContext;

    if (!IoStatusBlock)
        return STATUS_INVALID_PARAMETER;

    overwrite_settle(FileHandle);
    if (ByteOffset && ByteOffset->QuadPart >= 0) {
        memset(&ov, 0, sizeof(ov));
        ov.Offset = ByteOffset->LowPart;
        ov.OffsetHigh = ByteOffset->HighPart;
        LARGE_INTEGER zero = {0}, was;
        BOOL keep = s_keep_position && SetFilePointerEx(FileHandle, zero, &was, FILE_CURRENT);
        result = WriteFile(FileHandle, Buffer, Length, &bytes_written, &ov);
        if (keep) {                         /* the host's handle is synchronous */
            DWORD err = GetLastError();
            SetFilePointerEx(FileHandle, was, NULL, FILE_BEGIN);
            SetLastError(err);
        }
    } else {
        result = WriteFile(FileHandle, Buffer, Length, &bytes_written, NULL);
    }

    if (result) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = bytes_written;
        if (Event) SetEvent(Event);
        return STATUS_SUCCESS;
    }

    XBOX_TRACE(XBOX_LOG_FILE, "NtWriteFile(handle=%p, len=%u) failed err=%u",
               FileHandle, Length, GetLastError());
    IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
    IoStatusBlock->Information = 0;
    return STATUS_UNSUCCESSFUL;
}

NTSTATUS __stdcall xbox_NtClose(HANDLE Handle)
{
    XBOX_TRACE(XBOX_LOG_FILE, "NtClose(handle=%p)", Handle);
    if (Handle && Handle != INVALID_HANDLE_VALUE) {
        overwrite_settle(Handle);
        xbox_dir_context_drop(Handle);
        CloseHandle(Handle);
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_HANDLE;
}

NTSTATUS __stdcall xbox_NtDeleteFile(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes)
{
    WCHAR win_path[MAX_PATH];
    if (!translate_obj_path(ObjectAttributes, win_path, MAX_PATH))
        return STATUS_OBJECT_PATH_NOT_FOUND;
    /* Deletes are rare, and the ones that matter remove saves: always in the
     * log (XBOX_TRACE is compiled out of release builds). */
    xbox_log(XBOX_LOG_INFO, XBOX_LOG_FILE, "delete %S", win_path);
    if (DeleteFileW(win_path))    return STATUS_SUCCESS;
    if (RemoveDirectoryW(win_path)) return STATUS_SUCCESS;
    if (GetLastError() == ERROR_DIR_NOT_EMPTY)
        return STATUS_DIRECTORY_NOT_EMPTY;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

NTSTATUS __stdcall xbox_NtQueryInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;

    /* Not for a position query: XAPI SetEndOfFile makes one before it
     * sets the end of file, and a pending overwrite must survive it. */
    if (FileInformationClass != XboxFilePositionInformation)
        overwrite_settle(FileHandle);

    switch (FileInformationClass) {
        case XboxFileBasicInformation: {
            PXBOX_FILE_BASIC_INFORMATION info = (PXBOX_FILE_BASIC_INFORMATION)FileInformation;
            BY_HANDLE_FILE_INFORMATION fi;
            if (!GetFileInformationByHandle(FileHandle, &fi))
                return STATUS_UNSUCCESSFUL;
            info->CreationTime.LowPart    = fi.ftCreationTime.dwLowDateTime;
            info->CreationTime.HighPart   = fi.ftCreationTime.dwHighDateTime;
            info->LastAccessTime.LowPart  = fi.ftLastAccessTime.dwLowDateTime;
            info->LastAccessTime.HighPart = fi.ftLastAccessTime.dwHighDateTime;
            info->LastWriteTime.LowPart   = fi.ftLastWriteTime.dwLowDateTime;
            info->LastWriteTime.HighPart  = fi.ftLastWriteTime.dwHighDateTime;
            info->ChangeTime = info->LastWriteTime;
            info->FileAttributes = fi.dwFileAttributes;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_BASIC_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFileStandardInformation: {
            PXBOX_FILE_STANDARD_INFORMATION info = (PXBOX_FILE_STANDARD_INFORMATION)FileInformation;
            BY_HANDLE_FILE_INFORMATION fi;
            if (!GetFileInformationByHandle(FileHandle, &fi))
                return STATUS_UNSUCCESSFUL;
            info->AllocationSize.QuadPart = ((LONGLONG)fi.nFileSizeHigh << 32) | fi.nFileSizeLow;
            info->AllocationSize.QuadPart = (info->AllocationSize.QuadPart + 4095) & ~4095LL;
            info->EndOfFile.QuadPart = ((LONGLONG)fi.nFileSizeHigh << 32) | fi.nFileSizeLow;
            info->NumberOfLinks = fi.nNumberOfLinks;
            info->DeletePending = FALSE;
            info->Directory = (fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? TRUE : FALSE;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_STANDARD_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFilePositionInformation: {
            PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
            LARGE_INTEGER pos, zero;
            zero.QuadPart = 0;
            if (!SetFilePointerEx(FileHandle, zero, &pos, FILE_CURRENT))
                return STATUS_UNSUCCESSFUL;
            info->CurrentByteOffset = pos;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_POSITION_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFileNetworkOpenInformation: {
            PXBOX_FILE_NETWORK_OPEN_INFORMATION info = (PXBOX_FILE_NETWORK_OPEN_INFORMATION)FileInformation;
            BY_HANDLE_FILE_INFORMATION fi;
            if (!GetFileInformationByHandle(FileHandle, &fi))
                return STATUS_UNSUCCESSFUL;
            info->CreationTime.LowPart    = fi.ftCreationTime.dwLowDateTime;
            info->CreationTime.HighPart   = fi.ftCreationTime.dwHighDateTime;
            info->LastAccessTime.LowPart  = fi.ftLastAccessTime.dwLowDateTime;
            info->LastAccessTime.HighPart = fi.ftLastAccessTime.dwHighDateTime;
            info->LastWriteTime.LowPart   = fi.ftLastWriteTime.dwLowDateTime;
            info->LastWriteTime.HighPart  = fi.ftLastWriteTime.dwHighDateTime;
            info->ChangeTime = info->LastWriteTime;
            info->EndOfFile.QuadPart = ((LONGLONG)fi.nFileSizeHigh << 32) | fi.nFileSizeLow;
            info->AllocationSize.QuadPart = (info->EndOfFile.QuadPart + 4095) & ~4095LL;
            info->FileAttributes = fi.dwFileAttributes;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_NETWORK_OPEN_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFileInternalInformation: {   /* IndexNumber (the POSIX side's disc case says why) */
            BY_HANDLE_FILE_INFORMATION bhi;
            if (Length < 8)
                return STATUS_INFO_LENGTH_MISMATCH;
            if (!GetFileInformationByHandle(FileHandle, &bhi))
                return STATUS_UNSUCCESSFUL;
            ((PLARGE_INTEGER)FileInformation)->QuadPart =
                (LONGLONG)(((ULONGLONG)bhi.nFileIndexHigh << 32) | bhi.nFileIndexLow);
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = 8;
            return STATUS_SUCCESS;
        }
        default:
            xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                "NtQueryInformationFile: unhandled class %d", FileInformationClass);
            return STATUS_NOT_IMPLEMENTED;
    }
}

NTSTATUS __stdcall xbox_NtSetInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;

    switch (FileInformationClass) {
        case XboxFilePositionInformation: {
            PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
            if (!SetFilePointerEx(FileHandle, info->CurrentByteOffset, NULL, FILE_BEGIN)) {
                xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                    "SetFilePosition failed: offset=%lld err=%u",
                    (long long)info->CurrentByteOffset.QuadPart, GetLastError());
                return STATUS_UNSUCCESSFUL;
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileEndOfFileInformation: {
            PXBOX_FILE_END_OF_FILE_INFORMATION info = (PXBOX_FILE_END_OF_FILE_INFORMATION)FileInformation;
            LARGE_INTEGER cur, zero = {0};
            if (!handle_may_write(FileHandle)) {
                XBOX_TRACE(XBOX_LOG_FILE, "SetEndOfFile on a read-only handle: access denied");
                IoStatusBlock->Status = STATUS_ACCESS_DENIED;
                return STATUS_ACCESS_DENIED;
            }
            /* A pending overwrite ends here: SetEndOfFile to the new size
             * keeps the old bytes below it (see s_overwrite_pending). */
            overwrite_take(FileHandle);
            SetFilePointerEx(FileHandle, zero, &cur, FILE_CURRENT);
            SetFilePointerEx(FileHandle, info->EndOfFile, NULL, FILE_BEGIN);
            if (!SetEndOfFile(FileHandle)) {
                DWORD err = GetLastError();
                WCHAR p[MAX_PATH];
                if (!GetFinalPathNameByHandleW(FileHandle, p, MAX_PATH, 0))
                    wcscpy_s(p, MAX_PATH, L"?");
                xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                    "SetEndOfFile failed: size=%lld err=%u access=0x%08X %S",
                    (long long)info->EndOfFile.QuadPart, err,
                    (unsigned)handle_granted_access(FileHandle), p);
                SetFilePointerEx(FileHandle, cur, NULL, FILE_BEGIN);
                return err == ERROR_ACCESS_DENIED ? STATUS_ACCESS_DENIED
                                                  : STATUS_UNSUCCESSFUL;
            }
            if (cur.QuadPart <= info->EndOfFile.QuadPart)
                SetFilePointerEx(FileHandle, cur, NULL, FILE_BEGIN);
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileAllocationInformation: {
            /* Reserve space for a file. Halo's save path calls this before
             * writing, and an unimplemented class here returned
             * STATUS_NOT_IMPLEMENTED, which the title turned into DOS error
             * 317 and reported as "couldn't open or create saved game file".
             *
             * Same payload shape as EndOfFile: one LARGE_INTEGER. Windows
             * FileAllocationInfo is the direct equivalent; if the filesystem
             * declines it, fall back to setting the size, since the caller
             * only needs the space to exist. */
            PXBOX_FILE_END_OF_FILE_INFORMATION info =
                (PXBOX_FILE_END_OF_FILE_INFORMATION)FileInformation;
            FILE_ALLOCATION_INFO fai;
            if (!handle_may_write(FileHandle)) {
                IoStatusBlock->Status = STATUS_ACCESS_DENIED;
                return STATUS_ACCESS_DENIED;
            }
            overwrite_settle(FileHandle);
            fai.AllocationSize = info->EndOfFile;
            if (!SetFileInformationByHandle(FileHandle, FileAllocationInfo,
                                            &fai, sizeof(fai))) {
                LARGE_INTEGER cur, zero = {0};
                SetFilePointerEx(FileHandle, zero, &cur, FILE_CURRENT);
                SetFilePointerEx(FileHandle, info->EndOfFile, NULL, FILE_BEGIN);
                SetEndOfFile(FileHandle);
                SetFilePointerEx(FileHandle, cur, NULL, FILE_BEGIN);
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileDispositionInformation: {
            PXBOX_FILE_DISPOSITION_INFORMATION info = (PXBOX_FILE_DISPOSITION_INFORMATION)FileInformation;
            FILE_DISPOSITION_INFO fdi;
            fdi.DeleteFile = info->DeleteFile;
            if (info->DeleteFile) {
                WCHAR p[MAX_PATH];
                if (!GetFinalPathNameByHandleW(FileHandle, p, MAX_PATH, 0))
                    wcscpy_s(p, MAX_PATH, L"(handle)");
                xbox_log(XBOX_LOG_INFO, XBOX_LOG_FILE, "delete %S", p);
            }
            if (!SetFileInformationByHandle(FileHandle, FileDispositionInfo, &fdi, sizeof(fdi))) {
                DWORD err = GetLastError();
                xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                         "SetFileDispositionInfo failed: err=%u", err);
                /* XAPI's RemoveDirectory reports this one to the title, as the
                 * POSIX backend does (ENOTEMPTY). */
                if (err == ERROR_DIR_NOT_EMPTY) {
                    IoStatusBlock->Status = STATUS_DIRECTORY_NOT_EMPTY;
                    return STATUS_DIRECTORY_NOT_EMPTY;
                }
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileBasicInformation: {
            PXBOX_FILE_BASIC_INFORMATION info = (PXBOX_FILE_BASIC_INFORMATION)FileInformation;
            FILETIME ct, at, wt;
            ct.dwLowDateTime = info->CreationTime.LowPart;
            ct.dwHighDateTime = info->CreationTime.HighPart;
            at.dwLowDateTime = info->LastAccessTime.LowPart;
            at.dwHighDateTime = info->LastAccessTime.HighPart;
            wt.dwLowDateTime = info->LastWriteTime.LowPart;
            wt.dwHighDateTime = info->LastWriteTime.HighPart;
            SetFileTime(FileHandle, &ct, &at, &wt);
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        default:
            /* stderr, not xbox_log: WARN is filtered out by default, and an
             * unimplemented info class is exactly the kind of silent gap that
             * surfaces far away. Halo's save path hits one, gets
             * STATUS_NOT_IMPLEMENTED, converts it to DOS error 317 and asserts
             * "couldn't open or create saved game file". */
            fprintf(stderr, "  [FILE] NtSetInformationFile: unhandled class %d\n",
                    (int)FileInformationClass);
            fflush(stderr);
            return STATUS_NOT_IMPLEMENTED;
    }
}

/* The cluster size of the volume a handle is on. The image is opened again: the
 * title's handle may not be readable, and its file pointer must not move. */
static ULONG volume_spc(HANDLE file)
{
    WCHAR path[MAX_PATH + 16], *base;
    char name[24] = "", digit = s_volume_digit;
    uint8_t h[FATX_HEADER_BYTES];
    DWORD n = GetFinalPathNameByHandleW(file, path, MAX_PATH, FILE_NAME_NORMALIZED), got = 0;
    HANDLE img;
    if (n == 0 || n >= MAX_PATH || !(base = wcsrchr(path, L'\\')))
        return XBOX_SECTORS_PER_CLUSTER;
    if (!WideCharToMultiByte(CP_UTF8, 0, base + 1, -1, name, sizeof name, NULL, NULL) ||
        !is_partition_image(name)) {
        if (!digit)
            return XBOX_SECTORS_PER_CLUSTER;
        swprintf_s(path + n, 16, L"\\Partition%c.img", (WCHAR)digit);
    }
    img = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      NULL, OPEN_EXISTING, 0, NULL);
    if (img == INVALID_HANDLE_VALUE)
        return XBOX_SECTORS_PER_CLUSTER;
    if (!ReadFile(img, h, sizeof h, &got, NULL))
        got = 0;
    CloseHandle(img);
    return fatx_header_spc(h, got);
}

NTSTATUS __stdcall xbox_NtQueryVolumeInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FsInformation, ULONG Length, XBOX_FS_INFORMATION_CLASS FsInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FsInformation)
        return STATUS_INVALID_PARAMETER;

    switch (FsInformationClass) {
        case XboxFileFsSizeInformation: {
            PXBOX_FILE_FS_SIZE_INFORMATION info = (PXBOX_FILE_FS_SIZE_INFORMATION)FsInformation;
            ULARGE_INTEGER free_bytes, total_bytes, total_free;
            if (GetDiskFreeSpaceExW(NULL, &free_bytes, &total_bytes, &total_free)) {
                info->BytesPerSector = XBOX_BYTES_PER_SECTOR;
                info->SectorsPerAllocationUnit = volume_spc(FileHandle);
                ULONGLONG cs = (ULONGLONG)info->BytesPerSector * info->SectorsPerAllocationUnit;
                info->TotalAllocationUnits.QuadPart = total_bytes.QuadPart / cs;
                info->AvailableAllocationUnits.QuadPart = free_bytes.QuadPart / cs;
            } else {
                info->BytesPerSector = XBOX_BYTES_PER_SECTOR;
                info->SectorsPerAllocationUnit = volume_spc(FileHandle);
                info->TotalAllocationUnits.QuadPart = 1048576;
                info->AvailableAllocationUnits.QuadPart = 524288;
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_FS_SIZE_INFORMATION);
            return STATUS_SUCCESS;
        }
        default: {
            ULONG info = 0;
            int known;
            NTSTATUS st = fs_query_common(0, FsInformation, Length, (int)FsInformationClass, &info, &known);
            if (known) {
                IoStatusBlock->Status = st;
                IoStatusBlock->Information = info;
                return st;
            }
            xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                "NtQueryVolumeInformationFile: unhandled class %d", FsInformationClass);
            return STATUS_NOT_IMPLEMENTED;
        }
    }
}

NTSTATUS __stdcall xbox_NtFlushBuffersFile(HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock)
{
    FlushFileBuffers(FileHandle);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = 0;
    }
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtQueryFullAttributesFile(
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes,
    PXBOX_FILE_NETWORK_OPEN_INFORMATION FileInformation)
{
    WCHAR win_path[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA fad;

    if (!FileInformation)
        return STATUS_INVALID_PARAMETER;
    if (!translate_obj_path(ObjectAttributes, win_path, MAX_PATH))
        return STATUS_OBJECT_PATH_NOT_FOUND;

    if (!GetFileAttributesExW(win_path, GetFileExInfoStandard, &fad)) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            return STATUS_OBJECT_NAME_NOT_FOUND;
        return STATUS_UNSUCCESSFUL;
    }

    FileInformation->CreationTime.LowPart    = fad.ftCreationTime.dwLowDateTime;
    FileInformation->CreationTime.HighPart   = fad.ftCreationTime.dwHighDateTime;
    FileInformation->LastAccessTime.LowPart  = fad.ftLastAccessTime.dwLowDateTime;
    FileInformation->LastAccessTime.HighPart = fad.ftLastAccessTime.dwHighDateTime;
    FileInformation->LastWriteTime.LowPart   = fad.ftLastWriteTime.dwLowDateTime;
    FileInformation->LastWriteTime.HighPart  = fad.ftLastWriteTime.dwHighDateTime;
    FileInformation->ChangeTime = FileInformation->LastWriteTime;
    FileInformation->EndOfFile.QuadPart = ((LONGLONG)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    FileInformation->AllocationSize.QuadPart = (FileInformation->EndOfFile.QuadPart + 4095) & ~4095LL;
    FileInformation->FileAttributes = fad.dwFileAttributes;
    return STATUS_SUCCESS;
}

#define MAX_DIR_CONTEXTS 64
typedef struct {
    HANDLE file_handle;
    HANDLE find_handle;
    BOOL   first_done;
    WIN32_FIND_DATAW find_data;
} DIR_CONTEXT;

static DIR_CONTEXT s_dir_contexts[MAX_DIR_CONTEXTS];
static CRITICAL_SECTION s_dir_cs;
static BOOL s_dir_cs_init = FALSE;

static DIR_CONTEXT* find_or_create_dir_context(HANDLE FileHandle, BOOL create)
{
    if (!s_dir_cs_init) { InitializeCriticalSection(&s_dir_cs); s_dir_cs_init = TRUE; }
    EnterCriticalSection(&s_dir_cs);
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++) {
        if (s_dir_contexts[i].file_handle == FileHandle && s_dir_contexts[i].find_handle != NULL) {
            LeaveCriticalSection(&s_dir_cs);
            return &s_dir_contexts[i];
        }
    }
    if (!create) { LeaveCriticalSection(&s_dir_cs); return NULL; }
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++) {
        if (s_dir_contexts[i].find_handle == NULL) {
            s_dir_contexts[i].file_handle = FileHandle;
            s_dir_contexts[i].first_done = FALSE;
            LeaveCriticalSection(&s_dir_cs);
            return &s_dir_contexts[i];
        }
    }
    LeaveCriticalSection(&s_dir_cs);
    return NULL;
}

/* A closed directory handle takes its enumeration with it. Host handle values
 * are reused, and a search abandoned part-way (a title that stops at the first
 * match) otherwise carried on under the next directory opened at the same
 * value: its first answer was the old search's next entry. */
void xbox_dir_context_drop(HANDLE FileHandle)
{
    if (!s_dir_cs_init)
        return;
    EnterCriticalSection(&s_dir_cs);
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++) {
        if (s_dir_contexts[i].file_handle == FileHandle) {
            if (s_dir_contexts[i].find_handle &&
                s_dir_contexts[i].find_handle != INVALID_HANDLE_VALUE)
                FindClose(s_dir_contexts[i].find_handle);
            s_dir_contexts[i].find_handle = NULL;
            s_dir_contexts[i].file_handle = NULL;
            s_dir_contexts[i].first_done = FALSE;
        }
    }
    LeaveCriticalSection(&s_dir_cs);
}

NTSTATUS __stdcall xbox_NtQueryDirectoryFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
    XBOX_FILE_INFORMATION_CLASS FileInformationClass,
    PXBOX_ANSI_STRING FileName, BOOLEAN RestartScan)
{
    DIR_CONTEXT* ctx;
    PXBOX_FILE_DIRECTORY_INFORMATION entry;
    (void)Event; (void)ApcRoutine; (void)ApcContext;

    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;
    IoStatusBlock->Information = 0;
    if (FileInformationClass != XboxFileDirectoryInformation) {
        IoStatusBlock->Status = STATUS_INVALID_INFO_CLASS;
        return STATUS_INVALID_INFO_CLASS;
    }
    if (Length < DIR_ENTRY_HEADER) {
        IoStatusBlock->Status = STATUS_INFO_LENGTH_MISMATCH;
        return STATUS_INFO_LENGTH_MISMATCH;
    }

    ctx = find_or_create_dir_context(FileHandle, TRUE);
    if (!ctx)
        return STATUS_INSUFFICIENT_RESOURCES;

    if (RestartScan || !ctx->first_done) {
        if (ctx->find_handle && ctx->find_handle != INVALID_HANDLE_VALUE) {
            FindClose(ctx->find_handle);
            ctx->find_handle = NULL;
        }
        WCHAR search_path[MAX_PATH];
        WCHAR dir_path[MAX_PATH];
        DWORD path_len = GetFinalPathNameByHandleW(FileHandle, dir_path, MAX_PATH,
                                                   FILE_NAME_NORMALIZED);
        if (path_len == 0 || path_len >= MAX_PATH) {
            IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
            return STATUS_UNSUCCESSFUL;
        }
        WCHAR* clean_path = dir_path;
        if (wcsncmp(clean_path, L"\\\\?\\", 4) == 0)
            clean_path += 4;
        if (FileName && FileName->Buffer) {
            WCHAR pattern_wide[MAX_PATH];
            MultiByteToWideChar(CP_ACP, 0, FileName->Buffer, FileName->Length,
                                pattern_wide, MAX_PATH);
            pattern_wide[FileName->Length] = L'\0';
            swprintf_s(search_path, MAX_PATH, L"%s\\%s", clean_path, pattern_wide);
        } else {
            swprintf_s(search_path, MAX_PATH, L"%s\\*", clean_path);
        }
        ctx->find_handle = FindFirstFileW(search_path, &ctx->find_data);
        if (ctx->find_handle == INVALID_HANDLE_VALUE) {
            ctx->find_handle = NULL;
            IoStatusBlock->Status = STATUS_NO_MORE_FILES;
            return STATUS_NO_MORE_FILES;
        }
        ctx->first_done = TRUE;
    } else {
        if (!FindNextFileW(ctx->find_handle, &ctx->find_data)) {
            FindClose(ctx->find_handle);
            ctx->find_handle = NULL;
            ctx->file_handle = NULL;
            IoStatusBlock->Status = STATUS_NO_MORE_FILES;
            return STATUS_NO_MORE_FILES;
        }
    }

    /* FATX enumeration never exposes the host's dot directories. */
    while (!wcscmp(ctx->find_data.cFileName, L".") ||
           !wcscmp(ctx->find_data.cFileName, L"..")) {
        if (!FindNextFileW(ctx->find_handle, &ctx->find_data)) {
            FindClose(ctx->find_handle);
            ctx->find_handle = NULL;
            ctx->file_handle = NULL;
            IoStatusBlock->Status = STATUS_NO_MORE_FILES;
            return STATUS_NO_MORE_FILES;
        }
    }

    entry = (PXBOX_FILE_DIRECTORY_INFORMATION)FileInformation;
    memset(entry, 0, Length);
    char filename_ansi[MAX_PATH];
    int name_len = WideCharToMultiByte(CP_ACP, 0, ctx->find_data.cFileName, -1,
                                       filename_ansi, MAX_PATH, NULL, NULL);
    if (name_len > 0) name_len--;

    entry->NextEntryOffset = 0;
    entry->FileIndex = 0;
    entry->CreationTime.LowPart   = ctx->find_data.ftCreationTime.dwLowDateTime;
    entry->CreationTime.HighPart  = ctx->find_data.ftCreationTime.dwHighDateTime;
    entry->LastAccessTime.LowPart = ctx->find_data.ftLastAccessTime.dwLowDateTime;
    entry->LastAccessTime.HighPart = ctx->find_data.ftLastAccessTime.dwHighDateTime;
    entry->LastWriteTime.LowPart  = ctx->find_data.ftLastWriteTime.dwLowDateTime;
    entry->LastWriteTime.HighPart = ctx->find_data.ftLastWriteTime.dwHighDateTime;
    entry->ChangeTime = entry->LastWriteTime;
    entry->EndOfFile.QuadPart = ((LONGLONG)ctx->find_data.nFileSizeHigh << 32) | ctx->find_data.nFileSizeLow;
    entry->AllocationSize.QuadPart = (entry->EndOfFile.QuadPart + 4095) & ~4095LL;
    entry->FileAttributes = ctx->find_data.dwFileAttributes;
    return dir_entry_name(entry, Length, filename_ansi, name_len > 0 ? (ULONG)name_len : 0,
                          IoStatusBlock);
}


/* Rename an open file. See the POSIX version for the cases; this one asks
 * the handle to do it (FileRenameInfo), which needs DELETE access, and falls
 * back to MoveFileExW on the path the handle names. Tested under Proton
 * only. */
NTSTATUS __stdcall xbox_RenameFileByHandle(
    HANDLE FileHandle, PXBOX_OBJECT_ATTRIBUTES NewName, BOOLEAN ReplaceIfExists)
{
    WCHAR src[MAX_PATH], dst[MAX_PATH];
    const char *name = get_xbox_path(NewName);
    DWORD n;

    if (!name || !*name)
        return STATUS_INVALID_PARAMETER;
    if (xbox_path_has_dot_dot(name))
        return STATUS_OBJECT_NAME_INVALID;
    n = GetFinalPathNameByHandleW(FileHandle, src, MAX_PATH,
                                  FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!n || n >= MAX_PATH)
        return STATUS_INVALID_HANDLE;

    if (!NewName->RootDirectory && !strchr(name, '\\') && !strchr(name, ':')) {
        WCHAR *slash = wcsrchr(src, L'\\');
        size_t dir = slash ? (size_t)(slash - src) + 1 : 0;
        memcpy(dst, src, dir * sizeof(WCHAR));
        if (!MultiByteToWideChar(CP_ACP, 0, name, -1, dst + dir,
                                 (int)(MAX_PATH - dir)))
            return STATUS_OBJECT_NAME_INVALID;
    } else if (!translate_obj_path(NewName, dst, MAX_PATH)) {
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }

    {
        size_t len = wcslen(dst);
        size_t bytes = sizeof(FILE_RENAME_INFO) + len * sizeof(WCHAR);
        FILE_RENAME_INFO *fri = (FILE_RENAME_INFO *)calloc(1, bytes);
        BOOL ok = FALSE;
        if (fri) {
            fri->ReplaceIfExists = ReplaceIfExists ? TRUE : FALSE;
            fri->RootDirectory = NULL;
            fri->FileNameLength = (DWORD)(len * sizeof(WCHAR));
            memcpy(fri->FileName, dst, (len + 1) * sizeof(WCHAR));
            ok = SetFileInformationByHandle(FileHandle, FileRenameInfo, fri,
                                            (DWORD)bytes);
            free(fri);
        }
        if (!ok)
            ok = MoveFileExW(src, dst,
                             ReplaceIfExists ? MOVEFILE_REPLACE_EXISTING : 0);
        if (!ok) {
            DWORD e = GetLastError();
            return e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS
                 ? STATUS_OBJECT_NAME_COLLISION
                 : e == ERROR_ACCESS_DENIED ? STATUS_ACCESS_DENIED
                 : STATUS_UNSUCCESSFUL;
        }
    }
    fprintf(stderr, "  [FILE] rename %S -> %S\n", src, dst);
    fflush(stderr);
    return STATUS_SUCCESS;
}

/* ======================================================================== */
#else /* !_WIN32 */
/* ====================  POSIX backend  =================================== */
/* ======================================================================== */

/* Convert Xbox access mask + disposition to POSIX open() flags. */
static int posix_open_flags(ACCESS_MASK access, ULONG disposition)
{
    int wantWrite = (access & (XBOX_GENERIC_WRITE | XBOX_GENERIC_ALL |
                               XBOX_FILE_WRITE_DATA | XBOX_FILE_APPEND_DATA)) != 0;
    int rw = wantWrite ? O_RDWR : O_RDONLY;
    int extra;

    switch (disposition) {
        case XBOX_FILE_SUPERSEDE:    extra = O_CREAT | O_TRUNC; break;
        case XBOX_FILE_OPEN:         extra = 0;                 break;
        case XBOX_FILE_CREATE:       extra = O_CREAT | O_EXCL;  break;
        case XBOX_FILE_OPEN_IF:      extra = O_CREAT;           break;
        case XBOX_FILE_OVERWRITE:    extra = O_TRUNC;           break;
        case XBOX_FILE_OVERWRITE_IF: extra = O_CREAT | O_TRUNC; break;
        default:                     extra = 0;                 break;
    }
    /* O_TRUNC / O_CREAT imply write intent */
    if ((extra & (O_TRUNC | O_CREAT)) && rw == O_RDONLY)
        rw = O_RDWR;
    if (access & XBOX_FILE_APPEND_DATA)
        extra |= O_APPEND;
    return rw | extra;
}

/* FATX overwrite semantics.
 *
 * An overwrite open (FILE_SUPERSEDE, FILE_OVERWRITE, FILE_OVERWRITE_IF) of an
 * existing file sets its size to 0 on FATX, but FATX keeps no valid-data
 * length: growing the file again with SetEndOfFile, without writing, brings
 * back the bytes already on disk. A title can rely on this when it builds a
 * utility-drive texture cache:
 *
 *   CreateFile(x.tmp, CREATE_ALWAYS, NO_BUFFERING|OVERLAPPED)
 *   SetEndOfFile(size rounded up to 512); WriteFile(all of it); CloseHandle
 *   CreateFile(x.tmp, CREATE_ALWAYS)      <- the second overwrite
 *   SetEndOfFile(true size); CloseHandle; rename x.tmp -> x.dat
 *
 * The second open only trims the sector padding. With O_TRUNC the host
 * filesystem zero-fills on the regrow, so every cache file came out as zeros
 * of the right length, and the game later loaded zero textures from them.
 *
 * So an overwrite of an existing non-empty file is opened without O_TRUNC
 * and marked pending. If the first thing done with the handle is setting
 * the end of file, that is a plain ftruncate to the new size, which keeps
 * the old bytes below it as FATX does. Anything else (read, write, size
 * query, allocation, close) first truncates to 0, which is the normal
 * overwrite. The table is indexed by host fd. */
#define FATX_PENDING_MAX 4096
static volatile unsigned char s_overwrite_pending[FATX_PENDING_MAX];

static int disposition_overwrites(ULONG disposition)
{
    return disposition == XBOX_FILE_SUPERSEDE
        || disposition == XBOX_FILE_OVERWRITE
        || disposition == XBOX_FILE_OVERWRITE_IF;
}

/* Finish a pending overwrite: truncate to 0. */
static void overwrite_settle(int fd)
{
    if (fd >= 0 && fd < FATX_PENDING_MAX && s_overwrite_pending[fd]) {
        s_overwrite_pending[fd] = 0;
        if (ftruncate(fd, 0) != 0) { /* nothing more to do */ }
    }
}

/* Take the pending mark without truncating (end-of-file set). Returns 1 if
 * the handle was pending. */
static int overwrite_take(int fd)
{
    if (fd >= 0 && fd < FATX_PENDING_MAX && s_overwrite_pending[fd]) {
        s_overwrite_pending[fd] = 0;
        return 1;
    }
    return 0;
}

/* Reads and writes at an explicit ByteOffset.
 *
 * They were lseek() then read()/write(): two calls on a file position that
 * every user of the handle shares (a duplicated handle is the same object,
 * so the same fd). Two guest threads streaming from one pack file with
 * explicit offsets -- a loader and a music stream -- interleaved as
 * lseek(A), lseek(B), read -> the bytes at B, reported as a successful read
 * at A. Kernel calls drop the guest CPU lock, so that lock does not order
 * them. pread()/pwrite() take the offset in the call. A regular file is read
 * until Length or end of file, so a short read does not look like the end.
 * Afterwards the position is left after the bytes moved, as NT does for a
 * synchronous handle and as the lseek() version did; reads without an offset
 * still use it. An asynchronous handle's stays (xbox_FileIoKeepPosition). (The Win32 backend passes an OVERLAPPED offset, which is
 * already positioned I/O.) */
static ssize_t positioned_read(int fd, void *buf, size_t len, off_t off)
{
    size_t done = 0;

    while (done < len) {
        ssize_t n = pread(fd, (char *)buf + done, len - done, off + (off_t)done);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (done == 0)
                return -1;
            break;
        }
        if (n == 0)
            break;
        done += (size_t)n;
    }
    if (!s_keep_position)
        lseek(fd, off + (off_t)done, SEEK_SET);
    return (ssize_t)done;
}

static ssize_t positioned_write(int fd, const void *buf, size_t len, off_t off)
{
    size_t done = 0;

    while (done < len) {
        ssize_t n = pwrite(fd, (const char *)buf + done, len - done, off + (off_t)done);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (done == 0)
                return -1;
            break;
        }
        if (n == 0)
            break;
        done += (size_t)n;
    }
    if (!s_keep_position)
        lseek(fd, off + (off_t)done, SEEK_SET);
    return (ssize_t)done;
}

static void unix_to_filetime(time_t sec, long nsec, LARGE_INTEGER* out)
{
    /* 100-ns ticks since 1601-01-01 */
    ULONGLONG t = 116444736000000000ULL
                + (ULONGLONG)sec * 10000000ULL
                + (ULONGLONG)nsec / 100ULL;
    out->LowPart  = (DWORD)(t & 0xFFFFFFFFULL);
    out->HighPart = (LONG)(t >> 32);
}

static ULONG mode_to_xbox_attrs(mode_t m)
{
    ULONG a = 0;
    if (S_ISDIR(m))      a |= XBOX_FILE_ATTRIBUTE_DIRECTORY;
    if (!(m & S_IWUSR))  a |= XBOX_FILE_ATTRIBUTE_READONLY;
    if (a == 0)          a = XBOX_FILE_ATTRIBUTE_NORMAL;
    return a;
}

/* See the Win32 version: the same test, the same answer. */
int xbox_host_parent_exists(const xbox_host_char *host_path)
{
    char dir[MAX_PATH];
    const char *cut;
    struct stat st;

    if (!host_path)
        return 0;
    cut = strrchr(host_path, '/');
    if (!cut || cut == host_path || (size_t)(cut - host_path) >= sizeof dir)
        return 0;
    memcpy(dir, host_path, (size_t)(cut - host_path));
    dir[cut - host_path] = '\0';
    if (xbox_disc_rel(dir))                          /* inside the disc image */
        return xbox_disc_node_is_dir(xbox_disc_find(xbox_disc_rel(dir), NULL));
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

static NTSTATUS errno_to_status(int e)
{
    switch (e) {
        case ENOENT:  return STATUS_OBJECT_NAME_NOT_FOUND;
        case ENOTDIR: return STATUS_OBJECT_PATH_NOT_FOUND;
        case EACCES:
        case EPERM:
        case EISDIR:  return STATUS_ACCESS_DENIED;   /* the Win32 backend's ERROR_ACCESS_DENIED */
        case EEXIST:  return STATUS_OBJECT_NAME_COLLISION;
        case ENOMEM:  return STATUS_NO_MEMORY;
        case EMFILE:
        case ENFILE:  return STATUS_TOO_MANY_OPENED_FILES;
        default:      return STATUS_UNSUCCESSFUL;
    }
}

/* Remove a file or an empty directory: unlink for a file, rmdir for a
 * directory, which unlink refuses. A directory that still has entries is
 * STATUS_DIRECTORY_NOT_EMPTY, as on the console; the rest through
 * errno_to_status. An open file or directory goes on its last close on
 * Linux, which matches NT's delete-on-close closely enough. */
static NTSTATUS delete_host_path(const char *p, int is_dir)
{
    int e;
    if ((is_dir ? rmdir(p) : unlink(p)) == 0)
        return STATUS_SUCCESS;
    e = errno;
    if (e == ENOTEMPTY || e == EEXIST)
        return STATUS_DIRECTORY_NOT_EMPTY;
    return errno_to_status(e);
}

/* Translate an Xbox OBJECT_ATTRIBUTES path to a host path.
 *
 * A name relative to a RootDirectory handle is joined to that handle's host
 * path, as the Win32 backend does (translate_obj_path). XAPI opens a save
 * game's files that way: XCreateSaveGame / XDeleteSaveGame open the save
 * directory and then "Data.ssx" relative to it. Through the path table alone
 * the bare name matched no rule and the open failed with
 * STATUS_OBJECT_PATH_NOT_FOUND -- SSX 3 reported "Unable to save" when it
 * overwrote an existing save. */
static int posix_obj_path(PXBOX_OBJECT_ATTRIBUTES oa, char* host_path, size_t n)
{
    const char* xbox_path = get_xbox_path(oa);

    if (!xbox_path)
        return 0;
    if (oa->RootDirectory && xbox_path[0] != '\\'
            && !(xbox_path[0] && xbox_path[1] == ':')) {
        const char* base = w32_handle_path(oa->RootDirectory);
        size_t dir;
        char* p;

        /* No "..", no host-absolute name: either would leave the
         * directory the handle names (KRN-7). */
        if (!base || xbox_path[0] == '/' || xbox_path_has_dot_dot(xbox_path))
            return 0;
        dir = strlen(base);
        while (dir > 1 && base[dir - 1] == '/')
            dir--;
        if (dir + 1 + strlen(xbox_path) >= n)
            return 0;
        memcpy(host_path, base, dir);
        host_path[dir] = '/';
        strcpy(host_path + dir + 1, xbox_path);
        for (p = host_path + dir + 1; *p; p++)
            if (*p == '\\') *p = '/';
        /* Case-insensitive like a full path: "DATA.SSX" relative to the
         * save directory opens Data.ssx. The disc image ignores case
         * already. */
        if (!xbox_disc_rel(host_path))
            xbox_path_fold_case(host_path, dir);
        return 1;
    }
    return xbox_translate_path(xbox_path, host_path, (DWORD)n) ? 1 : 0;
}

/* ── D: read from a disc image (XBA-126, kernel_disc.h) ──────────────────
 *
 * When the game directory is a disc image, the paths under it are served
 * from the image: a handle is a file handle with no host fd (fd -1) whose
 * extension is a disc_file. Each call below answers what it answers for the
 * extracted folder -- the same statuses, Win32 codes, attributes (NORMAL or
 * DIRECTORY) and enumeration rules -- except that nothing can be written:
 * the DVD is read-only, and a write open, a create, a delete or a rename
 * there is STATUS_ACCESS_DENIED. Times are the volume's. */
typedef struct {
    const xbox_disc_node *node;
    volatile int64_t pos;           /* the file position (reads without an offset) */
    uint32_t next;                  /* directory search: the next child */
    int scanning;
    char pattern[64];
} disc_file;

static disc_file *disc_of(HANDLE h)
{
    return (disc_file *)w32_handle_ext(h);
}

static void disc_time(LARGE_INTEGER *t)
{
    t->QuadPart = (LONGLONG)xbox_disc_time();
}

static ULONG disc_attrs(const xbox_disc_node *n)
{
    return xbox_disc_node_is_dir(n) ? XBOX_FILE_ATTRIBUTE_DIRECTORY : XBOX_FILE_ATTRIBUTE_NORMAL;
}

static void disc_denied_note(const char *host_path, const char *what)
{
    fprintf(stderr, "  [FILE] %s: %s on the disc image denied (read-only)\n", host_path ? host_path : "?", what);
    fflush(stderr);
}

static NTSTATUS disc_create(PHANDLE FileHandle, ACCESS_MASK access, const char *host_path, const char *rel,
                            PXBOX_IO_STATUS_BLOCK IoStatusBlock, ULONG disposition, ULONG options)
{
    int why = 0;
    const xbox_disc_node *n = xbox_disc_find(rel, &why);
    int write = (access & (XBOX_GENERIC_WRITE | XBOX_GENERIC_ALL | XBOX_FILE_WRITE_DATA |
                           XBOX_FILE_APPEND_DATA)) != 0
             || disposition == XBOX_FILE_SUPERSEDE || disposition == XBOX_FILE_CREATE
             || disposition == XBOX_FILE_OVERWRITE || disposition == XBOX_FILE_OVERWRITE_IF;
    NTSTATUS st = STATUS_SUCCESS;
    uint32_t err = 0;

    if (!n && why == 2 && disposition != XBOX_FILE_OPEN && disposition != XBOX_FILE_OVERWRITE) {
        st = STATUS_ACCESS_DENIED; err = 5u;                         /* a create */
        disc_denied_note(host_path, "create");
    } else if (!n) {
        st = why == 2 ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_OBJECT_PATH_NOT_FOUND;
        err = why == 2 ? 2u : 3u;
    } else if (xbox_disc_node_is_dir(n) && (options & XBOX_FILE_NON_DIRECTORY_FILE)) {
        st = STATUS_ACCESS_DENIED; err = 5u;                         /* the folder's EISDIR */
    } else if (!xbox_disc_node_is_dir(n) && (options & XBOX_FILE_DIRECTORY_FILE)) {
        st = STATUS_OBJECT_PATH_NOT_FOUND; err = 3u;                 /* the folder's ENOTDIR */
    } else if (write) {
        st = STATUS_ACCESS_DENIED; err = 5u;
        disc_denied_note(host_path, "write access");
    }
    if (st != STATUS_SUCCESS) {
        g_xbox_last_file_error = err;
        if (IoStatusBlock) {
            IoStatusBlock->Status = st;
            IoStatusBlock->Information = 0;
        }
        return st;
    }
    disc_file *f = (disc_file *)calloc(1, sizeof *f);
    if (!f)
        return STATUS_NO_MEMORY;
    f->node = n;
    *FileHandle = w32_open_handle_ext(-1, host_path, f, free);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = 1;                              /* FILE_OPENED */
    }
    XBOX_TRACE(XBOX_LOG_FILE, "NtCreateFile: %s (disc image) -> handle=%p", host_path, *FileHandle);
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
    ULONG CreateDisposition, ULONG CreateOptions)
{
    char host_path[MAX_PATH];
    (void)AllocationSize; (void)FileAttributes; (void)ShareAccess;

    if (!FileHandle || !ObjectAttributes)
        return STATUS_INVALID_PARAMETER;

    if (!posix_obj_path(ObjectAttributes, host_path, MAX_PATH)) {
        xbox_log(XBOX_LOG_ERROR, XBOX_LOG_FILE, "NtCreateFile: path translation failed");
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }
    {
        const char *rel = xbox_disc_rel(host_path);
        if (rel)
            return disc_create(FileHandle, DesiredAccess, host_path, rel, IoStatusBlock,
                               CreateDisposition, CreateOptions);
    }

    int fd, existed = 1, device_dir = 0;
    /* A partition device opened as a directory: the volume, for a free-space
     * query, rather than the image's bytes. As in the Win32 backend, the
     * directory holding the image answers that. */
    if (CreateOptions & XBOX_FILE_DIRECTORY_FILE) {
        struct stat st;
        if (stat(host_path, &st) == 0 && S_ISREG(st.st_mode)) {
            char *slash = strrchr(host_path, '/');
            if (slash && slash != host_path) {
                note_volume_open(slash + 1);
                *slash = '\0';
                device_dir = 1;
                xbox_log(XBOX_LOG_INFO, XBOX_LOG_FILE,
                         "NtCreateFile: directory open of a device image, "
                         "using its containing directory instead");
            }
        }
    }
    if (CreateOptions & XBOX_FILE_DIRECTORY_FILE) {
        /* EEXIST is an open for FILE_OPEN_IF, and for FILE_CREATE the
         * console's STATUS_OBJECT_NAME_COLLISION: CreateDirectory or
         * XCreateSaveGame(CREATE_NEW) on an existing one fails. */
        int collide = 0;
        if (CreateDisposition == XBOX_FILE_CREATE || CreateDisposition == XBOX_FILE_OPEN_IF) {
            if (mkdir(host_path, 0755) == 0)
                existed = 0;
            else if (errno == EEXIST && CreateDisposition == XBOX_FILE_CREATE && !device_dir)
                collide = 1;
        }
        if (collide) {
            fd = -1;
            errno = EEXIST;
        } else {
            fd = open(host_path, O_RDONLY | O_DIRECTORY);
        }
    } else {
        int flags = posix_open_flags(DesiredAccess, CreateDisposition);
        struct stat st;
        int defer = disposition_overwrites(CreateDisposition)
                 && stat(host_path, &st) == 0 && S_ISREG(st.st_mode)
                 && st.st_size > 0;
        if (defer)
            flags &= ~O_TRUNC;
        /* Did the open create the file? O_EXCL first tells, without a
         * stat that another open could race. */
        if (flags & O_EXCL) {
            fd = open(host_path, flags, 0644);
            existed = 0;
        } else if ((flags & O_CREAT) && !defer) {
            fd = open(host_path, flags | O_EXCL, 0644);
            existed = 0;
            if (fd < 0 && errno == EEXIST) {
                fd = open(host_path, flags, 0644);
                existed = 1;
            }
        } else {
            fd = open(host_path, flags, 0644);
        }
        /* open(2) hands back a directory fd for a read-only open; the console
         * refuses a directory under FILE_NON_DIRECTORY_FILE, and so does the
         * Win32 backend (CreateFileW without backup semantics). */
        if (fd >= 0 && (CreateOptions & XBOX_FILE_NON_DIRECTORY_FILE) &&
            fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
            close(fd);
            fd = -1;
            errno = EISDIR;
        }
        if (fd >= 0 && fd < FATX_PENDING_MAX)
            s_overwrite_pending[fd] = (unsigned char)defer;
        else if (fd >= 0 && defer && ftruncate(fd, 0) != 0) {
            /* no slot to defer in: truncate now */
        }
    }

    if (fd < 0) {
        int e = errno;
        NTSTATUS st = errno_to_status(e);
        /* ENOENT covers a missing file and a missing directory alike. The
         * console and the Win32 backend (ERROR_PATH_NOT_FOUND) tell them
         * apart, and a title may branch on which, so POSIX does too. */
        int no_dir = e == ENOTDIR || (e == ENOENT && !xbox_host_parent_exists(host_path));
        if (no_dir)
            st = STATUS_OBJECT_PATH_NOT_FOUND;
        /* The Win32 code, as the Win32 backend keeps it, for the bridge's
         * FAILED line: it read win32 err=0 on every POSIX failure. */
        g_xbox_last_file_error = no_dir ? 3u
                               : e == ENOENT ? 2u
                               : (e == EACCES || e == EPERM || e == EISDIR) ? 5u
                               : e == EEXIST ? 80u
                               : (e == EMFILE || e == ENFILE) ? 4u : 0u;
        /* Not the title's fault, and easy to mistake for a missing file:
         * on stderr, where a tester's log has it. */
        if (e == EMFILE || e == ENFILE) {
            static volatile LONG warned;
            if (InterlockedExchange(&warned, 1) == 0) {
                fprintf(stderr, "  [FILE] out of host file descriptors (%s): "
                        "raise the open-file limit\n", host_path);
                fflush(stderr);
            }
        }
        XBOX_TRACE(XBOX_LOG_FILE, "NtCreateFile FAILED: %s (errno=%d)", host_path, e);
        if (IoStatusBlock) {
            IoStatusBlock->Status = st;
            IoStatusBlock->Information = 0;
        }
        return st;
    }

    *FileHandle = w32_open_handle(fd, host_path);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = create_information(CreateDisposition, existed);
    }
    XBOX_TRACE(XBOX_LOG_FILE, "NtCreateFile: %s -> handle=%p", host_path, *FileHandle);
    return STATUS_SUCCESS;
}

/* recomp_smc.c's (XBA-118), which opens a protected code page before the host writes into it. This weak
 * definition stands in where that file is not linked (some test projects): nothing is protected there. A weak
 * definition, not a weak reference: Mach-O refuses to link an undefined weak reference, which broke these test
 * projects on macOS. A strong definition (recomp_smc.c, or a test's own) replaces it. */
__attribute__((weak)) void xbox_SmcHostWrite(const void *p, size_t len) { (void)p; (void)len; }

NTSTATUS __stdcall xbox_NtReadFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset)
{
    (void)ApcRoutine; (void)ApcContext;
    if (!IoStatusBlock)
        return STATUS_INVALID_PARAMETER;

    {
        /* A file of the disc image, or the DVD device itself (raw bytes of
         * the game partition), when an image is mounted. */
        disc_file *df = disc_of(FileHandle);
        int device = (uintptr_t)FileHandle == XBOX_DISC_DEVICE_HANDLE && xbox_disc_mounted();
        if (df || device) {
            uint64_t off = ByteOffset && ByteOffset->QuadPart >= 0 ? (uint64_t)ByteOffset->QuadPart
                         : df ? (uint64_t)df->pos : 0;
            long n;
            /* The image is read by the runtime straight into the guest's
             * buffer: a write-protected lifted code page (XBA-118) is opened
             * first, as for read() below, else the copy faults inside the
             * runtime (and that fault is never the guest's, XBA-132). */
            if (Length)
                xbox_SmcHostWrite(Buffer, Length);
            n = df && xbox_disc_node_is_dir(df->node) ? -1
                   : df ? xbox_disc_read(df->node, Buffer, Length, off)
                   : xbox_disc_raw_read(Buffer, Length, off);
            if (n < 0) {
                fprintf(stderr, "  [FILE] NtReadFile(handle=%p) on the disc image at %llu failed (%ld)\n",
                        FileHandle, (unsigned long long)off, n);
                fflush(stderr);
                IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
                IoStatusBlock->Information = 0;
                return STATUS_UNSUCCESSFUL;
            }
            if (df && !(s_keep_position && ByteOffset && ByteOffset->QuadPart >= 0))
                df->pos = (int64_t)(off + (uint64_t)n);
            IoStatusBlock->Information = (ULONG_PTR)n;
            if (n == 0 && Length > 0) {
                IoStatusBlock->Status = STATUS_END_OF_FILE;
                return STATUS_END_OF_FILE;
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            if (Event) SetEvent(Event);
            return STATUS_SUCCESS;
        }
    }

    int fd = w32_handle_fd(FileHandle);
    if (fd < 0) {
        IoStatusBlock->Status = STATUS_INVALID_HANDLE;
        return STATUS_INVALID_HANDLE;
    }

    overwrite_settle(fd);

    /* read() into a write-protected code page would fail with EFAULT, not
     * fault: open it first, which names it (XBA-118, recomp_smc.h). Weak:
     * a test that links this file alone has no recomp_smc.c. */
    xbox_SmcHostWrite(Buffer, Length);
    ssize_t n;
    if (ByteOffset && ByteOffset->QuadPart >= 0)
        n = positioned_read(fd, Buffer, Length, (off_t)ByteOffset->QuadPart);
    else
        n = read(fd, Buffer, Length);
    if (n < 0) {
        XBOX_TRACE(XBOX_LOG_FILE, "NtReadFile(handle=%p) errno=%d", FileHandle, errno);
        IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
        IoStatusBlock->Information = 0;
        return STATUS_UNSUCCESSFUL;
    }

    IoStatusBlock->Information = (ULONG_PTR)n;
    if (n == 0 && Length > 0) {
        IoStatusBlock->Status = STATUS_END_OF_FILE;
        return STATUS_END_OF_FILE;
    }
    IoStatusBlock->Status = STATUS_SUCCESS;
    if (Event) SetEvent(Event);
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtWriteFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset)
{
    (void)ApcRoutine; (void)ApcContext;
    if (!IoStatusBlock)
        return STATUS_INVALID_PARAMETER;

    if (disc_of(FileHandle)) {                       /* opened read-only: cannot happen from a title */
        IoStatusBlock->Status = STATUS_ACCESS_DENIED;
        IoStatusBlock->Information = 0;
        return STATUS_ACCESS_DENIED;
    }

    int fd = w32_handle_fd(FileHandle);
    if (fd < 0) {
        IoStatusBlock->Status = STATUS_INVALID_HANDLE;
        return STATUS_INVALID_HANDLE;
    }

    overwrite_settle(fd);

    ssize_t n;
    if (ByteOffset && ByteOffset->QuadPart >= 0)
        n = positioned_write(fd, Buffer, Length, (off_t)ByteOffset->QuadPart);
    else
        n = write(fd, Buffer, Length);
    if (n < 0) {
        XBOX_TRACE(XBOX_LOG_FILE, "NtWriteFile(handle=%p) errno=%d", FileHandle, errno);
        IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
        IoStatusBlock->Information = 0;
        return STATUS_UNSUCCESSFUL;
    }

    if (n > 0)                          /* the "preparing data" indicator (prep_progress.h) */
        xbox_UtilityWriteNote(w32_handle_path(FileHandle), (size_t)n);
    IoStatusBlock->Status = STATUS_SUCCESS;
    IoStatusBlock->Information = (ULONG_PTR)n;
    if (Event) SetEvent(Event);
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtClose(HANDLE Handle)
{
    XBOX_TRACE(XBOX_LOG_FILE, "NtClose(handle=%p)", Handle);
    if (Handle && Handle != INVALID_HANDLE_VALUE) {
        overwrite_settle(w32_handle_fd(Handle));
        /* Before CloseHandle: once the object is freed its address can come
         * back as the next handle, which must not inherit this search. */
        xbox_dir_context_drop(Handle);
        CloseHandle(Handle);
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_HANDLE;
}

NTSTATUS __stdcall xbox_NtDeleteFile(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes)
{
    char host_path[MAX_PATH];
    if (!posix_obj_path(ObjectAttributes, host_path, MAX_PATH))
        return STATUS_OBJECT_PATH_NOT_FOUND;
    if (xbox_disc_rel(host_path)) {
        disc_denied_note(host_path, "delete");
        return STATUS_ACCESS_DENIED;
    }
    xbox_log(XBOX_LOG_INFO, XBOX_LOG_FILE, "delete %s", host_path);
    {
        struct stat st;
        if (lstat(host_path, &st) != 0) {
            int e = errno;
            if (e == ENOTDIR || (e == ENOENT && !xbox_host_parent_exists(host_path)))
                return STATUS_OBJECT_PATH_NOT_FOUND;
            return errno_to_status(e);
        }
        return delete_host_path(host_path, S_ISDIR(st.st_mode));
    }
}

NTSTATUS __stdcall xbox_NtQueryInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;

    {
        disc_file *df = disc_of(FileHandle);
        if (df) {
            const xbox_disc_node *n = df->node;
            LONGLONG size = (LONGLONG)xbox_disc_node_size(n);
            switch (FileInformationClass) {
                case XboxFileBasicInformation: {
                    PXBOX_FILE_BASIC_INFORMATION info = (PXBOX_FILE_BASIC_INFORMATION)FileInformation;
                    disc_time(&info->CreationTime);
                    disc_time(&info->LastAccessTime);
                    disc_time(&info->LastWriteTime);
                    info->ChangeTime = info->LastWriteTime;
                    info->FileAttributes = disc_attrs(n);
                    IoStatusBlock->Status = STATUS_SUCCESS;
                    IoStatusBlock->Information = sizeof(XBOX_FILE_BASIC_INFORMATION);
                    return STATUS_SUCCESS;
                }
                case XboxFileStandardInformation: {
                    PXBOX_FILE_STANDARD_INFORMATION info = (PXBOX_FILE_STANDARD_INFORMATION)FileInformation;
                    info->EndOfFile.QuadPart = size;
                    info->AllocationSize.QuadPart = (size + 4095) & ~4095LL;
                    info->NumberOfLinks = 1;
                    info->DeletePending = FALSE;
                    info->Directory = xbox_disc_node_is_dir(n) ? TRUE : FALSE;
                    IoStatusBlock->Status = STATUS_SUCCESS;
                    IoStatusBlock->Information = sizeof(XBOX_FILE_STANDARD_INFORMATION);
                    return STATUS_SUCCESS;
                }
                case XboxFilePositionInformation: {
                    PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
                    info->CurrentByteOffset.QuadPart = df->pos;
                    IoStatusBlock->Status = STATUS_SUCCESS;
                    IoStatusBlock->Information = sizeof(XBOX_FILE_POSITION_INFORMATION);
                    return STATUS_SUCCESS;
                }
                case XboxFileNetworkOpenInformation: {
                    PXBOX_FILE_NETWORK_OPEN_INFORMATION info = (PXBOX_FILE_NETWORK_OPEN_INFORMATION)FileInformation;
                    disc_time(&info->CreationTime);
                    disc_time(&info->LastAccessTime);
                    disc_time(&info->LastWriteTime);
                    info->ChangeTime = info->LastWriteTime;
                    info->EndOfFile.QuadPart = size;
                    info->AllocationSize.QuadPart = (size + 4095) & ~4095LL;
                    info->FileAttributes = disc_attrs(n);
                    IoStatusBlock->Status = STATUS_SUCCESS;
                    IoStatusBlock->Information = sizeof(XBOX_FILE_NETWORK_OPEN_INFORMATION);
                    return STATUS_SUCCESS;
                }
                case XboxFileInternalInformation: {
                    /* FILE_INTERNAL_INFORMATION: IndexNumber, a number unique
                     * to the file on its volume. XFONT asks it right after it
                     * opens a bitmap font (with FileFsVolumeInformation); a
                     * failure there and the font is never read. The node is
                     * unique and lives as long as the disc is mounted. */
                    if (Length < 8)
                        return STATUS_INFO_LENGTH_MISMATCH;
                    ((PLARGE_INTEGER)FileInformation)->QuadPart = (LONGLONG)(uintptr_t)n;
                    IoStatusBlock->Status = STATUS_SUCCESS;
                    IoStatusBlock->Information = 8;
                    return STATUS_SUCCESS;
                }
                default:
                    xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                        "NtQueryInformationFile: unhandled class %d", FileInformationClass);
                    return STATUS_NOT_IMPLEMENTED;
            }
        }
    }

    int fd = w32_handle_fd(FileHandle);
    if (fd < 0)
        return STATUS_INVALID_HANDLE;

    struct stat st;
    if (FileInformationClass != XboxFilePositionInformation) {
        /* Not for a position query: XAPI SetEndOfFile makes one before it
         * sets the end of file, and a pending overwrite must survive it. */
        overwrite_settle(fd);
        if (fstat(fd, &st) != 0)
            return STATUS_UNSUCCESSFUL;
    }

    switch (FileInformationClass) {
        case XboxFileBasicInformation: {
            PXBOX_FILE_BASIC_INFORMATION info = (PXBOX_FILE_BASIC_INFORMATION)FileInformation;
            unix_to_filetime(st.st_ctime, 0, &info->CreationTime);
            unix_to_filetime(st.st_atime, 0, &info->LastAccessTime);
            unix_to_filetime(st.st_mtime, 0, &info->LastWriteTime);
            info->ChangeTime = info->LastWriteTime;
            info->FileAttributes = mode_to_xbox_attrs(st.st_mode);
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_BASIC_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFileStandardInformation: {
            PXBOX_FILE_STANDARD_INFORMATION info = (PXBOX_FILE_STANDARD_INFORMATION)FileInformation;
            info->EndOfFile.QuadPart = st.st_size;
            info->AllocationSize.QuadPart = (st.st_size + 4095) & ~4095LL;
            info->NumberOfLinks = (ULONG)st.st_nlink;
            info->DeletePending = FALSE;
            info->Directory = S_ISDIR(st.st_mode) ? TRUE : FALSE;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_STANDARD_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFilePositionInformation: {
            PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
            off_t pos = lseek(fd, 0, SEEK_CUR);
            if (pos < 0) return STATUS_UNSUCCESSFUL;
            info->CurrentByteOffset.QuadPart = pos;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_POSITION_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFileNetworkOpenInformation: {
            PXBOX_FILE_NETWORK_OPEN_INFORMATION info = (PXBOX_FILE_NETWORK_OPEN_INFORMATION)FileInformation;
            unix_to_filetime(st.st_ctime, 0, &info->CreationTime);
            unix_to_filetime(st.st_atime, 0, &info->LastAccessTime);
            unix_to_filetime(st.st_mtime, 0, &info->LastWriteTime);
            info->ChangeTime = info->LastWriteTime;
            info->EndOfFile.QuadPart = st.st_size;
            info->AllocationSize.QuadPart = (st.st_size + 4095) & ~4095LL;
            info->FileAttributes = mode_to_xbox_attrs(st.st_mode);
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_NETWORK_OPEN_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFileInternalInformation:   /* IndexNumber: the inode (see the disc case) */
            if (Length < 8)
                return STATUS_INFO_LENGTH_MISMATCH;
            ((PLARGE_INTEGER)FileInformation)->QuadPart = (LONGLONG)st.st_ino;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = 8;
            return STATUS_SUCCESS;
        default:
            xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                "NtQueryInformationFile: unhandled class %d", FileInformationClass);
            return STATUS_NOT_IMPLEMENTED;
    }
}

NTSTATUS __stdcall xbox_NtSetInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;

    {
        disc_file *df = disc_of(FileHandle);
        if (df) {
            switch (FileInformationClass) {
                case XboxFilePositionInformation: {
                    PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
                    if (info->CurrentByteOffset.QuadPart < 0)
                        return STATUS_UNSUCCESSFUL;      /* lseek's EINVAL in the folder backend */
                    df->pos = info->CurrentByteOffset.QuadPart;
                    IoStatusBlock->Status = STATUS_SUCCESS;
                    return STATUS_SUCCESS;
                }
                case XboxFileBasicInformation:
                    IoStatusBlock->Status = STATUS_SUCCESS;  /* times: accepted, as for the folder */
                    return STATUS_SUCCESS;
                default:
                    disc_denied_note(w32_handle_path(FileHandle), "a change");
                    IoStatusBlock->Status = STATUS_ACCESS_DENIED;
                    return STATUS_ACCESS_DENIED;
            }
        }
    }

    int fd = w32_handle_fd(FileHandle);
    if (fd < 0)
        return STATUS_INVALID_HANDLE;

    switch (FileInformationClass) {
        case XboxFilePositionInformation: {
            PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
            if (lseek(fd, (off_t)info->CurrentByteOffset.QuadPart, SEEK_SET) < 0)
                return STATUS_UNSUCCESSFUL;
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileEndOfFileInformation: {
            PXBOX_FILE_END_OF_FILE_INFORMATION info = (PXBOX_FILE_END_OF_FILE_INFORMATION)FileInformation;
            /* A pending overwrite ends here: ftruncate to the new size keeps
             * the old bytes below it (see s_overwrite_pending). */
            /* Needs write access, as on the Xbox (see handle_may_write in
             * the Win32 backend). */
            if ((fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDONLY) {
                IoStatusBlock->Status = STATUS_ACCESS_DENIED;
                return STATUS_ACCESS_DENIED;
            }
            overwrite_take(fd);
            if (ftruncate(fd, (off_t)info->EndOfFile.QuadPart) != 0)
                return STATUS_UNSUCCESSFUL;
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileAllocationInformation: {
            /* Reserve space before writing. The Win32 backend already handles
             * this; POSIX fell through to STATUS_NOT_IMPLEMENTED. A title calls it as it copies textures
             * into the utility-drive cache.
             *
             * NT semantics: an allocation below the end of file truncates to
             * it; one above only reserves space and leaves the size alone.
             * POSIX has no portable reservation, and the caller only needs the
             * write that follows to succeed, so growing is a no-op. */
            PXBOX_FILE_END_OF_FILE_INFORMATION info =
                (PXBOX_FILE_END_OF_FILE_INFORMATION)FileInformation;
            struct stat st;
            if ((fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDONLY) {
                IoStatusBlock->Status = STATUS_ACCESS_DENIED;
                return STATUS_ACCESS_DENIED;
            }
            overwrite_settle(fd);
            if (fstat(fd, &st) == 0 && (off_t)info->EndOfFile.QuadPart < st.st_size
                    && ftruncate(fd, (off_t)info->EndOfFile.QuadPart) != 0)
                return STATUS_UNSUCCESSFUL;
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileDispositionInformation: {
            PXBOX_FILE_DISPOSITION_INFORMATION info = (PXBOX_FILE_DISPOSITION_INFORMATION)FileInformation;
            /* POSIX: unlinking an open file removes it on last close -- this
             * matches NT "delete on close" semantics exactly. */
            /* A directory (XAPI's RemoveDirectory: open it with
             * FILE_DIRECTORY_FILE, set the disposition, close) needs rmdir:
             * unlink() fails on it with EISDIR / EPERM, and the directory
             * used to stay while the call reported success, so a deleted
             * save's folder came back in the next enumeration. */
            if (info->DeleteFile) {
                const char* p = w32_handle_path(FileHandle);
                if (p) {
                    struct stat st;
                    NTSTATUS st_del;
                    xbox_log(XBOX_LOG_INFO, XBOX_LOG_FILE, "delete %s", p);
                    st_del = delete_host_path(p, fstat(fd, &st) == 0 && S_ISDIR(st.st_mode));
                    /* Already gone: a second disposition on the handle. */
                    if (st_del != STATUS_SUCCESS && st_del != STATUS_OBJECT_NAME_NOT_FOUND) {
                        IoStatusBlock->Status = st_del;
                        IoStatusBlock->Information = 0;
                        return st_del;
                    }
                }
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileBasicInformation:
            /* Setting file times is non-essential for the game; accept it. */
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        default:
            /* stderr, not xbox_log: WARN is filtered out by default, and an
             * unimplemented info class is exactly the kind of silent gap that
             * surfaces far away. Halo's save path hits one, gets
             * STATUS_NOT_IMPLEMENTED, converts it to DOS error 317 and asserts
             * "couldn't open or create saved game file". */
            fprintf(stderr, "  [FILE] NtSetInformationFile: unhandled class %d\n",
                    (int)FileInformationClass);
            fflush(stderr);
            return STATUS_NOT_IMPLEMENTED;
    }
}

/* Rename an open file (NtSetInformationFile, FileRenameInformation).
 *
 * A title can build each utility-drive cache file as z:\...\name.tmp, then
 * rename it to name.dat and later open the .dat. With this class
 * unimplemented the rename failed, so every .dat open failed with
 * STATUS_OBJECT_NAME_NOT_FOUND and the title rebuilt the cache instead.
 *
 * The new name is resolved the way NT does:
 *   RootDirectory set    relative to that directory handle
 *   bare name, no root   within the file's own directory
 *   anything else        a full Xbox path, through the path table
 * POSIX rename() replaces an existing target, so ReplaceIfExists = FALSE is
 * checked first. The handle keeps working (the fd follows the inode), and its
 * recorded path is updated so a later delete-on-close removes the new name. */
NTSTATUS __stdcall xbox_RenameFileByHandle(
    HANDLE FileHandle, PXBOX_OBJECT_ATTRIBUTES NewName, BOOLEAN ReplaceIfExists)
{
    char dst[MAX_PATH];
    const char *src = w32_handle_path(FileHandle);
    const char *name = get_xbox_path(NewName);
    struct stat st;

    if (!src)
        return STATUS_INVALID_HANDLE;
    if (!name || !*name)
        return STATUS_INVALID_PARAMETER;
    if (xbox_path_has_dot_dot(name))
        return STATUS_OBJECT_NAME_INVALID;   /* FATX has no "..": no way out of the tree */
    if (disc_of(FileHandle) || xbox_disc_rel(src)) {
        disc_denied_note(src, "rename");
        return STATUS_ACCESS_DENIED;
    }

    if (NewName->RootDirectory
            || (!strchr(name, '\\') && !strchr(name, ':'))) {
        const char *base = NewName->RootDirectory
                         ? w32_handle_path(NewName->RootDirectory) : src;
        const char *slash;
        size_t dir;
        char *p;

        if (!base)
            return STATUS_INVALID_HANDLE;
        if (NewName->RootDirectory) {
            dir = strlen(base);
        } else {
            slash = strrchr(base, '/');
            dir = slash ? (size_t)(slash - base) : 0;
        }
        if (dir + 1 + strlen(name) >= sizeof dst)
            return STATUS_OBJECT_NAME_INVALID;
        memcpy(dst, base, dir);
        dst[dir] = '/';
        strcpy(dst + dir + 1, name[0] == '\\' ? name + 1 : name);
        for (p = dst + dir + 1; *p; p++)
            if (*p == '\\') *p = '/';
    } else if (!xbox_translate_path(name, dst, MAX_PATH)) {
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }

    if (xbox_disc_rel(dst)) {
        disc_denied_note(dst, "rename");
        return STATUS_ACCESS_DENIED;
    }
    if (strcmp(src, dst) != 0) {
        if (!ReplaceIfExists && stat(dst, &st) == 0)
            return STATUS_OBJECT_NAME_COLLISION;
        if (rename(src, dst) != 0) {
            int e = errno;
            fprintf(stderr, "  [FILE] rename %s -> %s FAILED (%s)\n",
                    src, dst, strerror(e));
            fflush(stderr);
            return errno_to_status(e);
        }
    }
    fprintf(stderr, "  [FILE] rename %s -> %s\n", src, dst);
    fflush(stderr);
    w32_handle_set_path(FileHandle, dst);
    return STATUS_SUCCESS;
}

/* The cluster size of the volume a handle is on. The image is opened again: the
 * title's handle may not be readable. */
static ULONG volume_spc(HANDLE file)
{
    const char *path = w32_handle_path(file), *base = path ? strrchr(path, '/') : NULL;
    char image[4096], digit = s_volume_digit;
    uint8_t h[FATX_HEADER_BYTES];
    ssize_t n;
    int fd;
    if (!base)
        return XBOX_SECTORS_PER_CLUSTER;
    if (!is_partition_image(base + 1)) {
        struct stat st;
        if (!digit || stat(path, &st) != 0 || !S_ISDIR(st.st_mode) ||
            snprintf(image, sizeof image, "%s/Partition%c.img", path, digit) >= (int)sizeof image)
            return XBOX_SECTORS_PER_CLUSTER;
        path = image;
    }
    if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
        return XBOX_SECTORS_PER_CLUSTER;
    n = pread(fd, h, sizeof h, 0);
    close(fd);
    return fatx_header_spc(h, n > 0 ? (size_t)n : 0);
}

NTSTATUS __stdcall xbox_NtQueryVolumeInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FsInformation, ULONG Length, XBOX_FS_INFORMATION_CLASS FsInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FsInformation)
        return STATUS_INVALID_PARAMETER;

    switch (FsInformationClass) {
        case XboxFileFsSizeInformation: {
            PXBOX_FILE_FS_SIZE_INFORMATION info = (PXBOX_FILE_FS_SIZE_INFORMATION)FsInformation;
            struct statvfs vfs;
            int fd = w32_handle_fd(FileHandle);
            /* Xbox geometry, not the host's -- see the note on
             * XBOX_SECTORS_PER_CLUSTER above. */
            info->BytesPerSector = XBOX_BYTES_PER_SECTOR;
            info->SectorsPerAllocationUnit = volume_spc(FileHandle);
            if (disc_of(FileHandle)) {
                /* The DVD: its size, nothing free. */
                ULONGLONG cs = (ULONGLONG)info->BytesPerSector * info->SectorsPerAllocationUnit;
                info->TotalAllocationUnits.QuadPart = (LONGLONG)(xbox_disc_partition_bytes() / cs);
                info->AvailableAllocationUnits.QuadPart = 0;
            } else if (fd >= 0 && fstatvfs(fd, &vfs) == 0) {
                ULONGLONG cs = (ULONGLONG)info->BytesPerSector * info->SectorsPerAllocationUnit;
                ULONGLONG total = (ULONGLONG)vfs.f_blocks * vfs.f_frsize;
                ULONGLONG avail = (ULONGLONG)vfs.f_bavail * vfs.f_frsize;
                info->TotalAllocationUnits.QuadPart = total / cs;
                info->AvailableAllocationUnits.QuadPart = avail / cs;
            } else {
                info->TotalAllocationUnits.QuadPart = 1048576;
                info->AvailableAllocationUnits.QuadPart = 524288;
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_FS_SIZE_INFORMATION);
            return STATUS_SUCCESS;
        }
        default: {
            ULONG info = 0;
            int known;
            NTSTATUS st = fs_query_common(disc_of(FileHandle) != NULL, FsInformation, Length, (int)FsInformationClass, &info, &known);
            if (known) {
                IoStatusBlock->Status = st;
                IoStatusBlock->Information = info;
                return st;
            }
            xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                "NtQueryVolumeInformationFile: unhandled class %d", FsInformationClass);
            return STATUS_NOT_IMPLEMENTED;
        }
    }
}

NTSTATUS __stdcall xbox_NtFlushBuffersFile(HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock)
{
    int fd = w32_handle_fd(FileHandle);
    if (fd >= 0) fsync(fd);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = 0;
    }
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtQueryFullAttributesFile(
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes,
    PXBOX_FILE_NETWORK_OPEN_INFORMATION FileInformation)
{
    char host_path[MAX_PATH];
    struct stat st;

    if (!FileInformation)
        return STATUS_INVALID_PARAMETER;
    if (!posix_obj_path(ObjectAttributes, host_path, MAX_PATH))
        return STATUS_OBJECT_PATH_NOT_FOUND;
    {
        const char *rel = xbox_disc_rel(host_path);
        if (rel) {
            const xbox_disc_node *n = xbox_disc_find(rel, NULL);
            LONGLONG size;
            if (!n)
                return STATUS_OBJECT_NAME_NOT_FOUND;
            size = (LONGLONG)xbox_disc_node_size(n);
            disc_time(&FileInformation->CreationTime);
            disc_time(&FileInformation->LastAccessTime);
            disc_time(&FileInformation->LastWriteTime);
            FileInformation->ChangeTime = FileInformation->LastWriteTime;
            FileInformation->EndOfFile.QuadPart = size;
            FileInformation->AllocationSize.QuadPart = (size + 4095) & ~4095LL;
            FileInformation->FileAttributes = disc_attrs(n);
            return STATUS_SUCCESS;
        }
    }
    if (stat(host_path, &st) != 0)
        return STATUS_OBJECT_NAME_NOT_FOUND;

    unix_to_filetime(st.st_ctime, 0, &FileInformation->CreationTime);
    unix_to_filetime(st.st_atime, 0, &FileInformation->LastAccessTime);
    unix_to_filetime(st.st_mtime, 0, &FileInformation->LastWriteTime);
    FileInformation->ChangeTime = FileInformation->LastWriteTime;
    FileInformation->EndOfFile.QuadPart = st.st_size;
    FileInformation->AllocationSize.QuadPart = (st.st_size + 4095) & ~4095LL;
    FileInformation->FileAttributes = mode_to_xbox_attrs(st.st_mode);
    return STATUS_SUCCESS;
}

/* Directory enumeration state, keyed by the directory's Nt handle. */
#define MAX_DIR_CONTEXTS 64
typedef struct {
    HANDLE handle;
    DIR*   dir;
    char   pattern[64];
} DIR_CONTEXT;

static DIR_CONTEXT s_dir_contexts[MAX_DIR_CONTEXTS];
static CRITICAL_SECTION s_dir_cs;
static BOOL s_dir_cs_init = FALSE;

/* As on Win32: a closed directory handle takes its enumeration with it. The
 * handle is a heap object, and the allocator hands a freed one straight back,
 * so a search abandoned after one result otherwise resumed under the next
 * directory opened: its first answer came from the old directory. */
void xbox_dir_context_drop(HANDLE FileHandle)
{
    if (!s_dir_cs_init)
        return;
    EnterCriticalSection(&s_dir_cs);
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++) {
        if (s_dir_contexts[i].handle == FileHandle) {
            if (s_dir_contexts[i].dir)
                closedir(s_dir_contexts[i].dir);
            s_dir_contexts[i].dir = NULL;
            s_dir_contexts[i].handle = NULL;
        }
    }
    LeaveCriticalSection(&s_dir_cs);
}

NTSTATUS __stdcall xbox_NtQueryDirectoryFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
    XBOX_FILE_INFORMATION_CLASS FileInformationClass,
    PXBOX_ANSI_STRING FileName, BOOLEAN RestartScan)
{
    (void)Event; (void)ApcRoutine; (void)ApcContext;
    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;
    IoStatusBlock->Information = 0;
    if (FileInformationClass != XboxFileDirectoryInformation) {
        IoStatusBlock->Status = STATUS_INVALID_INFO_CLASS;
        return STATUS_INVALID_INFO_CLASS;
    }
    if (Length < DIR_ENTRY_HEADER) {
        IoStatusBlock->Status = STATUS_INFO_LENGTH_MISMATCH;
        return STATUS_INFO_LENGTH_MISMATCH;
    }

    {
        /* A directory of the disc image: the same rules as below (pattern
         * taken when a search starts, '.' and '..' never listed, the search
         * starts again after STATUS_NO_MORE_FILES), the children in the
         * image's order. */
        disc_file *df = disc_of(FileHandle);
        if (df) {
            const xbox_disc_node *c = NULL;
            if (!xbox_disc_node_is_dir(df->node)) {
                IoStatusBlock->Status = STATUS_NO_MORE_FILES;   /* opendir of a file fails */
                return STATUS_NO_MORE_FILES;
            }
            if (RestartScan || !df->scanning) {
                df->scanning = 1;
                df->next = 0;
                if (FileName && FileName->Buffer && FileName->Length > 0) {
                    USHORT n = FileName->Length;
                    if (n >= sizeof(df->pattern)) n = sizeof(df->pattern) - 1;
                    memcpy(df->pattern, FileName->Buffer, n);
                    df->pattern[n] = '\0';
                } else {
                    strcpy(df->pattern, "*");
                }
            }
            while ((c = xbox_disc_node_child(df->node, df->next)) != NULL) {
                df->next++;
                if (fnmatch(df->pattern, xbox_disc_node_name(c), FNM_CASEFOLD) == 0)
                    break;
            }
            if (!c) {
                df->scanning = 0;
                IoStatusBlock->Status = STATUS_NO_MORE_FILES;
                return STATUS_NO_MORE_FILES;
            }
            PXBOX_FILE_DIRECTORY_INFORMATION entry = (PXBOX_FILE_DIRECTORY_INFORMATION)FileInformation;
            const char *name = xbox_disc_node_name(c);
            int name_len = (int)strlen(name);
            LONGLONG size = (LONGLONG)xbox_disc_node_size(c);
            memset(entry, 0, Length);
            disc_time(&entry->CreationTime);
            disc_time(&entry->LastAccessTime);
            disc_time(&entry->LastWriteTime);
            entry->ChangeTime = entry->LastWriteTime;
            entry->EndOfFile.QuadPart = size;
            entry->AllocationSize.QuadPart = (size + 4095) & ~4095LL;
            entry->FileAttributes = disc_attrs(c);
            return dir_entry_name(entry, Length, name, (ULONG)name_len, IoStatusBlock);
        }
    }

    if (!s_dir_cs_init) { InitializeCriticalSection(&s_dir_cs); s_dir_cs_init = TRUE; }
    EnterCriticalSection(&s_dir_cs);

    /* Locate or create the per-handle enumeration context. */
    DIR_CONTEXT* ctx = NULL;
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++)
        if (s_dir_contexts[i].handle == FileHandle) { ctx = &s_dir_contexts[i]; break; }
    if (!ctx) {
        for (int i = 0; i < MAX_DIR_CONTEXTS; i++)
            if (s_dir_contexts[i].handle == NULL) { ctx = &s_dir_contexts[i]; break; }
        if (!ctx) { LeaveCriticalSection(&s_dir_cs); return STATUS_INSUFFICIENT_RESOURCES; }
        ctx->handle = FileHandle;
        ctx->dir = NULL;
    }

    if (RestartScan || ctx->dir == NULL) {
        if (ctx->dir) { closedir(ctx->dir); ctx->dir = NULL; }
        const char* dpath = w32_handle_path(FileHandle);
        if (!dpath) { LeaveCriticalSection(&s_dir_cs); return STATUS_UNSUCCESSFUL; }
        ctx->dir = opendir(dpath);
        if (!ctx->dir) {
            LeaveCriticalSection(&s_dir_cs);
            IoStatusBlock->Status = STATUS_NO_MORE_FILES;
            return STATUS_NO_MORE_FILES;
        }
        if (FileName && FileName->Buffer && FileName->Length > 0) {
            USHORT n = FileName->Length;
            if (n >= sizeof(ctx->pattern)) n = sizeof(ctx->pattern) - 1;
            memcpy(ctx->pattern, FileName->Buffer, n);
            ctx->pattern[n] = '\0';
        } else {
            strcpy(ctx->pattern, "*");
        }
    }

    /* Advance to the next entry matching the search pattern. */
    struct dirent* de;
    const char* dpath = w32_handle_path(FileHandle);
    struct stat st;
    for (;;) {
        de = readdir(ctx->dir);
        if (!de) {
            closedir(ctx->dir);
            ctx->dir = NULL;
            ctx->handle = NULL;
            LeaveCriticalSection(&s_dir_cs);
            IoStatusBlock->Status = STATUS_NO_MORE_FILES;
            return STATUS_NO_MORE_FILES;
        }
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        if (fnmatch(ctx->pattern, de->d_name, FNM_CASEFOLD) == 0)
            break;
    }

    char full[MAX_PATH], name[256];
    snprintf(full, sizeof(full), "%s/%s", dpath ? dpath : ".", de->d_name);
    snprintf(name, sizeof(name), "%s", de->d_name);
    if (stat(full, &st) != 0)
        memset(&st, 0, sizeof(st));
    LeaveCriticalSection(&s_dir_cs);

    PXBOX_FILE_DIRECTORY_INFORMATION entry = (PXBOX_FILE_DIRECTORY_INFORMATION)FileInformation;
    memset(entry, 0, Length);

    int name_len = (int)strlen(name);
    entry->NextEntryOffset = 0;
    entry->FileIndex = 0;
    unix_to_filetime(st.st_ctime, 0, &entry->CreationTime);
    unix_to_filetime(st.st_atime, 0, &entry->LastAccessTime);
    unix_to_filetime(st.st_mtime, 0, &entry->LastWriteTime);
    entry->ChangeTime = entry->LastWriteTime;
    entry->EndOfFile.QuadPart = st.st_size;
    entry->AllocationSize.QuadPart = (st.st_size + 4095) & ~4095LL;
    entry->FileAttributes = mode_to_xbox_attrs(st.st_mode);
    return dir_entry_name(entry, Length, name, (ULONG)name_len, IoStatusBlock);
}

/* ── Save states (XBA-246, kernel_kobj_state.h) ──────────────────────────
 *
 * A file handle is its host path, how it was opened, and where its position
 * is. A disc image file is its path in the image and its position. What
 * cannot be carried: a host directory search in progress (a DIR stream). */
int xbox_FileStateRead(void *h, XboxFileState *out, char *why, size_t n)
{
    w32_state ws;
    int i, busy = 0;

    if (!w32_state_read((HANDLE)h, &ws) || ws.kind != W32_STATE_FILE)
        return 0;
    memset(out, 0, sizeof *out);
    if (!ws.path || strlen(ws.path) >= sizeof out->path) {
        snprintf(why, n, "file with no host path, or one too long");
        return -1;
    }
    strcpy(out->path, ws.path);
    if (ws.has_ext) {
        disc_file *f = disc_of((HANDLE)h);
        if (!f || ws.fd >= 0) {
            snprintf(why, n, "file backed by an object the file layer does not know");
            return -1;
        }
        out->disc = 1;
        out->is_dir = f->node && xbox_disc_node_is_dir(f->node);
        out->offset = f->pos;
        out->disc_next = f->next;
        out->disc_scanning = f->scanning;
        memcpy(out->disc_pattern, f->pattern, sizeof out->disc_pattern);
        out->disc_pattern[sizeof out->disc_pattern - 1] = 0;
        return 1;
    }
    if (ws.fd < 0) {
        snprintf(why, n, "file handle with no host fd");
        return -1;
    }
    {
        struct stat st;
        int fl = fcntl(ws.fd, F_GETFL);
        off_t pos = lseek(ws.fd, 0, SEEK_CUR);
        if (fl < 0 || fstat(ws.fd, &st) != 0) {
            snprintf(why, n, "host fd %d unreadable (errno %d)", ws.fd, errno);
            return -1;
        }
        out->flags = fl & (O_ACCMODE | O_APPEND);
        out->is_dir = S_ISDIR(st.st_mode);
        out->offset = pos < 0 ? 0 : (int64_t)pos;
        out->overwrite_pending = ws.fd < FATX_PENDING_MAX && s_overwrite_pending[ws.fd];
    }
    if (s_dir_cs_init) {
        EnterCriticalSection(&s_dir_cs);
        for (i = 0; i < MAX_DIR_CONTEXTS; i++)
            if (s_dir_contexts[i].handle == (HANDLE)h && s_dir_contexts[i].dir)
                busy = 1;
        LeaveCriticalSection(&s_dir_cs);
    }
    if (busy) {
        snprintf(why, n, "directory search in progress on %s", out->path);
        return -1;
    }
    return 1;
}

void *xbox_FileStateReopen(const XboxFileState *s, char *why, size_t n)
{
    int fd;

    if (s->disc) {
        const char *rel = xbox_disc_rel(s->path);
        const xbox_disc_node *node;
        disc_file *f;
        int how = 0;
        if (!rel || !(node = xbox_disc_find(rel, &how))) {
            snprintf(why, n, "%s is not on the mounted disc image", s->path);
            return NULL;
        }
        f = (disc_file *)calloc(1, sizeof *f);
        if (!f) {
            snprintf(why, n, "out of memory");
            return NULL;
        }
        f->node = node;
        f->pos = s->offset;
        f->next = s->disc_next;
        f->scanning = s->disc_scanning;
        memcpy(f->pattern, s->disc_pattern, sizeof f->pattern);
        return w32_open_handle_ext(-1, s->path, f, free);
    }
    fd = s->is_dir ? open(s->path, O_RDONLY | O_DIRECTORY)
                   : open(s->path, s->flags & (O_ACCMODE | O_APPEND));
    if (fd < 0) {
        snprintf(why, n, "cannot reopen %s (errno %d)", s->path, errno);
        return NULL;
    }
    if (!s->is_dir && s->offset && lseek(fd, (off_t)s->offset, SEEK_SET) < 0) {
        snprintf(why, n, "cannot seek %s to %lld (errno %d)", s->path,
                 (long long)s->offset, errno);
        close(fd);
        return NULL;
    }
    if (fd < FATX_PENDING_MAX)
        s_overwrite_pending[fd] = (unsigned char)(s->overwrite_pending != 0);
    return w32_open_handle(fd, s->path);
}

void xbox_FileStateForget(void *h)
{
    overwrite_take(w32_handle_fd((HANDLE)h));
    xbox_dir_context_drop((HANDLE)h);
}

#endif /* _WIN32 */

/* ======================================================================== */
/* ====================  Platform-independent  ============================ */
/* ======================================================================== */

NTSTATUS __stdcall xbox_NtOpenFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    ULONG ShareAccess, ULONG OpenOptions)
{
    /* NtOpenFile is NtCreateFile with FILE_OPEN disposition */
    return xbox_NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes,
        IoStatusBlock, NULL, 0, ShareAccess, XBOX_FILE_OPEN, OpenOptions);
}

NTSTATUS __stdcall xbox_IoCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
    ULONG Disposition, ULONG CreateOptions, ULONG Options)
{
    (void)Options;
    return xbox_NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
        AllocationSize, FileAttributes, ShareAccess, Disposition, CreateOptions);
}

NTSTATUS __stdcall xbox_NtFsControlFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, ULONG FsControlCode,
    PVOID InputBuffer, ULONG InputBufferLength,
    PVOID OutputBuffer, ULONG OutputBufferLength)
{
    (void)FileHandle; (void)Event; (void)ApcRoutine; (void)ApcContext;
    (void)InputBuffer; (void)InputBufferLength; (void)OutputBuffer; (void)OutputBufferLength;
    xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE, "NtFsControlFile(0x%X) - stub", FsControlCode);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_NOT_IMPLEMENTED;
        IoStatusBlock->Information = 0;
    }
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS __stdcall xbox_NtDeviceIoControlFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, ULONG IoControlCode,
    PVOID InputBuffer, ULONG InputBufferLength,
    PVOID OutputBuffer, ULONG OutputBufferLength)
{
    (void)FileHandle; (void)Event; (void)ApcRoutine; (void)ApcContext;
    (void)InputBuffer; (void)InputBufferLength; (void)OutputBuffer; (void)OutputBufferLength;
    xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE, "NtDeviceIoControlFile(0x%X) - stub", IoControlCode);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_NOT_IMPLEMENTED;
        IoStatusBlock->Information = 0;
    }
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS __stdcall xbox_NtOpenSymbolicLinkObject(
    PHANDLE LinkHandle, PXBOX_OBJECT_ATTRIBUTES ObjectAttributes)
{
    /*
     * Xbox uses symbolic links for drive-letter mapping (D: -> \Device\CdRom0).
     * Path translation handles this transparently, so return a dummy handle.
     */
    if (LinkHandle)
        *LinkHandle = (HANDLE)(ULONG_PTR)0xDEAD0001;
    XBOX_TRACE(XBOX_LOG_FILE, "NtOpenSymbolicLinkObject(%s) - stub",
        get_xbox_path(ObjectAttributes) ? get_xbox_path(ObjectAttributes) : "?");
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtQuerySymbolicLinkObject(
    HANDLE LinkHandle, PXBOX_ANSI_STRING LinkTarget, PULONG ReturnedLength)
{
    (void)LinkHandle;
    const char* target = "\\Device\\CdRom0";
    if (LinkTarget && LinkTarget->Buffer) {
        USHORT len = (USHORT)strlen(target);
        if (len < LinkTarget->MaximumLength) {
            memcpy(LinkTarget->Buffer, target, len + 1);
            LinkTarget->Length = len;
        }
    }
    if (ReturnedLength)
        *ReturnedLength = (ULONG)strlen(target);
    return STATUS_SUCCESS;
}
