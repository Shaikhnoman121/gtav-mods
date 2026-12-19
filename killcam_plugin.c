// killcam_plugin.c - Full Cinematic Camera Zoom Kill Cam + Ragdoll Crash Cam (Verified libgtav.so Offsets)
#include "core.h"

// Verified camera & detection offsets from libgtav.so symbol table
#define N_RENDER_SCRIPT_CAMS                   0x1572260
#define N_CREATE_CAM                           0x1572350
#define N_DESTROY_CAM                          0x15726b8
#define N_DOES_CAM_EXIST                       0x15728f4
#define N_SET_CAM_ACTIVE                       0x1572938
#define N_SET_CAM_COORD                        0x1573100
#define N_SET_CAM_FOV                          0x1573218
#define N_POINT_CAM_AT_ENTITY                  0x1574910
#define N_SET_WIDESCREEN_BORDERS               0x1577178
#define N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY    0x159f414
#define N_IS_PED_RAGDOLL                       0x17003e0
#define N_GET_ENTITY_PLAYER_IS_FREE_AIMING_AT  0x172023c

// Standalone .so plugin invoker state (matches core.h)
struct Info g_I;
u64 g_P[24];
u64 g_R[8];
u64 g_base = 0;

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
static int g_widescreen_on = 1;
static float g_slowmo_scale = 0.25f;
static float g_zoom_start_fov = 48.0f;
static float g_zoom_end_fov = 23.0f;
static float g_cam_dist = 2.6f;
static int g_kill_dur_ms = 1900;
static int g_crash_dur_ms = 2100;

// Runtime State
static int g_cam_active = 0;
static int g_cam_handle = 0;
static int g_cam_start_time = 0;
static int g_cam_end_time = 0;
static int g_cooldown_until = 0;
static int g_target_ent = 0;
static int g_cam_side = 1;

// Target tracking (aimed ped + recently injured peds)
#define MAX_TRACKED 24
static int g_tracked_peds[MAX_TRACKED];
static int g_tracked_count = 0;
static int g_last_killed_ped = 0;

// Crash tracking
static int g_was_in_veh = 0;
static float g_last_veh_speed = 0.0f;

static float dist3(V3 a, V3 b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return __builtin_sqrtf(dx * dx + dy * dy + dz * dz);
}

static void add_tracked_ped(int ped, int player) {
    if (!ped || ped == player || ped == g_last_killed_ped) return;
    for (int i = 0; i < g_tracked_count; i++) {
        if (g_tracked_peds[i] == ped) return;
    }
    if (g_tracked_count < MAX_TRACKED) {
        g_tracked_peds[g_tracked_count++] = ped;
    } else {
        for (int i = 1; i < MAX_TRACKED; i++) g_tracked_peds[i - 1] = g_tracked_peds[i];
        g_tracked_peds[MAX_TRACKED - 1] = ped;
    }
}

static void stop_cinematic_cam(void) {
    if (g_widescreen_on) {
        N1(N_SET_WIDESCREEN_BORDERS, 0);
    }
    // RENDER_SCRIPT_CAMS(render=0, ease=1, easeTime=350, p3=1, p4=0)
    pi(0, 0); pi(1, 1); pi(2, 350); pi(3, 1); pi(4, 0);
    callN(N_RENDER_SCRIPT_CAMS, 5);

    if (g_cam_handle && N1(N_DOES_CAM_EXIST, g_cam_handle)) {
        N2(N_SET_CAM_ACTIVE, g_cam_handle, 0);
        N2(N_DESTROY_CAM, g_cam_handle, 0);
    }
    g_cam_handle = 0;
    g_cam_active = 0;
    g_target_ent = 0;

    pf(0, 1.0f);
    callN(N_SET_TIME_SCALE, 1);
}

static void update_cinematic_cam(int now) {
    if (!g_target_ent || !N1(N_DOES_ENTITY_EXIST, g_target_ent)) {
        stop_cinematic_cam();
        return;
    }

    float dur = (float)(g_cam_end_time - g_cam_start_time);
    float t = dur > 1.0f ? (float)(now - g_cam_start_time) / dur : 1.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;

    // Smooth ease-out zoom progress
    float ease = 1.0f - (1.0f - t) * (1.0f - t);
    float cur_fov = g_zoom_start_fov + (g_zoom_end_fov - g_zoom_start_fov) * ease;
    float cur_dist = g_cam_dist * (1.15f - 0.35f * ease);

    // Position camera slightly in front & to the side of the target, moving closer
    float off_x = (float)g_cam_side * (0.65f * cur_dist);
    float off_y = 0.85f * cur_dist;
    float off_z = 0.55f - 0.15f * ease;

    pi(0, g_target_ent); pf(1, off_x); pf(2, off_y); pf(3, off_z);
    callN(N_GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS, 4);
    V3 cam_pos = rv();

    if (g_cam_handle && N1(N_DOES_CAM_EXIST, g_cam_handle)) {
        pi(0, g_cam_handle); pf(1, cam_pos.x); pf(2, cam_pos.y); pf(3, cam_pos.z);
        callN(N_SET_CAM_COORD, 4);

        pi(0, g_cam_handle); pf(1, cur_fov);
        callN(N_SET_CAM_FOV, 2);

        pi(0, g_cam_handle); pi(1, g_target_ent); pf(2, 0.0f); pf(3, 0.0f); pf(4, 0.25f); pi(5, 1);
        callN(N_POINT_CAM_AT_ENTITY, 6);
    }
}

static void start_cinematic_cam(int target_ent, int now, int dur_ms) {
    if (!target_ent || !N1(N_DOES_ENTITY_EXIST, target_ent)) return;

    // Clean up any leftover camera first
    if (g_cam_handle && N1(N_DOES_CAM_EXIST, g_cam_handle)) {
        N2(N_DESTROY_CAM, g_cam_handle, 0);
    }

    // CREATE_CAM("DEFAULT_SCRIPTED_CAMERA", 1)
    pp(0, "DEFAULT_SCRIPTED_CAMERA"); pi(1, 1);
    callN(N_CREATE_CAM, 2);
    g_cam_handle = ri();
    if (!g_cam_handle) return;

    g_cam_active = 1;
    g_cam_start_time = now;
    g_cam_end_time = now + dur_ms;
    g_cooldown_until = now + dur_ms + 2000;
    g_target_ent = target_ent;
    g_cam_side = (now & 1) ? 1 : -1;

    // Slow motion + Widescreen borders
    pf(0, g_slowmo_scale);
    callN(N_SET_TIME_SCALE, 1);

    if (g_widescreen_on) {
        N1(N_SET_WIDESCREEN_BORDERS, 1);
    }

    // Initial position + point + activate
    update_cinematic_cam(now);
    N2(N_SET_CAM_ACTIVE, g_cam_handle, 1);

    // RENDER_SCRIPT_CAMS(render=1, ease=1, easeTime=220, p3=1, p4=0)
    pi(0, 1); pi(1, 1); pi(2, 220); pi(3, 1); pi(4, 0);
    callN(N_RENDER_SCRIPT_CAMS, 5);
}

static int find_player_kill(int player) {
    // 1. Track whichever entity player is currently free-aiming at
    u64 aimed_out = 0;
    pi(0, N0(N_PLAYER_ID)); pp(1, &aimed_out);
    callN(N_GET_ENTITY_PLAYER_IS_FREE_AIMING_AT, 2);
    if (ri()) {
        int aimed = (int)(u32)aimed_out;
        if (aimed && aimed != player && N1(N_DOES_ENTITY_EXIST, aimed)) {
            u32 mdl = (u32)N1(N_GET_ENTITY_MODEL, aimed);
            if (mdl && N1(N_IS_MODEL_A_PED, (int)mdl)) {
                add_tracked_ped(aimed, player);
            }
        }
    }

    // 2. If shooting, also track peds near bullet impact point
    u64 out_pos[3] = {0, 0, 0};
    pi(0, player); pp(1, out_pos);
    callN(N_GET_PED_LAST_WEAPON_IMPACT_COORD, 2);
    if (ri()) {
        union { u32 u; float f; } cx, cy, cz;
        cx.u = (u32)out_pos[0]; cy.u = (u32)out_pos[1]; cz.u = (u32)out_pos[2];
        V3 impact = { cx.f, cy.f, cz.f };

        for (int idx = 1; idx < 256; idx++) {
            for (int salt = 1; salt <= 16; salt++) {
                int ent = (idx << 8) | salt;
                if (ent == player || ent == g_last_killed_ped) continue;
                if (!N1(N_DOES_ENTITY_EXIST, ent)) continue;
                u32 mdl = (u32)N1(N_GET_ENTITY_MODEL, ent);
                if (!mdl || !N1(N_IS_MODEL_A_PED, (int)mdl)) continue;

                pi(0, ent); pi(1, 1); callN(N_GET_ENTITY_COORDS, 2);
                if (dist3(rv(), impact) <= 3.5f) {
                    add_tracked_ped(ent, player);
                }
            }
        }
    }

    // 3. Check tracked peds: only trigger if dead AND damaged by player!
    for (int i = 0; i < g_tracked_count; i++) {
        int ped = g_tracked_peds[i];
        if (!ped || ped == player || ped == g_last_killed_ped) continue;
        if (!N1(N_DOES_ENTITY_EXIST, ped)) {
            g_tracked_peds[i] = 0;
            continue;
        }
        int dead = N2(N_IS_ENTITY_DEAD, ped, 0) || N1(N_GET_ENTITY_HEALTH, ped) <= 0;
        if (dead) {
            // HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(ped, player, 1)
            if (N3(N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY, ped, player, 1)) {
                g_last_killed_ped = ped;
                g_tracked_peds[i] = 0;
                return ped;
            }
            g_tracked_peds[i] = 0;
        }
    }
    return 0;
}

void plugin_init(u64 base, struct PluginHost *host) {
    g_base = base;
    H = host;
}

void plugin_tick(int now, u64 base) {
    g_base = base;
    int player = N0(N_PLAYER_PED_ID);
    if (!player) return;

    // Active cinematic camera update
    if (g_cam_active) {
        if (now >= g_cam_end_time || N2(N_IS_ENTITY_DEAD, player, 0)) {
            stop_cinematic_cam();
        } else {
            update_cinematic_cam(now);
        }
        return;
    }

    if (now < g_cooldown_until) return;

    // 1. KILL CAM (Cinematic Zoom on Killed Target)
    if (g_killcam_on) {
        int killed = find_player_kill(player);
        if (killed) {
            start_cinematic_cam(killed, now, g_kill_dur_ms);
            return;
        }
    }

    // 2. CRASH CAM (Ragdoll Eject / Severe High-Speed Crash)
    if (g_crashcam_on) {
        int in_veh = N2(N_IS_PED_IN_ANY_VEHICLE, player, 0);
        if (in_veh) {
            int veh = N2(N_GET_VEHICLE_PED_IS_IN, player, 0);
            if (veh) {
                float spd = N1f(N_GET_ENTITY_SPEED, veh);
                // Severe high-speed crash (> 95 km/h sudden wall impact)
                if (g_last_veh_speed > 26.5f && (g_last_veh_speed - spd) > 18.0f) {
                    g_last_veh_speed = spd;
                    start_cinematic_cam(veh, now, g_crash_dur_ms);
                    return;
                }
                g_last_veh_speed = spd;
            }
            g_was_in_veh = 1;
        } else {
            // Ejected from bike/car at speed OR ragdolling right after exiting fast vehicle
            int ragdoll = N1(N_IS_PED_RAGDOLL, player);
            if (g_was_in_veh && (g_last_veh_speed > 13.0f || ragdoll)) {
                g_was_in_veh = 0;
                g_last_veh_speed = 0.0f;
                start_cinematic_cam(player, now, g_crash_dur_ms);
                return;
            }
            g_was_in_veh = 0;
            g_last_veh_speed = 0.0f;
        }
    }
}

void plugin_menu(void) {
    if (!H) return;
    if (H->m_toggle("Kill Cam (Cinematic Zoom)", g_killcam_on)) g_killcam_on = !g_killcam_on;
    if (H->m_toggle("Widescreen Black Bars", g_widescreen_on)) g_widescreen_on = !g_widescreen_on;
    H->m_float("Slow-Mo Speed", &g_slowmo_scale, 0.10f, 0.60f, 0.05f, 2);
    H->m_float("Zoom Start FOV", &g_zoom_start_fov, 35.0f, 65.0f, 1.0f, 0);
    H->m_float("Zoom End FOV", &g_zoom_end_fov, 15.0f, 40.0f, 1.0f, 0);
    H->m_float("Camera Distance", &g_cam_dist, 1.5f, 5.0f, 0.2f, 1);
    H->m_int("Kill Cam Duration (ms)", &g_kill_dur_ms, 800, 4000, 200);
    H->m_break("Crash Cam");
    if (H->m_toggle("Crash Cam (Ragdoll / Heavy)", g_crashcam_on)) g_crashcam_on = !g_crashcam_on;
    H->m_int("Crash Duration (ms)", &g_crash_dur_ms, 800, 5000, 200);
}
