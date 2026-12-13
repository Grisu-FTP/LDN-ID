// SPDX-License-Identifier: GPL-2.0-only
#include "ldn_shim.hpp"
#include <stratosphere/sf/sf_mitm_dispatch.h>

namespace ams::mitm::ldn {

    Result FwdCreateService(::Service *s, ::Service *out) {
        R_RETURN(serviceMitmDispatch(s, 0, .out_num_objects = 1, .out_objects = out));
    }

    Result FwdGetState(::Service *s, u32 *out) {
        R_RETURN(serviceMitmDispatchOut(s, 0, *out));
    }

    Result FwdGetNetworkInfo(::Service *s, NetworkInfo *out) {
        R_RETURN(serviceMitmDispatch(s, 1,
            .buffer_attrs = { SfBufferAttr_FixedSize | SfBufferAttr_HipcPointer | SfBufferAttr_Out },
            .buffers = { { out, sizeof(*out) } }
        ));
    }

    Result FwdGetNetworkConfig(::Service *s, ::LdnNetworkConfig *out) {
        R_RETURN(serviceMitmDispatchOut(s, 5, *out));
    }

    Result FwdGetNetworkInfoLatestUpdate(::Service *s, NetworkInfo *out, ::LdnNodeLatestUpdate *updates, size_t count) {
        R_RETURN(serviceMitmDispatch(s, 101,
            .buffer_attrs = {
                SfBufferAttr_FixedSize | SfBufferAttr_HipcPointer | SfBufferAttr_Out,
                SfBufferAttr_HipcPointer | SfBufferAttr_Out,
            },
            .buffers = { { out, sizeof(*out) }, { updates, count * sizeof(*updates) } }
        ));
    }

    Result FwdScan(::Service *s, s16 *out_count, NetworkInfo *out, size_t count, s16 channel, const ::LdnScanFilter &filter) {
        const struct { s16 channel; u8 pad[6]; ::LdnScanFilter filter; } in = { channel, {}, filter };
        static_assert(sizeof(in) == 0x68);
        R_RETURN(serviceMitmDispatchInOut(s, 102, in, *out_count,
            .buffer_attrs = { SfBufferAttr_HipcAutoSelect | SfBufferAttr_Out },
            .buffers = { { out, count * sizeof(*out) } }
        ));
    }

    Result FwdCreateNetwork(::Service *s, const CreateNetworkData &data) {
        R_RETURN(serviceMitmDispatchIn(s, 202, data));
    }

    Result FwdConnect(::Service *s, const ConnectData &data, const NetworkInfo &info) {
        R_RETURN(serviceMitmDispatchIn(s, 302, data,
            .buffer_attrs = { SfBufferAttr_FixedSize | SfBufferAttr_HipcPointer | SfBufferAttr_In },
            .buffers = { { std::addressof(info), sizeof(info) } }
        ));
    }

    Result ReadLocalCommunicationIds(u64 *out_ids, u64 process_id, void *work, size_t work_size) {
        AMS_ABORT_UNLESS(work_size >= sizeof(::NacpStruct));

        ::Service arp;
        R_TRY(::smGetService(std::addressof(arp), "arp:r"));
        ON_SCOPE_EXIT { ::serviceClose(std::addressof(arp)); };

        u64 instance_id = 0;
        R_TRY(serviceDispatchInOut(std::addressof(arp), 3, process_id, instance_id));
        R_TRY(serviceDispatchIn(std::addressof(arp), 1, instance_id,
            .buffer_attrs = { SfBufferAttr_FixedSize | SfBufferAttr_HipcMapAlias | SfBufferAttr_Out },
            .buffers = { { work, sizeof(::NacpStruct) } }
        ));

        std::memcpy(out_ids, static_cast<const ::NacpStruct *>(work)->local_communication_id, sizeof(u64) * 8);
        R_SUCCEED();
    }

}
