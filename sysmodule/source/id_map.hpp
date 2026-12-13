// SPDX-License-Identifier: GPL-2.0-only
// The ID rewriting rules, free of any Switch dependency so tests/ can run them.
#pragma once
#include <cstdint>
#include <cstring>

namespace ldn_id {

    constexpr uint64_t DefaultId = ~UINT64_C(0); // "-1": use the first NACP entry

    class IdMap {
        public:
            static constexpr int MaxSeen = 24; // ldn returns at most 24 networks per scan
        private:
            struct Seen { uint8_t session[16]; uint64_t real; };
            uint64_t m_own  = 0;
            uint64_t m_game = 0;
            Seen m_seen[MaxSeen] = {};
            int m_next = 0;
        public:
            // The first ID of the app's NACP, 0 if it has no NACP.
            void SetOwnId(uint64_t id) { m_own = m_game = id; }

            uint64_t GetGameId() const { return m_game; }

            // The app named an ID: from now on, that is the one it expects to see.
            void SetGameId(uint64_t id) {
                if (id == DefaultId) id = m_own;
                if (id != 0) m_game = id;
            }

            uint64_t ToGame(uint64_t real) const { return m_game != 0 ? m_game : real; }

            void Remember(const void *session, uint64_t real) {
                for (auto &s : m_seen) {
                    if (s.real != 0 && std::memcmp(s.session, session, sizeof(s.session)) == 0) { s.real = real; return; }
                }
                std::memcpy(m_seen[m_next].session, session, sizeof(m_seen[m_next].session));
                m_seen[m_next].real = real;
                m_next = (m_next + 1) % MaxSeen;
            }

            uint64_t ToReal(const void *session, uint64_t id) const {
                for (const auto &s : m_seen) {
                    if (s.real != 0 && std::memcmp(s.session, session, sizeof(s.session)) == 0) return s.real;
                }
                return id == DefaultId && m_own != 0 ? m_own : id;
            }
    };

    // Moves id to the front of a zero-terminated most-recent-first list.
    // Returns false if it was there already.
    inline bool PushRecent(uint64_t *list, int size, uint64_t id) {
        if (id == 0 || id == DefaultId || list[0] == id) return false;
        int i = 0;
        while (i < size - 1 && list[i] != id && list[i] != 0) i++;
        for (; i > 0; i--) list[i] = list[i - 1];
        list[0] = id;
        return true;
    }

    inline void Remove(uint64_t *list, int size, uint64_t id) {
        int kept = 0;
        for (int i = 0; i < size; i++) if (list[i] != id) list[kept++] = list[i];
        while (kept < size) list[kept++] = 0;
    }

    // Makes id part of an app's whitelist. Slot 0 because that one is always read.
    inline bool AddToWhitelist(uint64_t (&ids)[8], uint64_t id) {
        for (const uint64_t have : ids) if (have == id) return false;
        for (int i = 7; i > 0; i--) ids[i] = ids[i - 1];
        ids[0] = id;
        return true;
    }

}
