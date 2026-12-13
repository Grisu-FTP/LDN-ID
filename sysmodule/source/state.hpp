// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stratosphere.hpp>
#include "../../shared/ldn_id_ipc.h"

namespace ams::mitm::ldn {

    void LoadState();

    /* Decides whether to handle an app that opens LDN, and records the answer. */
    bool CheckProgram(ncm::ProgramId program_id, bool is_hbl);

    LdnIdStatus GetStatus();
    bool IsEnabled();
    void SetEnabled(bool enabled);
    Result SetHost(u32 mode, u64 id);
    bool IsProgramAllowed(u64 program_id);
    Result SetProgramAllowed(u64 program_id, bool allowed);

    /* Returns the ID to host with, or 0 to keep the app's own. */
    u64 GetHostOverride();

    void ReportClient(u64 program_id, u64 own_id);
    void LearnId(u64 id);
    void ReportOperation(u32 op, Result result, u64 air_id, u32 count);

}
