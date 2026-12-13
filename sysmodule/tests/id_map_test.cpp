// Host test: g++ -std=c++20 -Wall -Wextra -fsanitize=address,undefined id_map_test.cpp && ./a.out
#include "../source/id_map.hpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace ldn_id;
int main() {
    constexpr uint64_t Own = 0x05004C444E490000, A = 0x0100D71004694000, B = 0x0100C2500FC20000;
    const uint8_t a[16] = {1}, b[16] = {2};
    {   // App without a NACP that never named an ID: nothing to translate to.
        IdMap m;
        CHECK(m.ToGame(A) == A && m.ToReal(a, A) == A);
        m.SetGameId(DefaultId); CHECK(m.GetGameId() == 0);
        m.SetGameId(B); CHECK(m.ToGame(A) == B);
    }
    IdMap m;
    m.SetOwnId(Own);
    CHECK(m.ToGame(A) == Own);
    m.Remember(a, A);
    CHECK(m.ToReal(a, Own) == A && m.ToReal(b, Own) == Own);            // join uses the real ID
    CHECK(m.ToReal(b, DefaultId) == Own);                               // -1 is resolved before ldn sees it
    m.Remember(a, B); CHECK(m.ToReal(a, Own) == B);                     // same session updates in place
    m.SetGameId(B);   CHECK(m.ToGame(A) == B);                          // explicit ID is respected
    m.SetGameId(DefaultId); CHECK(m.GetGameId() == Own);
    for (int i = 0; i < IdMap::MaxSeen; i++) { uint8_t s[16] = {9, uint8_t(i)}; m.Remember(s, A); }
    CHECK(m.ToReal(a, Own) == Own);                                     // oldest entry evicted
    { uint8_t s[16] = {9, 23}; CHECK(m.ToReal(s, Own) == A); }

    uint64_t r[3] = {};
    CHECK(!PushRecent(r, 3, 0) && !PushRecent(r, 3, DefaultId));
    CHECK(PushRecent(r, 3, 1) && !PushRecent(r, 3, 1));
    CHECK(PushRecent(r, 3, 2) && PushRecent(r, 3, 3) && r[0] == 3 && r[1] == 2 && r[2] == 1);
    CHECK(PushRecent(r, 3, 2) && r[0] == 2 && r[1] == 3 && r[2] == 1);  // moved, not duplicated
    CHECK(PushRecent(r, 3, 4) && r[0] == 4 && r[1] == 2 && r[2] == 3);  // oldest dropped

    Remove(r, 3, 2); CHECK(r[0] == 4 && r[1] == 3 && r[2] == 0);
    Remove(r, 3, 9); CHECK(r[0] == 4 && r[1] == 3);

    uint64_t w[8] = {Own, Own, Own, Own, Own, Own, Own, Own};           // what hacbrewpack --titleid writes
    CHECK(!AddToWhitelist(w, Own));
    CHECK(AddToWhitelist(w, A) && w[0] == A && w[1] == Own && w[7] == Own);
    uint64_t e[8] = {};
    CHECK(AddToWhitelist(e, A) && e[0] == A && e[1] == 0);
    std::puts("id_map: all tests passed");
}
