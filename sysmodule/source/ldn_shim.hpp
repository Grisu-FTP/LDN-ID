// SPDX-License-Identifier: GPL-2.0-only
// Forwarders to the real ldn service. Layouts follow libnx's ldn.c.
// Based on ldn_debug_logger by TSRBerry and Atmosphère's mitm shims.
#pragma once
#include <stratosphere.hpp>
#include <switch.h>

namespace ams::mitm::ldn {

    struct NetworkInfo : public sf::LargeData { ::LdnNetworkInfo info; };
    static_assert(sizeof(NetworkInfo) == 0x480);

    struct CreateNetworkData {
        ::LdnSecurityConfig security;
        ::LdnUserConfig user;
        u32 pad;
        ::LdnNetworkConfig network;
    };
    static_assert(sizeof(CreateNetworkData) == 0x98);

    struct ConnectData {
        ::LdnSecurityConfig security;
        ::LdnUserConfig user;
        s32 version;
        u32 option;
    };
    static_assert(sizeof(ConnectData) == 0x7C);

    Result FwdCreateService(::Service *s, ::Service *out);
    Result FwdGetState(::Service *s, u32 *out);
    Result FwdGetNetworkInfo(::Service *s, NetworkInfo *out);
    Result FwdGetNetworkConfig(::Service *s, ::LdnNetworkConfig *out);
    Result FwdGetNetworkInfoLatestUpdate(::Service *s, NetworkInfo *out, ::LdnNodeLatestUpdate *updates, size_t count);
    Result FwdScan(::Service *s, s16 *out_count, NetworkInfo *out, size_t count, s16 channel, const ::LdnScanFilter &filter);
    Result FwdCreateNetwork(::Service *s, const CreateNetworkData &data);
    Result FwdConnect(::Service *s, const ConnectData &data, const NetworkInfo &info);

    /* Reads the LocalCommunicationIds of a running application. Needs 10.0.0+. */
    Result ReadLocalCommunicationIds(u64 *out_ids, u64 process_id, void *work, size_t work_size);

}
