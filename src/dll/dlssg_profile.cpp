#include "dlssg_profile.h"
#include "../common/log.h"
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <nvapi.h>
#include <NvApiDriverSettings.h>

namespace dlssg_profile
{
namespace
{
    constexpr NvU32 enableId = NGX_DLSS_FG_OVERRIDE_ID;
    constexpr NvU32 presetId = NGX_DLSS_FG_OVERRIDE_RENDER_PRESET_SELECTION_ID;
    static_assert(NGX_DLSS_FG_OVERRIDE_ON == 1);
    static_assert(NGX_DLSS_FG_OVERRIDE_RENDER_PRESET_SELECTION_RENDER_PRESET_A == int(A));
    static_assert(NGX_DLSS_FG_OVERRIDE_RENDER_PRESET_SELECTION_RENDER_PRESET_B == int(B));
    static_assert(sizeof(wchar_t) == sizeof(NvU16));

    struct Driver
    {
        NvAPI_Status status = NvAPI_Initialize();
        ~Driver() { if (status == NVAPI_OK) NvAPI_Unload(); }
    };

    struct Session
    {
        NvDRSSessionHandle db = nullptr;
        NvDRSProfileHandle handle = nullptr;
        Result out{};
        wchar_t path[NVAPI_UNICODE_STRING_MAX]{};

        ~Session() { if (db) NvAPI_DRS_DestroySession(db); }

        bool check(NvAPI_Status status, const char* action)
        {
            if (status == NVAPI_OK)
                return true;
            NvAPI_ShortString reason{};
            NvAPI_GetErrorMessage(status, reason);
            snprintf(out.message, sizeof(out.message), "%s failed (%d). %s",
                     action, int(status), reason);
            return false;
        }

        bool fail(const char* message)
        {
            snprintf(out.message, sizeof(out.message), "%s", message);
            return false;
        }

        bool readValue(NvU32 key, Value& value)
        {
            NVDRS_SETTING setting{};
            setting.version = NVDRS_SETTING_VER;
            const auto status = NvAPI_DRS_GetSetting(db, handle, key, &setting);
            if (status == NVAPI_SETTING_NOT_FOUND)
                return true;
            if (!check(status, "Reading DLSS-G settings"))
                return false;
            if (setting.settingType != NVDRS_DWORD_TYPE)
                return fail("Driver returned an unsupported DLSS-G setting type.");
            value = {setting.u32CurrentValue,
                setting.settingLocation == NVDRS_CURRENT_PROFILE_LOCATION &&
                !setting.isCurrentPredefined};
            return true;
        }

        bool open(bool create)
        {
            const auto length = GetModuleFileNameW(nullptr, path, NVAPI_UNICODE_STRING_MAX);
            if (!length || length >= NVAPI_UNICODE_STRING_MAX)
                return fail("Cannot identify the running game.");
            if (!check(NvAPI_DRS_CreateSession(&db), "Opening NVIDIA settings") ||
                !check(NvAPI_DRS_LoadSettings(db), "Loading NVIDIA settings"))
                return false;
            NVDRS_APPLICATION app{};
            app.version = NVDRS_APPLICATION_VER;
            NVDRS_PROFILE info{};
            info.version = NVDRS_PROFILE_VER;
            const auto status = NvAPI_DRS_FindApplicationByName(db,
                reinterpret_cast<NvU16*>(path), &handle, &app);
            if (status == NVAPI_EXECUTABLE_NOT_FOUND)
            {
                // Reclaimer's versioned binaries often have no existing profile.
                const auto slash = wcsrchr(path, L'\\');
                if (!slash || !slash[1] || wcslen(slash + 1) + 9 >= NVAPI_UNICODE_STRING_MAX ||
                    swprintf_s(reinterpret_cast<wchar_t*>(info.profileName),
                        NVAPI_UNICODE_STRING_MAX, L"MCCVR - %ls", slash + 1) < 0)
                    return fail("Cannot build a profile name for this game.");
                if (create)
                {
                    app = {};
                    app.version = NVDRS_APPLICATION_VER;
                    wcscpy_s(reinterpret_cast<wchar_t*>(app.appName),
                             NVAPI_UNICODE_STRING_MAX, slash + 1);
                    if (!check(NvAPI_DRS_CreateProfile(db, &info, &handle), "Creating profile") ||
                        !check(NvAPI_DRS_CreateApplication(db, handle, &app), "Adding game"))
                        return false;
                }
            }
            else
            {
                if (!check(status, "Finding game profile") ||
                    !check(NvAPI_DRS_GetProfileInfo(db, handle, &info), "Reading game profile"))
                    return false;
                if (!info.numOfApps)
                    return fail("No application-specific profile found.");
                out.profile.apps = info.numOfApps;
            }
            if (!WideCharToMultiByte(CP_UTF8, 0, reinterpret_cast<wchar_t*>(info.profileName),
                -1, out.profile.name, sizeof(out.profile.name), nullptr, nullptr))
                return fail("Unable to display the game profile name.");
            if (status == NVAPI_EXECUTABLE_NOT_FOUND && !create)
                return true;

            NvDRSProfileHandle base = nullptr, global = nullptr;
            if (!check(NvAPI_DRS_GetBaseProfile(db, &base), "Checking base profile") ||
                !check(NvAPI_DRS_GetCurrentGlobalProfile(db, &global), "Checking global profile"))
                return false;
            if (!handle || handle == NVAPI_DRS_GLOBAL_PROFILE || handle == base || handle == global)
                return fail("The global NVIDIA profile cannot be edited here.");
            return status == NVAPI_EXECUTABLE_NOT_FOUND ||
                (readValue(enableId, out.profile.enabled) && readValue(presetId, out.profile.model));
        }

        bool set(NvU32 key, Value current, unsigned data)
        {
            if (!data)
                return !current.local || check(NvAPI_DRS_RestoreProfileDefaultSetting(
                    db, handle, key), "Restoring DLSS-G default");
            NVDRS_SETTING setting{};
            setting.version = NVDRS_SETTING_VER;
            setting.settingId = key;
            setting.settingType = NVDRS_DWORD_TYPE;
            setting.u32CurrentValue = data;
            return check(NvAPI_DRS_SetSetting(db, handle, &setting), "Setting DLSS-G preset");
        }
    };

    Result Run(int request, const Profile& previous)
    {
        Driver driver;
        Session session;
        if (!session.check(driver.status, "NVIDIA driver initialization") ||
            !session.open(request > Default && !previous.apps))
            return session.out;
        const auto& before = session.out.profile;
        if (request < 0)
        {
            session.out.ready = true;
            return session.out;
        }
        if (previous != before || !session.handle)
        {
            session.fail("Profile changed. Read it again before applying a preset.");
            return session.out;
        }
        // Discard the entire session on either error. Never reset a whole
        // profile or touch Super Resolution, multiplier or global settings.
        if (!session.set(enableId, before.enabled, request ? 1u : 0u) ||
            !session.set(presetId, before.model, static_cast<unsigned>(request)) ||
            !session.check(NvAPI_DRS_SaveSettings(session.db), "Saving NVIDIA profile"))
            return session.out;

        Session verify;
        if (!verify.open(false) || !verify.out.profile.apps ||
            strcmp(verify.out.profile.name, before.name) != 0 ||
            verify.out.profile.selection() != request)
        {
            verify.fail("Driver save returned success but readback did not match. Check the NVIDIA app.");
            return verify.out;
        }
        verify.out.ready = true;
        snprintf(verify.out.message, sizeof(verify.out.message),
            "Profile saved and verified. Restart the game. The active model cannot be verified.");
        return verify.out;
    }
}

void Poll()
{
    mailbox.poll([](int request, const Profile& previous) {
        auto result = Run(request, previous);
        LOG("DLSS-G driver profile %s, requested=%d (-1 read only), stored=%d, ready=%d. %s",
            result.profile.name, request, result.profile.selection(), int(result.ready), result.message);
        return result;
    });
}
}
