/* See vk/host_vk_store.h. */
#include "host_vk_store.h"
#include "platform/host_hash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_LIST (48u << 20)            /* a longer list starts over */

/* Native byte order: the files stay on their device. */
typedef struct { char magic[8]; uint64_t kind; } ListHead;
typedef struct { uint32_t type, bytes; uint64_t hash; } RecordHead;
typedef struct {
    char magic[8];
    uint32_t vendor, device, driver, bytes;
    uint8_t uuid[VK_UUID_SIZE];
    uint64_t hash;
} CacheHead;

static char s_dir[900];                 /* "": closed */

static void path(char *out, size_t n, const char *name) { snprintf(out, n, "%s/%s", s_dir, name); }

/* A whole file; NULL when it is not there or empty. */
static uint8_t *slurp(const char *name, size_t *n)
{
    char p[1024];
    uint8_t *b = NULL;
    FILE *f;
    long len;

    path(p, sizeof p, name);
    if (!(f = fopen(p, "rb")))
        return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0
        && (b = (uint8_t *)malloc((size_t)len)) != NULL) {
        *n = fread(b, 1, (size_t)len, f);
    }
    fclose(f);
    return b;
}

int host_vk_store_open(const char *dir, uint64_t kind, void (*record)(uint32_t type, const uint8_t *p, size_t n))
{
    const char *e = getenv("RECOMP_GPU_SHADER_CACHE");
    ListHead h = { "XRVKLIST", kind };
    char p[1024];
    size_t n = 0, at = sizeof h;
    uint8_t *b;

    s_dir[0] = 0;
    if ((e && strcmp(e, "0") == 0) || strlen(dir) >= sizeof s_dir)
        return 0;
    strcpy(s_dir, dir);
    path(p, sizeof p, "vulkan.list");
    b = slurp("vulkan.list", &n);
    if (!b || n < sizeof h || n > MAX_LIST || memcmp(b, &h, sizeof h) != 0) {
        FILE *f = fopen(p, "wb");
        if (!f || fwrite(&h, sizeof h, 1, f) != 1)
            s_dir[0] = 0;
        if (f)
            fclose(f);
        free(b);
        return s_dir[0] != 0;
    }
    while (n - at >= sizeof(RecordHead)) {
        RecordHead r;
        memcpy(&r, b + at, sizeof r);
        if (r.bytes > n - at - sizeof r || host_hash4(b + at + sizeof r, r.bytes) != r.hash)
            break;
        record(r.type, b + at + sizeof r, r.bytes);
        at += sizeof r + r.bytes;
    }
    free(b);
    if (at != n && truncate(p, (off_t)at) != 0)
        remove(p);
    return 1;
}

void host_vk_store_put(uint32_t type, const void *a, size_t na, const void *b, size_t nb)
{
    RecordHead r = { type, (uint32_t)(na + nb), 0 };
    char p[1024];
    uint8_t *w;
    FILE *f;

    if (!s_dir[0] || !(w = (uint8_t *)malloc(sizeof r + na + nb)))
        return;
    memcpy(w + sizeof r, a, na);
    if (nb)
        memcpy(w + sizeof r + na, b, nb);
    r.hash = host_hash4(w + sizeof r, na + nb);
    memcpy(w, &r, sizeof r);
    path(p, sizeof p, "vulkan.list");
    if ((f = fopen(p, "ab")) != NULL) {
        fwrite(w, sizeof r + na + nb, 1, f);
        fclose(f);
    }
    free(w);
}

static CacheHead cache_head(const uint8_t *data, size_t n)
{
    CacheHead h;

    memset(&h, 0, sizeof h);
    memcpy(h.magic, "XRVKPIPE", 8);
    h.vendor = vk.props.vendorID;
    h.device = vk.props.deviceID;
    h.driver = vk.props.driverVersion;
    h.bytes = (uint32_t)n;
    memcpy(h.uuid, vk.props.pipelineCacheUUID, sizeof h.uuid);
    h.hash = host_hash4(data, n);
    return h;
}

void host_vk_store_cache_load(void)
{
    VkPipelineCacheCreateInfo ci = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, NULL, 0, 0, NULL };
    VkPipelineCache c = VK_NULL_HANDLE;
    CacheHead h;
    size_t n = 0;
    uint8_t *b = s_dir[0] ? slurp("vulkan.cache", &n) : NULL;

    if (b && n > sizeof h) {
        /* Drivers have crashed on what another one wrote, or on half a file. */
        h = cache_head(b + sizeof h, n - sizeof h);
        ci.initialDataSize = n - sizeof h;
        ci.pInitialData = b + sizeof h;
        if (memcmp(&h, b, sizeof h) == 0 && vk.CreatePipelineCache(vk.device, &ci, NULL, &c) == VK_SUCCESS) {
            if (vk.cache)
                vk.DestroyPipelineCache(vk.device, vk.cache, NULL);
            vk.cache = c;
        }
    }
    free(b);
}

void host_vk_store_cache_save(void)
{
    char p[1024], t[1024];
    uint8_t *b = NULL;
    CacheHead h;
    size_t n = 0;
    FILE *f;
    int ok;

    if (!s_dir[0] || !vk.cache || vk.GetPipelineCacheData(vk.device, vk.cache, &n, NULL) != VK_SUCCESS || !n
        || !(b = (uint8_t *)malloc(n)))
        return;
    path(p, sizeof p, "vulkan.cache");
    path(t, sizeof t, "vulkan.cache.tmp");
    if (vk.GetPipelineCacheData(vk.device, vk.cache, &n, b) == VK_SUCCESS && (f = fopen(t, "wb")) != NULL) {
        h = cache_head(b, n);
        ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(b, n, 1, f) == 1;
        ok = fclose(f) == 0 && ok;
        if (!ok || rename(t, p) != 0)
            remove(t);
    }
    free(b);
}

void host_vk_store_close(void) { s_dir[0] = 0; }
