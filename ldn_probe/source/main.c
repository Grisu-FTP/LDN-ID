// SPDX-License-Identifier: GPL-2.0-only
// ldn_probe: shows which LocalCommunicationIds (LCIDs) and LDN protocols the
// current host title may use, and hosts/joins a test lobby with a chosen LCID.
// Builds for Switch 1 (libnx) and Switch 2 (libounce) from the same source.

#include <arpa/inet.h>
#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <switch.h>

#ifdef __SWITCH2__
#define PLATFORM_NAME "S2"
#else
#define PLATFORM_NAME "S1"
#endif

#define LOG_PATH  "sdmc:/ldn_probe_" PLATFORM_NAME ".log"
#define IDS_PATH  "sdmc:/config/ldn_probe/ids.txt"
#define SCENE_ID  0x5052 // "PR"
#define COMM_VER  1
#define PORT      7777
#define MAX_IDS   32
#define MAX_NETS  0x18

// tools/nacp_ids.py hardcodes this offset.
_Static_assert(offsetof(NacpStruct, local_communication_id) == 0x30B0, "NACP layout changed");

static const char g_advert[] = "ldn_probe v1";
static const u8 g_passphrase[0x10] = {
    0x6c, 0x64, 0x6e, 0x5f, 0x70, 0x72, 0x6f, 0x62, 0x65, 0x2d, 0x74, 0x65, 0x73, 0x74, 0x2d, 0x31,
};

typedef struct {
    s64 id;
    char name[24];
} IdEntry;

static FILE *g_log;
static IdEntry g_ids[MAX_IDS];
static int g_id_count, g_id_sel;
static LdnNetworkInfo g_nets[MAX_NETS];
static s32 g_net_count, g_net_sel;
static LdnSecurityConfig g_sec;
static LdnUserConfig g_user;
static int g_sock = -1;
static struct sockaddr_in g_bcast;
static u32 g_own_ip, g_tx, g_rx;

static void out(const char *fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    fputs(line, stdout);
    if (g_log) {
        fputs(line, g_log);
        fflush(g_log); // Keep the log usable if the console crashes.
    }
    consoleUpdate(NULL);
}

static void report(const char *what, Result rc) {
    if (R_SUCCEEDED(rc)) out("  %-28s OK\n", what);
    else out("  %-28s FAIL 0x%x (2%03d-%04d)\n", what, rc, R_MODULE(rc), R_DESCRIPTION(rc));
}

static void add_id(s64 id, const char *name) {
    if (g_id_count >= MAX_IDS) return;
    g_ids[g_id_count].id = id;
    snprintf(g_ids[g_id_count].name, sizeof(g_ids[0].name), "%s", name);
    g_id_count++;
}

static void load_host_ids(void) {
    u64 program_id = 0;
    Result rc = svcGetInfo(&program_id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    if (R_FAILED(rc)) {
        report("svcGetInfo(ProgramId)", rc);
        return;
    }
    out("Host title: %016lX, applet type %d\n", program_id, (int)appletGetAppletType());

    NsApplicationControlData *data = calloc(1, sizeof(*data));
    if (!data) return;
    rc = nsInitialize();
    if (R_FAILED(rc)) {
        report("nsInitialize", rc);
        free(data);
        return;
    }
    u64 size = 0;
    rc = nsGetApplicationControlData(NsApplicationControlSource_Storage, program_id, data, sizeof(*data), &size);
    if (R_FAILED(rc) || size < sizeof(data->nacp)) {
        report("read host NACP", rc);
    } else {
        for (int i = 0; i < 8; i++) {
            u64 id = data->nacp.local_communication_id[i];
            if (!id) continue;
            char name[24];
            snprintf(name, sizeof(name), "NACP[%d]", i);
            out("  %s = %016lX\n", name, id);
            add_id((s64)id, name);
        }
    }
    nsExit();
    free(data);
}

// One ID per line: "0100XXXXXXXXXXXX optional name". '#' starts a comment.
static void load_extra_ids(void) {
    FILE *f = fopen(IDS_PATH, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "#\r\n")] = 0;
        char *end = NULL;
        u64 id = strtoull(line, &end, 16);
        if (end == line || !id) continue;
        while (*end == ' ' || *end == '\t') end++;
        add_id((s64)id, *end ? end : "ids.txt");
    }
    fclose(f);
}

// Raw IPC, because ldnInitialize() fails as a whole when NX is refused, and we
// want the result for every protocol value.
static void probe_protocols(void) {
    Service creator = {0}, comm = {0};
    out("Protocols allowed for this host title:\n");
    if (hosversionBefore(20, 0, 0)) {
        out("  firmware is older than 20.0.0: always NX (1)\n");
        return;
    }
    Result rc = smGetService(&creator, "ldn:u");
    if (R_FAILED(rc)) {
        report("open ldn:u", rc);
        return;
    }
    rc = serviceDispatch(&creator, 0, .out_num_objects = 1, .out_objects = &comm);
    serviceClose(&creator);
    if (R_FAILED(rc)) {
        report("CreateUserLocalComm.", rc);
        return;
    }
    const struct { s32 version; u32 pad; u64 reserved; } in = {4, 0, 0};
    rc = serviceDispatchIn(&comm, 402, in, .in_send_pid = true);
    report("InitializeWithVersion", rc);
    if (R_SUCCEEDED(rc)) {
        static const char *names[] = {"SetProtocol(1) Switch 1", "SetProtocol(2) Switch 2", "SetProtocol(3) both?", "SetProtocol(4) unknown"};
        for (u32 p = 1; p <= 4; p++) {
            rc = serviceDispatchIn(&comm, 106, p);
            report(names[p - 1], rc);
        }
        serviceDispatch(&comm, 401);
    }
    serviceClose(&comm);
}

static void sock_close(void) {
    if (g_sock >= 0) close(g_sock);
    g_sock = -1;
}

static void leave(void) {
    LdnState state;
    sock_close();
    if (R_FAILED(ldnGetState(&state))) return;
    if (state == LdnState_AccessPointCreated) ldnDestroyNetwork();
    if (state == LdnState_AccessPointCreated || state == LdnState_AccessPoint) ldnCloseAccessPoint();
    if (state == LdnState_StationConnected) ldnDisconnect();
    if (state == LdnState_StationConnected || state == LdnState_Station) ldnCloseStation();
}

static void sock_open(void) {
    LdnIpv4Address addr = {0};
    LdnSubnetMask mask = {0};
    Result rc = ldnGetIpv4Address(&addr, &mask);
    report("ldnGetIpv4Address", rc);
    if (R_FAILED(rc)) return;

    g_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_sock < 0) {
        out("  socket: %s\n", strerror(errno));
        return;
    }
    int on = 1;
    setsockopt(g_sock, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    struct sockaddr_in local = {.sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(g_sock, (struct sockaddr *)&local, sizeof(local)) < 0) {
        out("  bind: %s\n", strerror(errno));
        sock_close();
        return;
    }
    g_own_ip = htonl(addr.addr);
    g_bcast = local;
    g_bcast.sin_addr.s_addr = htonl(addr.addr | ~mask.mask);
    g_tx = g_rx = 0;
}

static void host(void) {
    leave();
    const IdEntry *e = &g_ids[g_id_sel];
    out("\nHosting as %016lX (%s)\n", (u64)e->id, e->name);

    LdnNetworkConfig cfg = {0};
    cfg.intent_id.local_communication_id = e->id;
    cfg.intent_id.scene_id = SCENE_ID;
    cfg.node_count_max = 8;
    cfg.local_communication_version = COMM_VER;

    Result rc = ldnOpenAccessPoint();
    report("ldnOpenAccessPoint", rc);
    if (R_SUCCEEDED(rc)) {
        rc = ldnCreateNetwork(&g_sec, &g_user, &cfg);
        report("ldnCreateNetwork", rc);
    }
    if (R_SUCCEEDED(rc)) {
        rc = ldnSetAdvertiseData(g_advert, sizeof(g_advert));
        report("ldnSetAdvertiseData", rc);
    }
    LdnNetworkInfo info;
    if (R_SUCCEEDED(rc) && R_SUCCEEDED(ldnGetNetworkInfo(&info)))
        out("  ID on air: %016lX\n", (u64)info.network_id.intent_id.local_communication_id);
    if (R_FAILED(rc)) leave();
    else sock_open();
}

static bool is_probe(const LdnNetworkInfo *n) {
    return n->network_id.intent_id.scene_id == SCENE_ID && n->advertise_data_size == sizeof(g_advert) &&
           memcmp(n->advertise_data, g_advert, sizeof(g_advert)) == 0;
}

static void print_net(int i) {
    const LdnNetworkInfo *n = &g_nets[i];
    char name[sizeof(n->nodes[0].user_name)];
    snprintf(name, sizeof(name), "%s", n->nodes[0].user_name);
    out("  %c%2d: %016lX scene %04X %d/%d %s%s\n", i == g_net_sel ? '>' : ' ', i,
        (u64)n->network_id.intent_id.local_communication_id, n->network_id.intent_id.scene_id, n->node_count,
        n->node_count_max, is_probe(n) ? "[probe] " : "", name);
}

static void scan(void) {
    leave();
    g_net_count = g_net_sel = 0;
    out("\nScanning for every ID...\n");
    Result rc = ldnOpenStation();
    report("ldnOpenStation", rc);
    if (R_FAILED(rc)) return;
    LdnScanFilter filter = {0}; // No flags: no filtering by the OS.
    rc = ldnScan(0, &filter, g_nets, MAX_NETS, &g_net_count);
    report("ldnScan", rc);
    if (R_FAILED(rc)) {
        g_net_count = 0;
        return;
    }
    for (int i = 0; i < g_net_count; i++)
        if (is_probe(&g_nets[i])) {
            g_net_sel = i;
            break;
        }
    for (int i = 0; i < g_net_count; i++) print_net(i);
    if (!g_net_count) out("  nothing found\n");
}

static void join(void) {
    LdnState state;
    if (!g_net_count || R_FAILED(ldnGetState(&state)) || state != LdnState_Station) {
        out("\nScan first (B).\n");
        return;
    }
    const LdnNetworkInfo *n = &g_nets[g_net_sel];
    if (!is_probe(n)) {
        out("\nNot an ldn_probe lobby, refusing to join.\n");
        return;
    }
    out("\nJoining %016lX\n", (u64)n->network_id.intent_id.local_communication_id);
    Result rc = ldnConnect(&g_sec, &g_user, COMM_VER, 0, n);
    report("ldnConnect", rc);
    if (R_SUCCEEDED(rc)) {
        sock_open();
    } else if (R_SUCCEEDED(ldnGetState(&state))) {
        // Decides whether the sysmodule can retry Connect without reopening.
        out("  state after failure: %d (4 = can retry directly)\n", state);
    }
}

static void pump(u64 now, u64 *last) {
    if (g_sock < 0) return;
    char buf[64];
    if (armTicksToNs(now - *last) > 1000000000ULL) {
        *last = now;
        int len = snprintf(buf, sizeof(buf), "%s #%u", PLATFORM_NAME, g_tx);
        if (sendto(g_sock, buf, len + 1, 0, (struct sockaddr *)&g_bcast, sizeof(g_bcast)) > 0) g_tx++;
    }
    struct sockaddr_in src;
    socklen_t srclen = sizeof(src);
    ssize_t r;
    while ((r = recvfrom(g_sock, buf, sizeof(buf) - 1, MSG_DONTWAIT, (struct sockaddr *)&src, &srclen)) > 0) {
        srclen = sizeof(src);
        if (src.sin_addr.s_addr == g_own_ip) continue;
        buf[r] = 0;
        g_rx++;
        if (g_rx <= 3 || g_rx % 10 == 0) out("  received \"%s\" from %s (total %u)\n", buf, inet_ntoa(src.sin_addr), g_rx);
    }
}

static void help(void) {
    out("\nUp/Down ID | Left/Right lobby | A host | B scan | Y join | X leave | + exit\n");
}

int main(int argc, char **argv) {
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    g_log = fopen(LOG_PATH, "w");

    u32 v = hosversionGet();
    out("ldn_probe (%s), firmware %u.%u.%u\n", PLATFORM_NAME, HOSVER_MAJOR(v), HOSVER_MINOR(v), HOSVER_MICRO(v));
    add_id(-1, "automatic");
    load_host_ids();
    load_extra_ids();
    probe_protocols();

    g_sec.security_mode = LdnSecurityMode_Product;
    g_sec.passphrase_size = sizeof(g_passphrase);
    memcpy(g_sec.passphrase, g_passphrase, sizeof(g_passphrase));
    strcpy(g_user.user_name, "probe-" PLATFORM_NAME);

    Result sock_rc = socketInitializeDefault();
    report("socketInitializeDefault", sock_rc);
    Result rc = ldnInitialize(LdnServiceType_User);
    report("ldnInitialize (uses NX)", rc);
    Event event = {0};
    bool have_event = R_SUCCEEDED(rc) && R_SUCCEEDED(ldnGetStateChangeEvent(&event));
    if (R_SUCCEEDED(rc)) help();
    else out("\nLDN is not usable here. Press + to exit.\n");
    out("Log: %s\n", LOG_PATH);

    u64 last = 0;
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus) break;
        if (R_SUCCEEDED(rc)) {
            if (down & (HidNpadButton_Up | HidNpadButton_Down)) {
                g_id_sel = (g_id_sel + ((down & HidNpadButton_Down) ? 1 : g_id_count - 1)) % g_id_count;
                out("ID: %016lX (%s)\n", (u64)g_ids[g_id_sel].id, g_ids[g_id_sel].name);
            }
            if ((down & (HidNpadButton_Left | HidNpadButton_Right)) && g_net_count) {
                g_net_sel = (g_net_sel + ((down & HidNpadButton_Right) ? 1 : g_net_count - 1)) % g_net_count;
                print_net(g_net_sel);
            }
            if (down & HidNpadButton_A) host();
            if (down & HidNpadButton_B) scan();
            if (down & HidNpadButton_Y) join();
            if (down & HidNpadButton_X) {
                leave();
                out("\nLeft.\n");
                help();
            }
            if (have_event && R_SUCCEEDED(eventWait(&event, 0))) {
                LdnState state;
                LdnNetworkInfo info;
                if (R_SUCCEEDED(ldnGetState(&state)) &&
                    (state == LdnState_AccessPointCreated || state == LdnState_StationConnected) &&
                    R_SUCCEEDED(ldnGetNetworkInfo(&info)))
                    out("  lobby now has %d player(s)\n", info.node_count);
                else if (g_sock >= 0) {
                    out("  connection lost\n");
                    sock_close();
                }
            }
            pump(armGetSystemTick(), &last);
        }
        consoleUpdate(NULL);
    }

    if (R_SUCCEEDED(rc)) {
        leave();
        if (have_event) eventClose(&event);
        ldnExit();
    }
    if (R_SUCCEEDED(sock_rc)) socketExit();
    if (g_log) fclose(g_log);
    consoleExit(NULL);
    return 0;
}
