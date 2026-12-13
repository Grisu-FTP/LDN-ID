// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stratosphere.hpp>
#include "arp_service.hpp"
#include "id_map.hpp"
#include "ldn_shim.hpp"
#include "state.hpp"

/* Only the commands that carry an ID. Atmosphère forwards every other command,
   including the PID of the Initialize commands, to the real service untouched. It does
   that for MITM interfaces only: on a plain AMS_SF_DEFINE_INTERFACE, a command missing
   here closes the session, and the app gets 2001-0123. */
#define AMS_LDN_ID_COMMUNICATION_INTERFACE_INFO(C, H)                                                                                                                                                                        \
    AMS_SF_METHOD_INFO(C, H,   1, Result, GetNetworkInfo,             (sf::Out<mitm::ldn::NetworkInfo> out),                                                                                         (out))                    \
    AMS_SF_METHOD_INFO(C, H,   5, Result, GetNetworkConfig,           (sf::Out<::LdnNetworkConfig> out),                                                                                             (out))                    \
    AMS_SF_METHOD_INFO(C, H, 101, Result, GetNetworkInfoLatestUpdate, (sf::Out<mitm::ldn::NetworkInfo> out, const sf::OutPointerArray<::LdnNodeLatestUpdate> &updates),                              (out, updates))           \
    AMS_SF_METHOD_INFO(C, H, 102, Result, Scan,                       (sf::Out<s16> out_count, const sf::OutAutoSelectArray<mitm::ldn::NetworkInfo> &out, s16 channel, const ::LdnScanFilter &filter), (out_count, out, channel, filter)) \
    AMS_SF_METHOD_INFO(C, H, 202, Result, CreateNetwork,              (const mitm::ldn::CreateNetworkData &data),                                                                                    (data))                   \
    AMS_SF_METHOD_INFO(C, H, 302, Result, Connect,                    (const mitm::ldn::ConnectData &data, const mitm::ldn::NetworkInfo &info),                                                      (data, info))

AMS_SF_DEFINE_MITM_INTERFACE(ams::mitm::ldn, ICommunicationInterface, AMS_LDN_ID_COMMUNICATION_INTERFACE_INFO, 0x4C444E31)

#define AMS_LDN_ID_MITM_INTERFACE_INFO(C, H) \
    AMS_SF_METHOD_INFO(C, H, 0, Result, CreateUserLocalCommunicationService, (sf::Out<sf::SharedPointer<mitm::ldn::ICommunicationInterface>> out), (out))

AMS_SF_DEFINE_MITM_INTERFACE(ams::mitm::ldn, ILdnMitmInterface, AMS_LDN_ID_MITM_INTERFACE_INFO, 0x4C444E32)

/* Raw arguments are laid out by ascending alignment, whatever their order here. The
   overlay has to send them that way, so keep them in that order. */
#define AMS_LDN_ID_CONFIG_INTERFACE_INFO(C, H)                                                      \
    AMS_SF_METHOD_INFO(C, H, 0, Result, GetStatus,  (sf::Out<::LdnIdStatus> out), (out))            \
    AMS_SF_METHOD_INFO(C, H, 1, Result, SetEnabled, (u32 enabled),                (enabled))        \
    AMS_SF_METHOD_INFO(C, H, 2, Result, SetHost,    (u32 mode, u64 id),           (mode, id))      \
    AMS_SF_METHOD_INFO(C, H, 3, Result, SetProgramAllowed, (u32 allowed, u64 program_id),          (allowed, program_id)) \
    AMS_SF_METHOD_INFO(C, H, 4, Result, IsProgramAllowed,  (sf::Out<u32> out, u64 program_id),     (out, program_id))

AMS_SF_DEFINE_INTERFACE(ams::mitm::ldn, IConfigInterface, AMS_LDN_ID_CONFIG_INTERFACE_INFO, 0x4C444E33)

namespace ams::mitm::ldn {

    class CommunicationService {
        private:
            /* m_srv may be a domain object on this session, so keep the session open. */
            std::shared_ptr<::Service> m_session;
            ::Service m_srv;
            os::SdkMutex m_mutex;
            ::ldn_id::IdMap m_map;
        public:
            CommunicationService(const std::shared_ptr<::Service> &session, const ::Service &s, const ::ldn_id::IdMap &map) : m_session(session), m_srv(s), m_mutex(), m_map(map) { AddActiveClient(); }
            ~CommunicationService() { ::serviceClose(std::addressof(m_srv)); RemoveActiveClient(); }
        private:
            void ToGame(::LdnNetworkInfo &info);
            bool CanRetry(Result result, u32 required_state);
        public:
            Result GetNetworkInfo(sf::Out<NetworkInfo> out);
            Result GetNetworkConfig(sf::Out<::LdnNetworkConfig> out);
            Result GetNetworkInfoLatestUpdate(sf::Out<NetworkInfo> out, const sf::OutPointerArray<::LdnNodeLatestUpdate> &updates);
            Result Scan(sf::Out<s16> out_count, const sf::OutAutoSelectArray<NetworkInfo> &out, s16 channel, const ::LdnScanFilter &filter);
            Result CreateNetwork(const CreateNetworkData &data);
            Result Connect(const ConnectData &data, const NetworkInfo &info);
    };
    static_assert(IsICommunicationInterface<CommunicationService>);
    static_assert(sf::IsMitmServiceObject<ICommunicationInterface>);

    class LdnMitmService : public sf::MitmServiceImplBase {
        public:
            using MitmServiceImplBase::MitmServiceImplBase;
        public:
            /* Homebrew only: hbloader, or titles the user allowed in the overlay. */
            static bool ShouldMitm(const sm::MitmProcessInfo &client_info) {
                return CheckProgram(client_info.program_id, client_info.override_status.IsHbl());
            }
        public:
            Result CreateUserLocalCommunicationService(sf::Out<sf::SharedPointer<ICommunicationInterface>> out);
    };
    static_assert(IsILdnMitmInterface<LdnMitmService>);

    class ConfigService {
        public:
            Result GetStatus(sf::Out<::LdnIdStatus> out) { out.SetValue(::ams::mitm::ldn::GetStatus()); R_SUCCEED(); }
            Result SetEnabled(u32 enabled)               { ::ams::mitm::ldn::SetEnabled(enabled != 0); R_SUCCEED(); }
            Result SetHost(u32 mode, u64 id)             { R_RETURN(::ams::mitm::ldn::SetHost(mode, id)); }
            Result SetProgramAllowed(u32 allowed, u64 program_id)       { R_RETURN(::ams::mitm::ldn::SetProgramAllowed(program_id, allowed != 0)); }
            Result IsProgramAllowed(sf::Out<u32> out, u64 program_id)   { out.SetValue(::ams::mitm::ldn::IsProgramAllowed(program_id)); R_SUCCEED(); }
    };
    static_assert(IsIConfigInterface<ConfigService>);

}
