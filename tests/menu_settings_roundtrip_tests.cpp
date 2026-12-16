// This exercises persistence, not the effect of a setting in a running game.
// Change every direct player-menu member, save through the production writer,
// reload from disk and reselect the profile. Never accept an unchanged default
// as evidence that serialization works.
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <memory>
#include <type_traits>
#include "../src/common/config.h"
#include "../src/common/eye_brightness.h"

static_assert(EyeResolveBrightness(GameTitle::HaloCE,1.5f)==1.5f);
static_assert(EyeResolveBrightness(GameTitle::Halo2,.5f)==.5f);
static_assert(EyeResolveBrightness(GameTitle::Halo4,2.f)==2.f);
static_assert(EyeResolveBrightness(GameTitle::Halo3,1.5f)==1.f);
static_assert(EyeResolveBrightness(GameTitle::Halo3ODST,1.5f)==1.f);
static_assert(EyeResolveBrightness(GameTitle::HaloReach,1.5f)==1.f);
static_assert(EyeResolveBrightness(GameTitle::Halo4,-1.f)==1.f);
static_assert(EyeResolveBrightness(GameTitle::None,1.5f)==1.f);

void Logf(const char*, ...) {}

namespace {
template<class T> void Change(T& value)
{
    if constexpr (std::is_array_v<T>) {
        for (auto& element : value) Change(element);
    } else if constexpr (std::is_same_v<T, bool>) value = !value;
    else if constexpr (std::is_same_v<T, char> || std::is_same_v<T, ConfigVehicleModelTrim>) {
        // The preset name and model-specific seats are populated below.
    } else if constexpr (std::is_integral_v<T>) value = value ? 0 : 1;
    else if constexpr (std::is_floating_point_v<T>) value += 0.1f;
    else value = {}; // Clear the default control mappings.
}

template<class T> bool Matches(const T& a, const T& b)
{
    if constexpr (std::is_array_v<T>) {
        for (size_t i=0; i<sizeof(a)/sizeof(a[0]); ++i)
            if (!Matches(a[i],b[i])) return false;
        return true;
    } else if constexpr (std::is_floating_point_v<T>) {
        return std::fabs(a-b)<0.0051f; // Settings written to hundredths.
    } else if constexpr (std::is_same_v<T, ConfigVehicleModelTrim>) {
        return a.title==b.title && a.identity==b.identity && a.seat==b.seat &&
               Matches(a.value,b.value) && Matches(a.set,b.set);
    } else return a==b;
}

void Populate()
{
#define CHECK_SETTING(member) Change(g_config.member);
#include "menu_fields.inc"
#undef CHECK_SETTING
    // Stay inside slider limits and use whole units for whole-degree settings.
    strcpy_s(g_config.input_preset,"Round trip");
    g_config.crosshair_distance_m=34;
    g_config.halo3_armor_up_cm=20;
    g_config.halo3_gun_leg_speed=93;
    g_config.halo3_gun_leg_deadzone_deg=6;
    g_config.halo3_gun_armor_speed=58;
    g_config.halo3_gun_armor_deadzone_deg=4;
    g_config.halo3_leg_speed=39;
    g_config.halo3_leg_deadzone_deg=42;
    g_config.halo3_armor_speed=88;
    g_config.halo3_armor_deadzone_deg=0;
    g_config.draw_distance=.8f;
    g_config.reclaimer_talk_key='N';
    g_config.spectator_fps=60;
    g_config.sword_swing_ms=420;
    g_config.halo3_chest_forward_cm=15;
    g_config.desktop_capture_hud_scale=300;
    g_config.desktop_capture_visor_scale=275;
    g_config.desktop_capture_border_widgets[0]=4321;
    g_config.visor_border_widgets[0]=1234;
    g_config.visor_hud_scale[5]=173;
    g_config.visor_hud_x[Config::visorRegionCount-1]=-31;
    g_config.desktop_capture_hud_region_scale[3]=250;
    g_config.reclaimer_mouth_radius=.145f;
    g_config.hook_cost_frames=251; // The loader clamps nonzero intervals to at least eight frames.
    g_config.openxr_resolution_trim=.9f;
    g_config.reticle_max_dist_m=42;
    g_config.scope_zoom=17;
    g_config.vehicle_aim_reject_metres=16;
    g_config.turn_snap_deg=40;
    g_config.turn_smooth_deg_s=160;
    g_config.player_tags_max_distance_m=75;
    g_config.physical_running_speed=.7f;
    g_config.vehicle_wheel_max_deg=95;
    g_config.vehicle_wheel_deadzone_deg=7;
    // Test explicit overrides on all seats, including those with shipped defaults.
    for (auto& universal : g_config.reach_vehicle_cam_use_universal) universal=false;
    const auto enable=[](auto& flags) { for (auto& flag : flags) flag=true; };
    enable(g_config.vehicle_cam_forward_set);
    enable(g_config.vehicle_cam_up_set);
    enable(g_config.vehicle_cam_right_set);
    enable(g_config.odst_vehicle_cam_forward_set);
    enable(g_config.odst_vehicle_cam_up_set);
    enable(g_config.odst_vehicle_cam_right_set);
    enable(g_config.reach_vehicle_cam_forward_set);
    enable(g_config.reach_vehicle_cam_up_set);
    enable(g_config.reach_vehicle_cam_right_set);
    const int slot=ConfigEnsureVehicleModelTrim(g_config,GameTitle::Halo4,0x12345678,0);
    if (slot>=0) {
        g_config.vehicle_model_trims[slot].value[1]=.21f;
        g_config.vehicle_model_trims[slot].set[1]=true;
    }
}
}

int main()
{
    wchar_t folder[MAX_PATH]{}, path[MAX_PATH]{};
    if (!GetTempPathW(MAX_PATH,folder)) return 2;
    swprintf_s(path,L"%shalomccvr-menu-settings-%lu.cfg",folder,GetCurrentProcessId());
    int failed=0;
    for (int run=0;run<=kTitleProfileCount;++run) {
        const bool reclaimer=run==kTitleProfileCount;
        g_hostIsProjectReclaimer=g_hostOwnsRenderSize=reclaimer;
        const int profile=reclaimer ? 0 : run;
        const char* name=reclaimer ? "Project Reclaimer" : Config_TitleProfileName(profile);
        DeleteFileW(path);
        ConfigLoad(path);
        Config_ApplyTitleProfile(profile);
        const auto defaults=std::make_unique<Config>(g_config);
        Populate();
        ConfigSave();
        const auto saved=std::make_unique<Config>(g_config);
        ConfigLoad(path);
        Config_ApplyTitleProfile(profile);
        DeleteFileW(path);
        unsigned tested=0;
#define CHECK_SETTING(member) do { \
    ++tested; \
    if (Matches(defaults->member,saved->member)) { \
        std::printf("%s: need nondefault fixture for %s\n",name,#member); ++failed; \
    } else if (!Matches(saved->member,g_config.member)) { \
        std::printf("%s: %s changed on reload\n",name,#member); ++failed; \
    } \
} while (false);
#include "menu_fields.inc"
#undef CHECK_SETTING
        std::printf("%s: checked %u settings\n",name,tested);
    }
    return failed ? 1 : 0;
}
