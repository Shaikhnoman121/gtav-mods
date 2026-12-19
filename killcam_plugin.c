// killcam_plugin.c - Authentic GTA V Kill Cam (Target Zoom) & Crash Cam (Ragdoll Eject)
#include "core.h"

struct PluginHost {
    void (*m_title)(const char *);
    int (*m_opt)(const char *);
    int (*m_toggle)(const char *, int);
    int (*m_float)(const char *, float *, float, float, float, int);
    int (*m_int)(const char *, int *, int, int, int);
    void (*m_break)(const char *);
    void (*notify)(const char *, ...);
};

static struct PluginHost *H = 0;

// Menu Settings
static int g_killcam_on = 1;
static int g_crashcam_on = 1;
static float g_slowmo_scale = 0.25f;
static int g_kill_dur_ms = 1800;
static int g_crash_dur_ms = 2200;
static float g_cam_dist = 2.4f;

// Runtime State
static int g_cam_active = 0;
static int g_cam_end_time = 0;
static int g_cooldown_until = 0;
static int g_script_cam = 0;
static int g_tracked_ped = 0;
static int g_last_killed_ped = 0;
static int g_was_in_veh = 0;
static float g_last_veh_speed = 0.0f;

// GTA V Native Hashes
#define N_PLAYER_PED_ID                      0xD80958FC74E988A6ULL
#define N_PLAYER_ID                          0x4F8644AF03D0E0D6ULL
#define N_GET_ENTITY_PLAYER_IS_FREE_AIMING_AT 0x2975C866E6713290ULL
#define N_IS_ENTITY_A_PED                    0x524AC5ECEA15343EULL
#define N_IS_ENTITY_DEAD                     0x5F9532F3B5CC2551ULL
#define N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY  0xC86D67D52A707CF8ULL
#define N_GET_ENTITY_COORDS                  0x3FEF770D40960D5AULL
#define N_GET_OFFSET_FROM_ENTITY_IN_WORLD    0x1899F328B0E12848ULL
#define N_GET_ENTITY_SPEED                   0xD5037BA82E12416FULL
#define N_IS_PED_SHOOTING                    0x34616828CD07F1A1ULL
#define N_IS_PED_RAGDOLL                     0x47E4E977581C5B55ULL
#define N_IS_PED_IN_ANY_VEHICLE              0x997ABD671D25CA0BULL
#define N_GET_VEHICLE_PED_IS_IN              0x9A9112A0FE9A4713ULL
#define N_SET_TIME_SCALE                     0x1D408577D440E81EULL
#define N_CREATE_CAM                         0xC3981DCE61D9E13FULL
#define N_SET_CAM_COORD                      0x4D41783FB745E42EULL
#define N_POINT_CAM_AT_ENTITY                0x5640BFF86B16E8DCULL
#define N_SET_CAM_FOV                        0xB13C14F66A00D047ULL
#define N_SET_CAM_ACTIVE                     0x026FB97D0A425F84ULL
#define N_RENDER_SCRIPT_CAMS                 0x07E5B515DB0636FCULL
#define N_DESTROY_CAM                        0x865908C81A2C22E9ULL
#define N_DOES_CAM_EXIST                     0xA7A932170592B50EULL
#define N_GET_CLOSEST_PED                    0xC33AB876A77F8164ULL

static void stop_cinematic_cam(void) {
    nv_call(N_SET_TIME_SCALE, f2u(1.0f));
    if (g_script_cam && nv_call(N_DOES_CAM_EXIST, (u64)g_script_cam)) {
        nv_call(N_RENDER_SCRIPT_CAMS, 0, 1, 350, 1, 0);
        nv_call(N_SET_CAM_ACTIVE, (u64)g_script_cam, 0);
        nv_call(N_DESTROY_CAM, (u64)g_script_cam, 0);
    }
    g_script_cam = 0;
    g_cam_active = 0;
}

static void start_cinematic_cam(int target_ent, int now, int duration_ms, float side_off, float fwd_off, float up_off) {
    if (!target_ent) return;
    stop_cinematic_cam();

    static const char cam_type[] = "DEFAULT_SCRIPTED_CAMERA";
    int cam = (int)nv_call(N_CREATE_CAM, (u64)(uintptr_t)cam_type, 1);
    if (!cam) return;

    v3 cam_pos = nv_call_v3(N_GET_OFFSET_FROM_ENTITY_IN_WORLD, (u64)target_ent, f2u(side_off), f2u(fwd_off), f2u(up_off));
    nv_call(N_SET_CAM_COORD, (u64)cam, f2u(cam_pos.x), f2u(cam_pos.y), f2u(cam_pos.z));
    nv_call(N_POINT_CAM_AT_ENTITY, (u64)cam, (u64)target_ent, f2u(0.0f), f2u(0.0f), f2u(0.25f), 1);
    nv_call(N_SET_CAM_FOV, (u64)cam, f2u(36.0f));
    nv_call(N_SET_CAM_ACTIVE, (u64)cam, 1);
    nv_call(N_RENDER_SCRIPT_CAMS, 1, 1, 180, 1, 0);
    nv_call(N_SET_TIME_SCALE, f2u(g_slowmo_scale));

    g_script_cam = cam;
    g_cam_active = 1;
    g_cam_end_time = now + duration_ms;
    g_cooldown_until = now + duration_ms + 2500;
}

void plugin_init(u64 base, struct PluginHost *host) {
    g_base = base;
    H = host;
}

void plugin_tick(int now, u64 base) {
    g_base = base;
    int player = (int)nv_call(N_PLAYER_PED_ID);
    if (!player) return;

    if (g_cam_active) {
        if (now >= g_cam_end_time || nv_call(N_IS_ENTITY_DEAD, (u64)player, 0)) {
            stop_cinematic_cam();
        }
        return;
    }

    if (now < g_cooldown_until) return;

    // 1. KILL CAM: Sirf tab jab targeted NPC aapki goli se sach mein MARE
    if (g_killcam_on) {
        int aimed_ent = 0;
        int pid = (int)nv_call(N_PLAYER_ID);
        if (nv_call(N_GET_ENTITY_PLAYER_IS_FREE_AIMING_AT, (u64)pid, (u64)(uintptr_t)&aimed_ent)) {
            if (aimed_ent && nv_call(N_IS_ENTITY_A_PED, (u64)aimed_ent) && !nv_call(N_IS_ENTITY_DEAD, (u64)aimed_ent, 0)) {
                g_tracked_ped = aimed_ent;
            }
        }

        if (nv_call(N_IS_PED_SHOOTING, (u64)player)) {
            v3 ppos = nv_call_v3(N_GET_ENTITY_COORDS, (u64)player, 1);
            int near_ped = 0;
            if (nv_call(N_GET_CLOSEST_PED, f2u(ppos.x), f2u(ppos.y), f2u(ppos.z), f2u(65.0f), 1, 1, (u64)(uintptr_t)&near_ped, 0, 1, -1)) {
                if (near_ped && near_ped != player && nv_call(N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY, (u64)near_ped, (u64)player, 1)) {
                    g_tracked_ped = near_ped;
                }
            }
        }

        if (g_tracked_ped && g_tracked_ped != g_last_killed_ped) {
            if (nv_call(N_IS_ENTITY_DEAD, (u64)g_tracked_ped, 0) &&
                nv_call(N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY, (u64)g_tracked_ped, (u64)player, 1)) {
                g_last_killed_ped = g_tracked_ped;
                g_tracked_ped = 0;
                start_cinematic_cam(g_last_killed_ped, now, g_kill_dur_ms, 0.85f, g_cam_dist, 0.65f);
                return;
            }
        }
    }

    // 2. CRASH CAM: Sirf jab high-speed crash ke baad player windshield se gir kar RAGDOLL ho
    if (g_crashcam_on) {
        int in_veh = (int)nv_call(N_IS_PED_IN_ANY_VEHICLE, (u64)player, 0);
        if (in_veh) {
            int veh = (int)nv_call(N_GET_VEHICLE_PED_IS_IN, (u64)player, 0);
            if (veh) {
                g_last_veh_speed = u2f(nv_call(N_GET_ENTITY_SPEED, (u64)veh));
            }
            g_was_in_veh = 1;
        } else {
            if (g_was_in_veh && g_last_veh_speed > 14.0f && nv_call(N_IS_PED_RAGDOLL, (u64)player)) {
                g_was_in_veh = 0;
                g_last_veh_speed = 0.0f;
                start_cinematic_cam(player, now, g_crash_dur_ms, 1.4f, 2.8f, 0.8f);
                return;
            }
            if (!nv_call(N_IS_PED_RAGDOLL, (u64)player)) {
                g_was_in_veh = 0;
                g_last_veh_speed = 0.0f;
            }
        }
    }
}

void plugin_menu(void) {
    if (!H) return;
    if (H->m_toggle("Kill Cam (Target Zoom)", g_killcam_on)) g_killcam_on = !g_killcam_on;
    H->m_float("Slow-Mo Speed", &g_slowmo_scale, 0.10f, 0.60f, 0.05f, 2);
    H->m_int("Kill Cam Duration (ms)", &g_kill_dur_ms, 600, 4000, 200);
    H->m_float("Zoom Distance", &g_cam_dist, 1.2f, 5.0f, 0.2f, 1);
    H->m_break("Crash Cam");
    if (H->m_toggle("Crash Cam (Ragdoll Eject)", g_crashcam_on)) g_crashcam_on = !g_crashcam_on;
    H->m_int("Crash Duration (ms)", &g_crash_dur_ms, 800, 5000, 200);
}
