/* Descriptor sets of textures, kept (host_vk_dev.h). Titles draw the same textures frame after frame: a set written
 * once is bound again, where allocating and writing one is among the dearest things a batch asks of a driver. */
#include "host_vk_dev.h"
#include "host_vk_sets.h"

#include <string.h>

#define WAYS 4
#define BUCKETS 512
#define POOL 256                        /* sets of a pool */

typedef struct {
    VkDescriptorSetLayout layout;       /* the set's */
    VkDescriptorSet set;
    uint64_t used;                      /* the serial of the last command buffer that has it */
    uint32_t n;                         /* 0: what is in the set is gone */
    VkImageView view[HOST_VK_SET_TEXTURES];
    VkSampler samp[HOST_VK_SET_TEXTURES];
} Kept;
static Kept s_kept[BUCKETS][WAYS];
static VkDescriptorPool s_pool[BUCKETS * WAYS / POOL];
static uint32_t s_npool, s_left;        /* sets the last pool still has */
/* How many live sets hold an object of this hash: most objects freed are in none. */
static uint16_t s_holds[1024];

static uint32_t mix(uint64_t h) { return (uint32_t)((h * 0x9E3779B97F4A7C15ull) >> 40); }
static uint16_t *holds(uint64_t object) { return &s_holds[mix(object) & 1023]; }

static void hold(const Kept *k, int by)
{
    uint32_t i;

    for (i = 0; i < k->n; i++) {
        *holds((uint64_t)(uintptr_t)k->view[i]) += (uint16_t)by;
        *holds((uint64_t)(uintptr_t)k->samp[i]) += (uint16_t)by;
    }
}

static VkDescriptorSet set_make(VkDescriptorSetLayout layout)
{
    VkDescriptorPoolSize size = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, POOL * HOST_VK_SET_TEXTURES };
    VkDescriptorPoolCreateInfo ci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, POOL, 1, &size };
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, VK_NULL_HANDLE, 1,
                                       &layout };
    VkDescriptorSet set;

    if (!s_left) {
        if (s_npool == sizeof s_pool / sizeof s_pool[0]
            || vk.CreateDescriptorPool(vk.device, &ci, NULL, &s_pool[s_npool]) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        s_npool++;
        s_left = POOL;
    }
    ai.descriptorPool = s_pool[s_npool - 1];
    if (vk.AllocateDescriptorSets(vk.device, &ai, &set) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    s_left--;
    return set;
}

static void set_write(VkDescriptorSet set, const VkImageView *view, const VkSampler *samp, uint32_t n)
{
    VkDescriptorImageInfo ii[HOST_VK_SET_TEXTURES];
    VkWriteDescriptorSet w[HOST_VK_SET_TEXTURES];
    uint32_t i;

    memset(w, 0, sizeof w);
    for (i = 0; i < n; i++) {
        ii[i].sampler = samp[i];
        ii[i].imageView = view[i];
        ii[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = &ii[i];
    }
    vk.UpdateDescriptorSets(vk.device, n, w, 0, NULL);
}

VkDescriptorSet host_vk_texture_set(VkDescriptorSetLayout layout, const VkImageView *view, const VkSampler *samp,
                                    uint32_t n)
{
    uint64_t h = (uint64_t)(uintptr_t)layout;
    Kept *b, *k = NULL;
    VkDescriptorSet set;
    uint32_t i;

    for (i = 0; i < n; i++) {
        h = (h ^ (uint64_t)(uintptr_t)view[i]) * 0x9E3779B97F4A7C15ull;
        h = (h ^ h >> 29 ^ (uint64_t)(uintptr_t)samp[i]) * 0x9E3779B97F4A7C15ull;
    }
    b = s_kept[(h >> 40) % BUCKETS];
    for (i = 0; i < WAYS; i++)
        if (b[i].n == n && b[i].layout == layout && !memcmp(b[i].view, view, n * sizeof *view)
            && !memcmp(b[i].samp, samp, n * sizeof *samp)) {
            b[i].used = host_vk_now();
            return b[i].set;
        }
    /* The one unused for longest, if the GPU is done with it. */
    for (i = 0; i < WAYS; i++)
        if ((!b[i].set || b[i].layout == layout) && (!k || b[i].used < k->used))
            k = &b[i];
    if (k && k->set && !host_vk_done(k->used))
        k = NULL;
    if (k && !k->set)
        k->set = set_make(layout);
    if (!k || !k->set) {                /* one for this command buffer only */
        if ((set = host_vk_set(layout)))
            set_write(set, view, samp, n);
        return set;
    }
    hold(k, -1);
    k->layout = layout;
    k->used = host_vk_now();
    k->n = n;
    memcpy(k->view, view, n * sizeof *view);
    memcpy(k->samp, samp, n * sizeof *samp);
    hold(k, 1);
    set_write(k->set, view, samp, n);
    return k->set;
}

void host_vk_sets_forget(uint64_t object)
{
    uint32_t i, j;

    if (!object || !*holds(object))
        return;
    for (i = 0; i < BUCKETS * WAYS; i++) {
        Kept *k = &s_kept[0][0] + i;
        for (j = 0; j < k->n; j++)
            if ((uint64_t)(uintptr_t)k->view[j] == object || (uint64_t)(uintptr_t)k->samp[j] == object) {
                hold(k, -1);
                k->n = 0;
            }
    }
}

void host_vk_sets_close(void)
{
    uint32_t i;

    for (i = 0; i < s_npool; i++)
        vk.DestroyDescriptorPool(vk.device, s_pool[i], NULL);
    memset(s_kept, 0, sizeof s_kept);
    memset(s_holds, 0, sizeof s_holds);
    s_npool = s_left = 0;
}
