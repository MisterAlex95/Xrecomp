/* Between host_vk_dev.c and host_vk_sets.c. */
#ifndef XRECOMP_HOST_VK_SETS_H
#define XRECOMP_HOST_VK_SETS_H
#include <stdint.h>
/* A view or a sampler is about to be destroyed: no kept set may be found by its name again. */
void host_vk_sets_forget(uint64_t object);
void host_vk_sets_close(void);
#endif
