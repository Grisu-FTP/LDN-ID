// SPDX-License-Identifier: GPL-2.0-only
#include "arp_service.hpp"
#include "id_map.hpp"
#include <stratosphere/sf/sf_mitm_dispatch.h>

namespace ams::mitm::ldn {

    namespace {

        /* ldn calls in here while one of our threads waits for ldn, so no locks. */
        constinit std::atomic<u64>  g_accept_id = 0;
        constinit std::atomic<s32>  g_active    = 0;
        constinit std::atomic<bool> g_hide      = false;
        constinit std::atomic<u32>  g_hooked = 0, g_reads = 0, g_patched = 0;

    }

    ScopedAcceptId::ScopedAcceptId(u64 id) { g_accept_id = id; }
    ScopedAcceptId::~ScopedAcceptId()      { g_accept_id = 0; }

    void AddActiveClient()        { g_active++; }
    void RemoveActiveClient()     { g_active--; }
    void SetHideControlProperty() { g_hide = true; }

    void GetCheckStatus(u32 *out_hooked, u32 *out_reads, u32 *out_patched) {
        *out_hooked  = g_hooked;
        *out_reads   = g_reads;
        *out_patched = g_patched;
    }

    ArpMitmService::ArpMitmService(std::shared_ptr<::Service> &&s, const sm::MitmProcessInfo &c) : MitmServiceImplBase(std::move(s), c) { g_hooked = 1; }

    Result ArpMitmService::GetApplicationControlProperty(sf::Out<ControlProperty> out, u64 instance_id) {
        g_reads++;

        if (g_hide && g_active > 0) {
            g_patched++;
            R_THROW(sf::ResultNotSupported());
        }

        const u64 accept_id = g_accept_id;
        R_UNLESS(accept_id != 0, sm::mitm::ResultShouldForwardToSession());

        R_TRY(serviceMitmDispatchIn(m_forward_service.get(), 1, instance_id,
            .buffer_attrs = { SfBufferAttr_FixedSize | SfBufferAttr_HipcMapAlias | SfBufferAttr_Out },
            .buffers = { { out.GetPointer(), sizeof(ControlProperty) } }
        ));

        u64 ids[8];
        std::memcpy(ids, out->nacp.local_communication_id, sizeof(ids));
        if (::ldn_id::AddToWhitelist(ids, accept_id)) {
            std::memcpy(out->nacp.local_communication_id, ids, sizeof(ids));
            g_patched++;
        }
        R_SUCCEED();
    }

}
