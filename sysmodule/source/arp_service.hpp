// SPDX-License-Identifier: GPL-2.0-only
// ldn checks every LocalCommunicationId against the app's NACP, which it reads through
// arp:r. This sits in front of arp:r for ldn alone and, only while the module is making a
// call for a handled app, adds the ID that call needs to the NACP ldn gets to see.
#pragma once
#include <stratosphere.hpp>
#include <switch.h>

namespace ams::mitm::ldn {

    /* A type-0x16 buffer: fixed size, passed by mapping. */
    struct ControlProperty : public sf::LargeData, public sf::PrefersMapAliasTransferMode { ::NacpStruct nacp; };
    static_assert(sizeof(ControlProperty) == 0x4000);

    /* For the lifetime of this object, ldn accepts this ID. */
    class ScopedAcceptId {
        NON_COPYABLE(ScopedAcceptId);
        NON_MOVEABLE(ScopedAcceptId);
        public:
            explicit ScopedAcceptId(u64 id);
            ~ScopedAcceptId();
    };

    /* Handled apps that have LDN open. */
    void AddActiveClient();
    void RemoveActiveClient();

    /* Plan B if ldn still refuses: make the read fail for handled apps. ldn then skips the
       check, also in case it keeps a copy of the NACP from when the app opened LDN. */
    void SetHideControlProperty();

    void GetCheckStatus(u32 *out_hooked, u32 *out_reads, u32 *out_patched);

}

/* Before 10.0.0 the command numbers mean something else, so nothing is hooked there. */
#define AMS_LDN_ID_ARP_INTERFACE_INFO(C, H) \
    AMS_SF_METHOD_INFO(C, H, 1, Result, GetApplicationControlProperty, (sf::Out<mitm::ldn::ControlProperty> out, u64 instance_id), (out, instance_id), hos::Version_10_0_0)

AMS_SF_DEFINE_MITM_INTERFACE(ams::mitm::ldn, IArpMitmInterface, AMS_LDN_ID_ARP_INTERFACE_INFO, 0x4C444E34)

namespace ams::mitm::ldn {

    class ArpMitmService : public sf::MitmServiceImplBase {
        public:
            ArpMitmService(std::shared_ptr<::Service> &&s, const sm::MitmProcessInfo &c);
            static bool ShouldMitm(const sm::MitmProcessInfo &client_info) { return client_info.program_id == ncm::SystemProgramId::Ldn; }
            Result GetApplicationControlProperty(sf::Out<ControlProperty> out, u64 instance_id);
    };
    static_assert(IsIArpMitmInterface<ArpMitmService>);

}
