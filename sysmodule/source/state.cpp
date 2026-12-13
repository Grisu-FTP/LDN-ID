// SPDX-License-Identifier: GPL-2.0-only
#include "state.hpp"
#include "arp_service.hpp"
#include "id_map.hpp"

namespace ams::mitm::ldn {

    namespace {

        constexpr const char ConfigDir[] = "sdmc:/config";
        constexpr const char ModuleDir[] = "sdmc:/config/ldn_id";
        constexpr const char StatePath[] = "sdmc:/config/ldn_id/state.bin";
        constexpr u32 StateMagic         = util::FourCC<'L', 'I', 'D', '2'>::Code;

        struct SavedState {
            u32 magic;
            u32 enabled;
            u32 host_mode;
            u32 reserved;
            u64 host_id;
            u64 seen[LDN_ID_MAX_SEEN];
            u64 allowed[LDN_ID_MAX_PROGRAMS];
        };

        constinit os::SdkMutex g_mutex;
        constinit LdnIdStatus g_status = { .enabled = 1, .host_mode = LdnIdHost_Automatic };
        constinit u64 g_allowed[LDN_ID_MAX_PROGRAMS] = {};

        bool IsAllowedLocked(u64 id) {
            for (const u64 allowed : g_allowed) { if (id != 0 && allowed == id) return true; }
            return false;
        }

        /* Losing this file only loses settings, so failures are not fatal. */
        void SaveLocked() {
            SavedState state = { StateMagic, g_status.enabled, g_status.host_mode, 0, g_status.host_id, {}, {} };
            std::memcpy(state.seen, g_status.seen, sizeof(state.seen));
            std::memcpy(state.allowed, g_allowed, sizeof(state.allowed));
            static_cast<void>(fs::CreateDirectory(ConfigDir));
            static_cast<void>(fs::CreateDirectory(ModuleDir));
            static_cast<void>(fs::CreateFile(StatePath, sizeof(state)));
            fs::FileHandle file;
            if (R_FAILED(fs::OpenFile(std::addressof(file), StatePath, fs::OpenMode_ReadWrite | fs::OpenMode_AllowAppend))) return;
            ON_SCOPE_EXIT { fs::CloseFile(file); };
            static_cast<void>(fs::WriteFile(file, 0, std::addressof(state), sizeof(state), fs::WriteOption::Flush));
        }

    }

    void LoadState() {
        std::scoped_lock lk(g_mutex);

        fs::FileHandle file;
        if (R_FAILED(fs::OpenFile(std::addressof(file), StatePath, fs::OpenMode_Read))) return;
        ON_SCOPE_EXIT { fs::CloseFile(file); };

        SavedState state = {};
        size_t read = 0;
        if (R_FAILED(fs::ReadFile(std::addressof(read), file, 0, std::addressof(state), sizeof(state)))) return;
        if (read != sizeof(state) || state.magic != StateMagic || state.host_mode > LdnIdHost_Fixed) return;

        g_status.enabled   = state.enabled != 0;
        g_status.host_mode = state.host_mode;
        g_status.host_id   = state.host_id;
        std::memcpy(g_status.seen, state.seen, sizeof(state.seen));
        std::memcpy(g_allowed, state.allowed, sizeof(state.allowed));
    }

    bool CheckProgram(ncm::ProgramId program_id, bool is_hbl) {
        std::scoped_lock lk(g_mutex);
        g_status.open_count++;
        /* Switched off means out of the way: the app gets the real service. */
        return g_status.enabled != 0 && (is_hbl || IsAllowedLocked(program_id.value));
    }

    LdnIdStatus GetStatus() {
        std::scoped_lock lk(g_mutex);
        LdnIdStatus status = g_status;
        GetCheckStatus(std::addressof(status.check_hooked), std::addressof(status.check_reads), std::addressof(status.check_patched));
        return status;
    }

    bool IsEnabled() { std::scoped_lock lk(g_mutex); return g_status.enabled != 0; }

    void SetEnabled(bool enabled) {
        std::scoped_lock lk(g_mutex);
        g_status.enabled = enabled;
        SaveLocked();
    }

    Result SetHost(u32 mode, u64 id) {
        R_UNLESS(mode <= LdnIdHost_Fixed,            sf::cmif::ResultInvalidInHeader());
        R_UNLESS(mode != LdnIdHost_Fixed || id != 0, sf::cmif::ResultInvalidInHeader());
        std::scoped_lock lk(g_mutex);
        g_status.host_mode = mode;
        g_status.host_id   = mode == LdnIdHost_Fixed ? id : 0;
        SaveLocked();
        R_SUCCEED();
    }

    bool IsProgramAllowed(u64 program_id) { std::scoped_lock lk(g_mutex); return IsAllowedLocked(program_id); }

    Result SetProgramAllowed(u64 program_id, bool allowed) {
        R_UNLESS(program_id != 0, sf::cmif::ResultInvalidInHeader());
        std::scoped_lock lk(g_mutex);
        R_SUCCEED_IF(IsAllowedLocked(program_id) == allowed);
        /* Most recent first; a 17th title pushes out the oldest. */
        if (allowed) ::ldn_id::PushRecent(g_allowed, LDN_ID_MAX_PROGRAMS, program_id);
        else         ::ldn_id::Remove(g_allowed, LDN_ID_MAX_PROGRAMS, program_id);
        SaveLocked();
        R_SUCCEED();
    }

    u64 GetHostOverride() {
        std::scoped_lock lk(g_mutex);
        switch (g_status.host_mode) {
            case LdnIdHost_Automatic: return g_status.seen[0];
            case LdnIdHost_Fixed:     return g_status.host_id;
            default:                  return 0;
        }
    }

    void ReportClient(u64 program_id, u64 own_id) {
        std::scoped_lock lk(g_mutex);
        g_status.program_id = program_id;
        g_status.own_id     = own_id;
    }

    void LearnId(u64 id) {
        std::scoped_lock lk(g_mutex);
        if (::ldn_id::PushRecent(g_status.seen, LDN_ID_MAX_SEEN, id)) SaveLocked();
    }

    void ReportOperation(u32 op, Result result, u64 air_id, u32 count) {
        std::scoped_lock lk(g_mutex);
        g_status.last_op     = op;
        g_status.last_result = result.GetValue();
        g_status.last_count  = count;
        if (op == LdnIdOp_Host || op == LdnIdOp_Join) g_status.air_id = air_id;
    }

}
