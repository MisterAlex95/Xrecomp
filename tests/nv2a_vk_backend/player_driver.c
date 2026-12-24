/* libxba_vkdriver.so (android/app/src/main/cpp/vkdriver.c) as the driver test needs it: the driver the player chose is
 * the system's, or with TEST_DRIVER=useless one on which nothing can be made. */
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

void *vkGetInstanceProcAddr(void *instance, const char *name);
void *xba_vkdriver_open(const char *hooks, const char *dir, const char *lib);
const char *xba_vkdriver_last_error(void);

void *vkGetInstanceProcAddr(void *instance, const char *name)
{
    (void)instance;
    (void)name;
    return NULL;
}

void *xba_vkdriver_open(const char *hooks, const char *dir, const char *lib)
{
    const char *kind = getenv("TEST_DRIVER");

    (void)hooks;
    (void)dir;
    (void)lib;
    if (kind && strcmp(kind, "useless") == 0)
        return dlopen("libxba_vkdriver.so", RTLD_NOW | RTLD_LOCAL);
    return dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
}

const char *xba_vkdriver_last_error(void) { return ""; }
