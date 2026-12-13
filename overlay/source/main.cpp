// SPDX-License-Identifier: GPL-2.0-only
// Ultrahand overlay for the ldn_id sysmodule.
#define TESLA_INIT_IMPL
#include <tesla.hpp>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
#include "../../shared/ldn_id_ipc.h"

namespace {

    constexpr const char ConfigPath[] = "sdmc:/config/ldn_id/config.ini";
    // Not config.ini: installing an update overwrites that one.
    constexpr const char OverlayPath[] = "sdmc:/config/ldn_id/overlay.ini";

    Service g_service;
    bool g_running = false;
    u64 g_typed = 0; // the ID last typed in, kept in OverlayPath
    std::vector<std::pair<u64, std::string>> g_names;

    // smGetService would wait forever for a service that does not exist, so ask
    // Atmosphère first.
    bool HasService(const char *name) {
        const SmServiceName encoded = smEncodeName(name);
        u8 found = 0;
        return R_SUCCEEDED(tipcDispatchInOut(smGetServiceSessionTipc(), 65100, encoded, found)) && found;
    }

    Result GetStatus(LdnIdStatus *out) { return serviceDispatchOut(&g_service, LdnIdCmd_GetStatus, *out); }

    Result SetEnabled(bool enabled) {
        const u32 in = enabled;
        return serviceDispatchIn(&g_service, LdnIdCmd_SetEnabled, in);
    }

    Result SetHost(u32 mode, u64 id) {
        const struct { u32 mode; u32 pad; u64 id; } in = { mode, 0, id };
        return serviceDispatchIn(&g_service, LdnIdCmd_SetHost, in);
    }

    Result SetProgramAllowed(u64 id, bool allowed) {
        const struct { u32 allowed; u32 pad; u64 id; } in = { allowed, 0, id };
        return serviceDispatchIn(&g_service, LdnIdCmd_SetProgramAllowed, in);
    }

    bool IsProgramAllowed(u64 id) {
        u32 out = 0;
        return R_SUCCEEDED(serviceDispatchInOut(&g_service, LdnIdCmd_IsProgramAllowed, id, out)) && out;
    }

    struct RunningApp {
        u64 pid = 0;
        u64 program_id = 0;
        bool is_hbl = false; // the homebrew menu took over this title
        std::string name;
    };

    // The title's own name, as its NACP has it.
    std::string ReadAppName(u64 pid) {
        static NacpStruct nacp;
        std::string name;
        tsl::hlp::doWithSmSession([&] {
            Service arp;
            if (R_FAILED(smGetService(&arp, "arp:r"))) return;
            u64 instance = 0;
            if (hosversionAtLeast(10, 0, 0) && R_SUCCEEDED(serviceDispatchInOut(&arp, 3, pid, instance)) &&
                R_SUCCEEDED(serviceDispatchIn(&arp, 1, instance,
                    .buffer_attrs = { SfBufferAttr_FixedSize | SfBufferAttr_HipcMapAlias | SfBufferAttr_Out },
                    .buffers = { { &nacp, sizeof(nacp) } })) &&
                nacp.titles_data_format == 0) {
                for (const auto &lang : nacp.lang_data.lang) {
                    name.assign(lang.name, std::find(lang.name, lang.name + sizeof(lang.name), 0));
                    if (!name.empty()) break;
                }
            }
            serviceClose(&arp);
        });
        return name;
    }

    RunningApp GetRunningApp(const RunningApp &last) {
        u64 pid = 0;
        if (R_FAILED(pmdmntGetApplicationProcessId(&pid)) || pid == 0) return {};
        if (pid == last.pid) return last;

        // Atmosphère extension: AtmosphereGetProcessInfo
        struct { u64 program_id; u64 storage; u64 keys; u64 flags; } out = {};
        Handle process = INVALID_HANDLE;
        if (R_FAILED(serviceDispatchInOut(pmdmntGetServiceSession(), 65000, pid, out,
                .out_handle_attrs = { SfOutHandleAttr_HipcCopy }, .out_handles = &process))) return {};
        svcCloseHandle(process);
        return { pid, out.program_id, (out.flags & 1) != 0, ReadAppName(pid) };
    }

    std::string Hex(u64 id) {
        char text[17];
        snprintf(text, sizeof(text), "%016lX", id);
        return text;
    }

    std::string NameOf(u64 id) {
        if (id == 0) return "none yet";
        for (const auto &[known, name] : g_names) if (known == id) return name;
        return Hex(id);
    }

    void LoadNames() {
        g_names.clear();
        const auto ini = ult::getParsedDataFromIniFile(ConfigPath);
        const auto section = ini.find("names");
        if (section == ini.end()) return;
        for (const auto &[key, value] : section->second) {
            const u64 id = strtoull(key.c_str(), nullptr, 16);
            if (id != 0) g_names.emplace_back(id, value.empty() ? Hex(id) : value);
        }
        std::sort(g_names.begin(), g_names.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
    }

    void LoadTyped() { g_typed = strtoull(ult::parseValueFromIniSection(OverlayPath, "typed", "id").c_str(), nullptr, 16); }

    void SaveTyped(u64 id) {
        g_typed = id;
        ult::setIniFileValue(OverlayPath, "typed", "id", Hex(id));
    }

    std::string DescribeLast(const LdnIdStatus &s) {
        if (s.last_op == LdnIdOp_None) return "nothing yet";
        const char *what = s.last_op == LdnIdOp_Scan ? "Scan" : s.last_op == LdnIdOp_Host ? "Host" : s.last_op == LdnIdOp_Join ? "Join" : "Open";
        char text[48];
        if (R_FAILED(s.last_result)) snprintf(text, sizeof(text), "%s: 2%03d-%04d", what, R_MODULE(s.last_result), R_DESCRIPTION(s.last_result));
        else if (s.last_op == LdnIdOp_Scan) snprintf(text, sizeof(text), "Scan: %u found", s.last_count);
        else snprintf(text, sizeof(text), "%s: OK", what);
        return text;
    }

    void OpenMainGui(); // replaces the editor and the main page below it

    // An overlay cannot open the system keyboard, so the 16 digits are set one by one.
    class EditIdGui : public tsl::Gui {
        private:
            static constexpr int HoldFrames = 20, RepeatFrames = 5;
            std::string m_digits;
            size_t m_pos = 0;
            int m_held = 0;
            tsl::elm::ListItem *m_item = nullptr;

            void Show() {
                std::string text;
                for (size_t i = 0; i < m_digits.size(); i++) {
                    if (i != 0 && i % 4 == 0) text += ' ';
                    if (i == m_pos) text += '[';
                    text += m_digits[i];
                    if (i == m_pos) text += ']';
                }
                m_item->setText(text);
            }

            void Change(int by) {
                static constexpr char Digits[] = "0123456789ABCDEF";
                const int now = std::find(Digits, Digits + 16, m_digits[m_pos]) - Digits;
                m_digits[m_pos] = Digits[(now + by + 16) % 16];
            }
        public:
            explicit EditIdGui(u64 id) : m_digits(Hex(id)) { }

            virtual tsl::elm::Element *createUI() override {
                auto *frame = new tsl::elm::OverlayFrame("LDN ID", APP_VERSION);
                auto *list  = new tsl::elm::List();
                list->addItem(new tsl::elm::CategoryHeader("Type an ID (A: use it, B: cancel)"));
                m_item = new tsl::elm::ListItem("");
                list->addItem(m_item);
                list->addItem(new tsl::elm::CategoryHeader("Up/Down: digit, Left/Right: move"));
                frame->setContent(list);
                this->Show();
                return frame;
            }

            virtual bool handleInput(u64 down, u64 held, const HidTouchState &, HidAnalogStickState, HidAnalogStickState) override {
                if (down & KEY_A) {
                    const u64 id = strtoull(m_digits.c_str(), nullptr, 16);
                    // To ldn, all Fs means "the app's own ID".
                    if (id == 0 || id == ~UINT64_C(0) || R_FAILED(SetHost(LdnIdHost_Fixed, id))) {
                        m_item->shakeHighlight(tsl::FocusDirection::Right);
                        return true;
                    }
                    SaveTyped(id);
                    OpenMainGui(); // deletes this page
                    return true;
                }

                const u64 Directions = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;
                u64 keys = down & Directions;
                if (keys != 0 || (held & Directions) == 0) m_held = 0;
                else if (++m_held >= HoldFrames && (m_held - HoldFrames) % RepeatFrames == 0) keys = held & Directions;

                if (keys & KEY_UP)         this->Change(+1);
                else if (keys & KEY_DOWN)  this->Change(-1);
                else if (keys & KEY_LEFT)  m_pos = (m_pos + m_digits.size() - 1) % m_digits.size();
                else if (keys & KEY_RIGHT) m_pos = (m_pos + 1) % m_digits.size();
                if (keys != 0) this->Show();
                return ((down | held) & Directions) != 0; // keep the list from moving its focus
            }
    };

    class MainGui : public tsl::Gui {
        private:
            struct Choice { u32 mode; u64 id; tsl::elm::ListItem *item; };
            std::vector<Choice> m_choices;
            tsl::elm::ListItem *m_app = nullptr, *m_last = nullptr, *m_air = nullptr, *m_game = nullptr, *m_allow = nullptr, *m_opens = nullptr, *m_check = nullptr, *m_learned = nullptr;
            RunningApp m_running;
            u32 m_frames = 0;

            void AddChoice(tsl::elm::List *list, const std::string &text, u32 mode, u64 id) {
                auto *item = new tsl::elm::ListItem(text);
                item->setClickListener([this, mode, id](u64 keys) {
                    if (!(keys & HidNpadButton_A)) return false;
                    SetHost(mode, id);
                    this->Refresh();
                    return true;
                });
                list->addItem(item);
                m_choices.push_back({ mode, id, item });
            }

            static tsl::elm::ListItem *AddInfo(tsl::elm::List *list, const char *text) {
                auto *item = new tsl::elm::ListItem(text);
                list->addItem(item);
                return item;
            }

            void Refresh() {
                LdnIdStatus s;
                if (m_app == nullptr || R_FAILED(GetStatus(&s))) return;
                for (const auto &c : m_choices) {
                    const bool selected = c.mode == s.host_mode && (c.mode != LdnIdHost_Fixed || c.id == s.host_id);
                    c.item->setValue(selected ? "Selected" : "", !selected);
                }
                m_running = GetRunningApp(m_running);
                if (m_running.program_id == 0) {
                    m_game->setText("No game running");
                    m_allow->setValue("no game", true);
                } else {
                    // A value takes its width from the label, so never show a name and an ID.
                    m_game->setText(m_running.name.empty() ? Hex(m_running.program_id) : m_running.name);
                    const bool allowed = m_running.is_hbl || IsProgramAllowed(m_running.program_id);
                    m_allow->setValue(m_running.is_hbl ? "Always" : allowed ? "Yes" : "No", !allowed);
                }
                m_opens->setValue(std::to_string(s.open_count) + "x", true);
                m_app->setValue(NameOf(s.program_id), true);
                m_last->setValue(DescribeLast(s), true);
                m_air->setValue(NameOf(s.air_id), true);
                m_learned->setValue(NameOf(s.seen[0]), true);
                m_check->setValue(!s.check_hooked ? "not hooked" : "hooked, " + std::to_string(s.check_patched) + "/" + std::to_string(s.check_reads), true);
            }
        public:
            virtual tsl::elm::Element *createUI() override {
                auto *frame = new tsl::elm::OverlayFrame("LDN ID", APP_VERSION);
                auto *list  = new tsl::elm::List();

                LdnIdStatus s;
                if (!g_running || R_FAILED(GetStatus(&s))) {
                    list->addItem(new tsl::elm::CategoryHeader("The ldn_id sysmodule is not running"));
                    list->addItem(new tsl::elm::ListItem("Remove ldn_mitm, then reboot"));
                    frame->setContent(list);
                    return frame;
                }

                auto *toggle = new tsl::elm::ToggleListItem("Enabled", s.enabled != 0);
                toggle->setStateChangedListener([](bool state) { SetEnabled(state); });
                list->addItem(toggle);

                // An app that was not allowed never reaches the module's LDN code. It counts
                // when the app opens LDN, so one that already did has to be restarted.
                list->addItem(new tsl::elm::CategoryHeader("Running game (restart it after changes)"));
                m_game  = AddInfo(list, "Game");
                m_allow = AddInfo(list, "Use LDN ID for it");
                m_allow->setClickListener([this](u64 keys) {
                    if (!(keys & HidNpadButton_A) || m_running.program_id == 0 || m_running.is_hbl) return false;
                    SetProgramAllowed(m_running.program_id, !IsProgramAllowed(m_running.program_id));
                    this->Refresh();
                    return true;
                });

                list->addItem(new tsl::elm::CategoryHeader("Host lobbies as"));
                AddChoice(list, "Automatic", LdnIdHost_Automatic, 0);
                AddChoice(list, "App's own ID", LdnIdHost_Original, 0);
                const u64 start = g_typed != 0 ? g_typed : s.host_id != 0 ? s.host_id : UINT64_C(0x0100000000000000);
                AddInfo(list, "Type an ID...")->setClickListener([start](u64 keys) {
                    if (!(keys & HidNpadButton_A)) return false;
                    tsl::changeTo<EditIdGui>(start);
                    return true;
                });
                std::vector<u64> ids;
                const auto add_id = [&](u64 id) {
                    if (id == 0 || std::find(ids.begin(), ids.end(), id) != ids.end()) return;
                    ids.push_back(id);
                    AddChoice(list, NameOf(id), LdnIdHost_Fixed, id);
                };
                add_id(g_typed);
                if (s.host_mode == LdnIdHost_Fixed) add_id(s.host_id);
                for (const u64 id : s.seen) add_id(id);

                list->addItem(new tsl::elm::CategoryHeader("Status"));
                m_opens = AddInfo(list, "Wireless opened");
                m_app   = AddInfo(list, "Last app");
                m_last  = AddInfo(list, "Last action");
                m_air   = AddInfo(list, "Last ID used");
                m_learned = AddInfo(list, "Automatic ID");
                m_check = AddInfo(list, "ID check");

                frame->setContent(list);
                this->Refresh();
                return frame;
            }

            virtual void update() override {
                if (++m_frames % 60 == 0) this->Refresh();
            }
    };

    void OpenMainGui() { tsl::swapTo<MainGui>(SwapDepth(2)); }

    class LdnIdOverlay : public tsl::Overlay {
        public:
            virtual void initServices() override {
                tsl::hlp::doWithSmSession([] {
                    g_running = HasService(LDN_ID_SERVICE) && R_SUCCEEDED(smGetService(&g_service, LDN_ID_SERVICE));
                });
                LoadNames();
                LoadTyped();
            }
            virtual void exitServices() override { if (g_running) serviceClose(&g_service); }
            virtual std::unique_ptr<tsl::Gui> loadInitialGui() override { return initially<MainGui>(); }
    };

}

int main(int argc, char **argv) { return tsl::loop<LdnIdOverlay>(argc, argv); }
