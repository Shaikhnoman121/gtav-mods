// killcam_plugin.c - Standalone .so plugin for StefanT GTA V Android
#include "core.h"

struct Info g_I;
u64 g_P[24];
u64 g_R[8];
u64 g_base;

// Menyoo UI bridge pointers (passed by plugin loader)
struct PluginHost {
    void (*m_title)(const char *);
    int (*m_opt)(const char *);
    int (*m_toggle)(const char *, int);
    int (*m_float)(const char *, float *, float, float, float, int);
    int (*m_int)(const char *, int *, int, int, int);
    void (*m_break)(const char *);
    void (*notify)(const char *, ...);
};
static struct PluginHost *host;

static int kc_enabled = 1, cc_enabled = 1;
static float kc_timescale = 0.25f, cc_min_drop = 14.0f;
static int kc_duration = 1600, kc_cooldown = 3500;
static int kc_active = 0, kc_end_time = 0, kc_next_allowed = 0, kc_was_shooting = 0;
static float cc_last_speed = 0.0f;
static int cc_active = 0, cc_end_time = 0;

__attribute__((visibility("default"))) void plugin_init(u64 gamebase, struct PluginHost *h) {
    g_base = gamebase;
    host = h;
}

__attribute__((visibility("default"))) void plugin_menu(void) {
    if (!host) return;
    host->m_title("Kill & Crash Cam (.so)");
    if (host->m_toggle("Kill Cam (Slow-Mo)", kc_enabled)) {
        kc_enabled = !kc_enabled;
        if (!kc_enabled && kc_active) { kc_active = 0; pf(0, 1.0f); callN(N_SET_TIME_SCALE, 1); }
    }
    host->m_float("Slow-Mo Speed", &kc_timescale, 0.10f, 0.80f, 0.05f, 2);
    host->m_int("Duration (ms)", &kc_duration, 500, 4000, 250);
    host->m_int("Cooldown (ms)", &kc_cooldown, 1000, 10000, 500);
    host->m_break("Crash Cam");
    if (host->m_toggle("Crash Cam", cc_enabled)) {
        cc_enabled = !cc_enabled;
        if (!cc_enabled && cc_active) { cc_active = 0; pf(0, 1.0f); callN(N_SET_TIME_SCALE, 1); }
    }
    host->m_float("Crash Sensitivity", &cc_min_drop, 8.0f, 30.0f, 1.0f, 0);
}

__attribute__((visibility("default"))) void plugin_tick(int now, u64 gamebase) {
    g_base = gamebase;
    if (kc_active) {
        if (now >= kc_end_time) { kc_active = 0; pf(0, 1.0f); callN(N_SET_TIME_SCALE, 1); }
        else { pf(0, kc_timescale); callN(N_SET_TIME_SCALE, 1); }
        return;
    }
    if (cc_active) {
        if (now >= cc_end_time) { cc_active = 0; pf(0, 1.0f); callN(N_SET_TIME_SCALE, 1); }
        else { pf(0, 0.30f); callN(N_SET_TIME_SCALE, 1); }
        return;
    }
    int ped = N0(N_PLAYER_PED_ID);
    if (!ped) return;

    // Crash Cam
    int veh = N2(N_IS_PED_IN_ANY_VEHICLE, ped, 0) ? N2(N_GET_VEHICLE_PED_IS_IN, ped, 0) : 0;
    if (cc_enabled && veh) {
        float spd = N1f(N_GET_ENTITY_SPEED, veh);
        if (cc_last_speed > 20.0f && (cc_last_speed - spd) >= cc_min_drop) {
            cc_last_speed = 0.0f; cc_active = 1; cc_end_time = now + 1500;
            pf(0, 0.30f); callN(N_SET_TIME_SCALE, 1);
            return;
        }
        cc_last_speed = spd;
    } else cc_last_speed = 0.0f;

    // Kill Cam
    if (!kc_enabled || now < kc_next_allowed) return;
    if (N1(N_IS_PED_SHOOTING, ped)) kc_was_shooting = now;
    if (now - kc_was_shooting < 400) {
        u64 out_v[3] = {0, 0, 0};
        pi(0, ped); pp(1, &out_v[0]); callN(N_GET_PED_LAST_WEAPON_IMPACT_COORD, 2);
        if (ri()) {
            kc_was_shooting = 0; kc_active = 1;
            kc_end_time = now + kc_duration;
            kc_next_allowed = now + kc_duration + kc_cooldown;
            pf(0, kc_timescale); callN(N_SET_TIME_SCALE, 1);
        }
    }
}
