// SPDX-License-Identifier: GPL-2.0-only
#include "ldn_service.hpp"

namespace ams::mitm::ldn {

    namespace {

        /* Holds a full scan (27 KiB), or a NACP while a session is being opened. */
        constinit os::SdkMutex g_work_mutex;
        alignas(0x1000) constinit u8 g_work[util::AlignUp(sizeof(NetworkInfo) * ::ldn_id::IdMap::MaxSeen, 0x1000)] = {};

        /* 2203-0097: the ID is not in the app's NACP. */
        constexpr u32 IdNotInControlProperty = MAKERESULT(203, 97);

        ALWAYS_INLINE u64 GetId(const ::LdnNetworkInfo &info) { return static_cast<u64>(info.network_id.intent_id.local_communication_id); }
        ALWAYS_INLINE void SetId(::LdnNetworkInfo &info, u64 id) { info.network_id.intent_id.local_communication_id = static_cast<s64>(id); }

    }

    Result LdnMitmService::CreateUserLocalCommunicationService(sf::Out<sf::SharedPointer<ICommunicationInterface>> out) {
        /* Outside a domain, Atmosphère serves our object on a plain session that cannot
           forward the commands we leave out. Hand out the real object instead. libnx's
           ldnInitialize always uses a domain. */
        R_UNLESS(::serviceIsDomain(m_forward_service.get()), sm::mitm::ResultShouldForwardToSession());

        ::ldn_id::IdMap map;
        u64 ids[8] = {};
        {
            std::scoped_lock lk(g_work_mutex);
            /* Fails in applet mode, where there is no NACP and ldn checks nothing. */
            if (R_SUCCEEDED(ReadLocalCommunicationIds(ids, m_client_info.process_id.value, g_work, sizeof(g_work)))) map.SetOwnId(ids[0]);
        }
        ReportClient(m_client_info.program_id.value, ids[0]);

        ::Service srv;
        const Result result = FwdCreateService(m_forward_service.get(), std::addressof(srv));
        ReportOperation(LdnIdOp_Open, result, 0, 0);
        R_TRY(result);

        const sf::cmif::DomainObjectId target_object_id{::serviceGetObjectId(std::addressof(srv))};
        out.SetValue(sf::CreateSharedObjectEmplaced<ICommunicationInterface, CommunicationService>(m_forward_service, srv, map), target_object_id);
        R_SUCCEED();
    }

    void CommunicationService::ToGame(::LdnNetworkInfo &info) {
        std::scoped_lock lk(m_mutex);
        SetId(info, m_map.ToGame(GetId(info)));
    }

    Result CommunicationService::GetNetworkInfo(sf::Out<NetworkInfo> out) {
        R_UNLESS(IsEnabled(), sm::mitm::ResultShouldForwardToSession());
        R_TRY(FwdGetNetworkInfo(std::addressof(m_srv), out.GetPointer()));
        this->ToGame(out->info);
        R_SUCCEED();
    }

    Result CommunicationService::GetNetworkConfig(sf::Out<::LdnNetworkConfig> out) {
        R_UNLESS(IsEnabled(), sm::mitm::ResultShouldForwardToSession());
        ::LdnNetworkConfig config = {};
        R_TRY(FwdGetNetworkConfig(std::addressof(m_srv), std::addressof(config)));
        {
            std::scoped_lock lk(m_mutex);
            config.intent_id.local_communication_id = static_cast<s64>(m_map.ToGame(static_cast<u64>(config.intent_id.local_communication_id)));
        }
        out.SetValue(config);
        R_SUCCEED();
    }

    Result CommunicationService::GetNetworkInfoLatestUpdate(sf::Out<NetworkInfo> out, const sf::OutPointerArray<::LdnNodeLatestUpdate> &updates) {
        R_UNLESS(IsEnabled(), sm::mitm::ResultShouldForwardToSession());
        R_TRY(FwdGetNetworkInfoLatestUpdate(std::addressof(m_srv), out.GetPointer(), updates.GetPointer(), updates.GetSize()));
        this->ToGame(out->info);
        R_SUCCEED();
    }

    Result CommunicationService::Scan(sf::Out<s16> out_count, const sf::OutAutoSelectArray<NetworkInfo> &out, s16 channel, const ::LdnScanFilter &filter) {
        R_UNLESS(IsEnabled(), sm::mitm::ResultShouldForwardToSession());

        /* Let ldn apply every filter except the ID. */
        ::LdnScanFilter open_filter = filter;
        open_filter.flags &= ~static_cast<u32>(LdnScanFilterFlag_LocalCommunicationId);
        if ((filter.flags & LdnScanFilterFlag_LocalCommunicationId) != 0) {
            std::scoped_lock lk(m_mutex);
            m_map.SetGameId(static_cast<u64>(filter.network_id.intent_id.local_communication_id));
        }

        std::scoped_lock work_lk(g_work_mutex);
        auto *found = reinterpret_cast<NetworkInfo *>(g_work);
        s16 found_count = 0;
        const Result result = FwdScan(std::addressof(m_srv), std::addressof(found_count), found, ::ldn_id::IdMap::MaxSeen, channel, open_filter);

        s16 count = 0;
        u64 learned = 0;
        if (R_SUCCEEDED(result)) {
            std::scoped_lock lk(m_mutex);
            for (s16 i = 0; i < found_count && static_cast<size_t>(count) < out.GetSize(); i++) {
                const u64 real = GetId(found[i].info);
                m_map.Remember(std::addressof(found[i].info.network_id.session_id), real);
                /* Only a scene filter says that this is the same app and not some other
                   game nearby. Without one, the ID is learned when joining works. */
                if ((filter.flags & LdnScanFilterFlag_SceneId) != 0 && real != m_map.GetGameId()) learned = real;
                SetId(found[i].info, m_map.ToGame(real));
                out[count++] = found[i];
            }
        }
        LearnId(learned);
        ReportOperation(LdnIdOp_Scan, result, 0, count);
        out_count.SetValue(count);
        R_RETURN(result);
    }

    bool CommunicationService::CanRetry(Result result, u32 required_state) {
        if (R_SUCCEEDED(result)) return false;
        if (result.GetValue() == IdNotInControlProperty) SetHideControlProperty();
        u32 state = 0;
        return R_SUCCEEDED(FwdGetState(std::addressof(m_srv), std::addressof(state))) && state == required_state;
    }

    Result CommunicationService::CreateNetwork(const CreateNetworkData &data) {
        R_UNLESS(IsEnabled(), sm::mitm::ResultShouldForwardToSession());

        u64 own, id;
        {
            std::scoped_lock lk(m_mutex);
            m_map.SetGameId(static_cast<u64>(data.network.intent_id.local_communication_id));
            own = m_map.GetGameId();
            const u64 wanted = GetHostOverride();
            id = wanted != 0 ? wanted : own;
        }
        /* No ID known at all: let ldn decide. */
        R_UNLESS(id != 0, sm::mitm::ResultShouldForwardToSession());

        CreateNetworkData copy = data;
        copy.network.intent_id.local_communication_id = static_cast<s64>(id);
        Result result;
        {
            ScopedAcceptId accept(id);
            result = FwdCreateNetwork(std::addressof(m_srv), copy);
            if (this->CanRetry(result, LdnState_AccessPoint)) result = FwdCreateNetwork(std::addressof(m_srv), copy);
        }
        ReportOperation(LdnIdOp_Host, result, id, 0);

        /* Better a lobby under the app's own ID, as without the module, than none. The
           overlay keeps showing the error. */
        if (id != own && this->CanRetry(result, LdnState_AccessPoint)) {
            const Result own_result = FwdCreateNetwork(std::addressof(m_srv), data);
            if (R_SUCCEEDED(own_result)) {
                ReportOperation(LdnIdOp_Host, result, own, 0);
                R_SUCCEED();
            }
        }
        R_RETURN(result);
    }

    Result CommunicationService::Connect(const ConnectData &data, const NetworkInfo &info) {
        /* Also when switched off: the app may still hold a rewritten ID from an earlier
           scan, and that has to be restored. */
        NetworkInfo copy = info;
        u64 id, own;
        {
            std::scoped_lock lk(m_mutex);
            id  = m_map.ToReal(std::addressof(info.info.network_id.session_id), GetId(info.info));
            own = m_map.GetGameId();
        }
        SetId(copy.info, id);
        if (!IsEnabled()) R_RETURN(FwdConnect(std::addressof(m_srv), data, copy));

        Result result;
        {
            ScopedAcceptId accept(id);
            result = FwdConnect(std::addressof(m_srv), data, copy);
            /* The app has not seen the error yet, so try once more. Keep the first error. */
            if (this->CanRetry(result, LdnState_Station) && R_SUCCEEDED(FwdConnect(std::addressof(m_srv), data, copy))) result = ResultSuccess();
        }
        if (R_SUCCEEDED(result) && id != own) LearnId(id);
        ReportOperation(LdnIdOp_Join, result, id, 0);
        R_RETURN(result);
    }

}
