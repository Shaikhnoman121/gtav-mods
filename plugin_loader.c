// plugin_loader.c - loads libkillcam.so directly from APK lib/arm64-v8a/
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

struct PluginHost {
    void (*m_title)(const char *);
    int (*m_opt)(const char *);
    int (*m_toggle)(const char *, int);
    int (*m_float)(const char *, float *, float, float, float, int);
    int (*m_int)(const char *, int *, int, int, int);
    void (*m_break)(const char *);
    void (*notify)(const char *, ...);
};
static struct PluginHost g_pl_host = { m_title, m_opt, m_toggle, m_float, m_int, m_break, notify };

#define MAX_PLUGINS 32
typedef struct {
    char name[64];
    void *handle;
    void (*init)(u64, struct PluginHost *);
    void (*tick)(int, u64);
    void (*menu)(void);
} LoadedPlugin;

static LoadedPlugin g_plugins[MAX_PLUGINS];
static int g_plugins_n = 0, g_plugins_scanned = 0, g_sel_plugin = 0;

static void plugins_scan_and_load(void) {
    if (g_plugins_scanned) return;
    g_plugins_scanned = 1;

    void *h = dlopen("libkillcam.so", 2);
    if (!h) return;

    LoadedPlugin *p = &g_plugins[g_plugins_n];
    snprintf(p->name, sizeof(p->name), "libkillcam.so");
    p->handle = h;
    p->init = (void (*)(u64, struct PluginHost *))dlsym(h, "plugin_init");
    p->tick = (void (*)(int, u64))dlsym(h, "plugin_tick");
    p->menu = (void (*)(void))dlsym(h, "plugin_menu");
    if (p->init) p->init(g_base, &g_pl_host);
    g_plugins_n++;
}

static void plugins_tick_all(int now) {
    plugins_scan_and_load();
    for (int i = 0; i < g_plugins_n; i++) {
        if (g_plugins[i].tick) g_plugins[i].tick(now, g_base);
    }
}

static void sub_plugin_detail(void) {
    if (g_sel_plugin < 0 || g_sel_plugin >= g_plugins_n) { m_pop(); return; }
    LoadedPlugin *p = &g_plugins[g_sel_plugin];
    m_title(p->name);
    if (p->menu) p->menu();
    else m_break("No settings menu");
}

static void sub_plugins_manager(void) {
    m_title("External Plugins (.so)");
    plugins_scan_and_load();
    if (g_plugins_n == 0) {
        m_break("libkillcam.so not found");
        m_break("Add libkillcam.so to APK");
        return;
    }
    for (int i = 0; i < g_plugins_n; i++) {
        if (m_sub(g_plugins[i].name, sub_plugin_detail)) {
            g_sel_plugin = i;
        }
    }
}
