// SPDX-License-Identifier: GPL-2.0-only
// ldn_id: lets homebrew meet over local wireless whatever title it runs as. Structure follows ldn_mitm and ldn_debug_logger (both GPLv2).
#include "ldn_service.hpp"

namespace ams {

    namespace {

        alignas(0x40) constinit u8 g_heap_memory[64_KB];
        constinit lmem::HeapHandle g_heap_handle;
        constinit bool g_heap_initialized;
        constinit os::SdkMutex g_heap_init_mutex;

        lmem::HeapHandle GetHeapHandle() {
            if (AMS_UNLIKELY(!g_heap_initialized)) {
                std::scoped_lock lk(g_heap_init_mutex);
                if (AMS_LIKELY(!g_heap_initialized)) {
                    g_heap_handle      = lmem::CreateExpHeap(g_heap_memory, sizeof(g_heap_memory), lmem::CreateOption_ThreadSafe);
                    g_heap_initialized = true;
                }
            }
            return g_heap_handle;
        }

        void *Allocate(size_t size) { return lmem::AllocateFromExpHeap(GetHeapHandle(), size); }
        void Deallocate(void *p, size_t size) { AMS_UNUSED(size); return lmem::FreeToExpHeap(GetHeapHandle(), p); }

        /* ldn asks arp:r while a thread of the main server waits for ldn, so arp:r needs a
           server and thread of its own. */
        struct ArpServerOptions {
            static constexpr size_t PointerBufferSize   = 0x2000;
            static constexpr size_t MaxDomains          = 4;
            static constexpr size_t MaxDomainObjects    = 0x100;
            static constexpr bool CanDeferInvokeRequest = false;
            static constexpr bool CanManageMitmServers  = true;
        };

        class ArpServerManager final : public sf::hipc::ServerManager<1, ArpServerOptions, 6> {
            private:
                virtual Result OnNeedsToAccept(int, Server *server) override {
                    std::shared_ptr<::Service> fsrv;
                    sm::MitmProcessInfo client_info;
                    server->AcknowledgeMitmSession(std::addressof(fsrv), std::addressof(client_info));
                    R_RETURN(this->AcceptMitmImpl(server, sf::CreateSharedObjectEmplaced<mitm::ldn::IArpMitmInterface, mitm::ldn::ArpMitmService>(decltype(fsrv)(fsrv), client_info), fsrv));
                }
        };

        ArpServerManager g_arp_server_manager;
        constexpr sm::ServiceName ArpServiceName = sm::ServiceName::Encode("arp:r");

        enum PortIndex { PortIndex_Config, PortIndex_Mitm, PortIndex_Count };

        constexpr sm::ServiceName MitmServiceName   = sm::ServiceName::Encode("ldn:u");
        constexpr sm::ServiceName ConfigServiceName = sm::ServiceName::Encode(LDN_ID_SERVICE);

        struct ServerOptions {
            /* Accepting a client aborts if this is smaller than ldn's own buffer, and object
               IDs are dictated by ldn, so an ID above MaxDomainObjects aborts as well. Both
               take the console down. These are ldn_mitm's values: do not shrink them. */
            static constexpr size_t PointerBufferSize   = 0x1000;
            static constexpr size_t MaxDomains          = 0x10;
            static constexpr size_t MaxDomainObjects    = 0x100;
            static constexpr bool CanDeferInvokeRequest = false;
            static constexpr bool CanManageMitmServers  = true;
        };

        /* An app opens one session and clones it up to three times. */
        constexpr size_t MitmMaxSessions   = 8;
        constexpr size_t ConfigMaxSessions = 2;

        class ServerManager final : public sf::hipc::ServerManager<PortIndex_Count, ServerOptions, MitmMaxSessions + ConfigMaxSessions> {
            private:
                virtual Result OnNeedsToAccept(int port_index, Server *server) override {
                    AMS_ABORT_UNLESS(port_index == PortIndex_Mitm);
                    std::shared_ptr<::Service> fsrv;
                    sm::MitmProcessInfo client_info;
                    server->AcknowledgeMitmSession(std::addressof(fsrv), std::addressof(client_info));
                    R_RETURN(this->AcceptMitmImpl(server, sf::CreateSharedObjectEmplaced<mitm::ldn::ILdnMitmInterface, mitm::ldn::LdnMitmService>(decltype(fsrv)(fsrv), client_info), fsrv));
                }
        };

        ServerManager g_server_manager;
        constinit sf::UnmanagedServiceObject<mitm::ldn::IConfigInterface, mitm::ldn::ConfigService> g_config_service;

        /* Scan and Connect block for a while; the second thread keeps the overlay responsive. */
        constexpr size_t ThreadStackSize = 0x4000;
        alignas(os::MemoryPageSize) u8 g_thread_stack[ThreadStackSize];
        alignas(os::MemoryPageSize) u8 g_arp_thread_stack[ThreadStackSize];
        os::ThreadType g_thread;
        os::ThreadType g_arp_thread;

        void ServerThread(void *) { g_server_manager.LoopProcess(); }
        void ArpServerThread(void *) { g_arp_server_manager.LoopProcess(); }

        void StartThread(os::ThreadType *thread, os::ThreadFunction function, void *stack, const char *name) {
            R_ABORT_UNLESS(os::CreateThread(thread, function, nullptr, stack, ThreadStackSize, os::GetThreadCurrentPriority(os::GetCurrentThread())));
            os::SetThreadNamePointer(thread, name);
            os::StartThread(thread);
        }

    }

    namespace init {

        void InitializeSystemModule() {
            R_ABORT_UNLESS(sm::Initialize());
            fs::InitializeForSystem();
            fs::SetAllocator(Allocate, Deallocate);
            fs::SetEnabledAutoAbort(false);
            R_ABORT_UNLESS(fs::MountSdCard("sdmc"));
        }

        void FinalizeSystemModule() { /* ... */ }
        void Startup() { /* ... */ }

    }

    void NORETURN Exit(int rc) {
        AMS_UNUSED(rc);
        AMS_ABORT("Exit called by immortal process");
    }

    void Main() {
        os::SetThreadNamePointer(os::GetCurrentThread(), "ldn_id.Main");

        /* First of all: mitm.lst makes everyone who wants arp:r wait until this is done,
           so that ldn cannot open it before us. That includes parts of the OS. */
        bool arp_taken = false;
        R_ABORT_UNLESS(sm::mitm::HasMitm(std::addressof(arp_taken), ArpServiceName));
        if (!arp_taken) {
            R_ABORT_UNLESS(g_arp_server_manager.RegisterMitmServer<mitm::ldn::ArpMitmService>(0, ArpServiceName));
            StartThread(std::addressof(g_arp_thread), ArpServerThread, g_arp_thread_stack, "ldn_id.Arp");
        }

        mitm::ldn::LoadState();

        /* sm allows one mitm per service. If ldn_mitm or a fork is already there,
           leave it alone and idle; the overlay then reports "not running". */
        bool taken = false;
        R_ABORT_UNLESS(sm::mitm::HasMitm(std::addressof(taken), MitmServiceName));
        if (taken) {
            while (true) { os::SleepThread(TimeSpan::FromDays(1)); }
        }

        R_ABORT_UNLESS(g_server_manager.RegisterMitmServer<mitm::ldn::LdnMitmService>(PortIndex_Mitm, MitmServiceName));
        R_ABORT_UNLESS(g_server_manager.RegisterObjectForServer(g_config_service.GetShared(), ConfigServiceName, ConfigMaxSessions));

        StartThread(std::addressof(g_thread), ServerThread, g_thread_stack, "ldn_id.Server");

        ServerThread(nullptr);
        os::WaitThread(std::addressof(g_thread));
    }

}

void *operator new(size_t size)                          { return ams::Allocate(size); }
void *operator new(size_t size, const std::nothrow_t &)  { return ams::Allocate(size); }
void operator delete(void *p)                            { return ams::Deallocate(p, 0); }
void operator delete(void *p, size_t size)               { return ams::Deallocate(p, size); }
void *operator new[](size_t size)                        { return ams::Allocate(size); }
void *operator new[](size_t size, const std::nothrow_t &){ return ams::Allocate(size); }
void operator delete[](void *p)                          { return ams::Deallocate(p, 0); }
void operator delete[](void *p, size_t size)             { return ams::Deallocate(p, size); }
