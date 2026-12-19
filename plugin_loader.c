// plugin_loader.c - Loads all .so plugins from files/plugins/ at runtime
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
    char pdir[400];
    mm_path(pdir, sizeof pdir, "plugins");
    mkdir(pdir, 0777);
    DIR *d = opendir(pdir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && g_plugins_n < MAX_PLUGINS) {
        size_t len = strlen(e->d_name);
        if (len < 4 || strcmp(e->d_name + len - 3, ".so") != 0) continue;
        char full[512];
        snprintf(full, sizeof full, "%s/%s", pdir, e->d_name);
        void *h = dlopen(full, 2);
        if (!h) { LOGI("plugin load failed: %s", full); continue; }
        LoadedPlugin *pl = &g_plugins[g_plugins_n++];
        snprintf(pl->name, sizeof pl->name, "%s", e->d_name);
        pl->handle = h;
        pl->init = (void (*)(u64, struct PluginHost *))dlsym(h, "plugin_init");
        pl->tick = (void (*)(int, u64))dlsym(h, "plugin_tick");
        pl->menu = (void (*)(void))dlsym(h, "plugin_menu");
        if (pl->init) pl->init(g_base, &g_pl_host);
        LOGI("plugin loaded: %s", pl->name);
    }
    closedir(d);
}

static void sub_plugin_detail(void) {
    if (g_sel_plugin >= 0 && g_sel_plugin < g_plugins_n && g_plugins[g_sel_plugin].menu)
        g_plugins[g_sel_plugin].menu();
    else { m_title("Plugin"); m_break("No menu options for this plugin"); }
}

static void sub_plugins(void) {
    m_title("External Plugins (.so)");
    char pdir[400];
    mm_path(pdir, sizeof pdir, "plugins");
    if (g_plugins_n == 0) {
        m_break("No .so plugins loaded");
        m_break("Put .so files in:");
        m_break("files/plugins/");
        return;
    }
    for (int i = 0; i < g_plugins_n; i++) {
        if (m_sub(g_plugins[i].name, sub_plugin_detail)) g_sel_plugin = i;
    }
}

static void plugins_tick(int now) {
    plugins_scan_and_load();
    for (int i = 0; i < g_plugins_n; i++) {
        if (g_plugins[i].tick) g_plugins[i].tick(now, g_base);
    }
}
