// SPDX-License-Identifier: GPL-2.0-only
// Interface between the ldn_id sysmodule and its overlay (service "ldn:id").
#pragma once
#include <stdint.h>

#define LDN_ID_SERVICE "ldn:id"
#define LDN_ID_MAX_SEEN 8
#define LDN_ID_MAX_PROGRAMS 16

enum { LdnIdCmd_GetStatus = 0, LdnIdCmd_SetEnabled = 1, LdnIdCmd_SetHost = 2, LdnIdCmd_SetProgramAllowed = 3, LdnIdCmd_IsProgramAllowed = 4 };

enum {
    LdnIdHost_Automatic = 0, // Host with the foreign ID learned most recently, else the app's own.
    LdnIdHost_Original  = 1, // Host with the ID the app asked for.
    LdnIdHost_Fixed     = 2, // Host with host_id.
};

enum { LdnIdOp_None = 0, LdnIdOp_Scan = 1, LdnIdOp_Host = 2, LdnIdOp_Join = 3, LdnIdOp_Open = 4 };

typedef struct {
    uint32_t enabled;
    uint32_t host_mode;
    uint64_t host_id;
    uint64_t program_id;             // last app that opened LDN through the module
    uint64_t own_id;                 // first ID in that app's NACP, 0 if it has none
    uint64_t air_id;                 // ID used on air by the last host/join
    uint64_t seen[LDN_ID_MAX_SEEN];  // learned IDs, most recent first, 0 = empty
    uint32_t open_count;             // times any app opened LDN, handled or not
    uint32_t last_op;
    uint32_t last_result;
    uint32_t last_count;             // Scan: lobbies passed to the app
    uint32_t check_hooked;           // ldn reads NACPs through the module
    uint32_t check_reads;            // NACP reads by ldn
    uint32_t check_patched;          // of those, answers changed to accept another ID
    uint32_t reserved;
} LdnIdStatus;
