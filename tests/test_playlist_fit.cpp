// A saved game's play list on a disc with another number of songs (GameState::PlayList::fit): Spec II v1.10 has 65 racing
// pieces, with its NTSC-J intro and combined music patch 104.

#include "test_framework.h"

#include "gt4r/menu/game.h"

using namespace gt4r;
using PlayList = menu::GameState::PlayList;

namespace {

// `rows` rows, those of `order` on, in that order.
PlayList list_of(u32 rows, const std::vector<u32>& order) {
    PlayList l;
    l.rows = rows;
    for (u32 i = 0; i < rows; ++i) l.row[i].enabled = 0, l.row[i].played = 1;
    for (size_t k = 0; k < order.size(); ++k) {
        PlayList::Row& r = l.row[order[k]];
        r.enabled = 1, r.played = 0, r.order = r.order2 = gt3r::s8(k);
    }
    l.none = order.empty();
    return l;
}

} // namespace

TEST(playlist_fit_more_songs) {
    PlayList l = list_of(65, {15, 64, 3});
    l.position = 2;
    l.fit(104);
    CHECK(l.rows == 104 && l.position == 2 && !l.none);
    CHECK(l.row[15].order == 0 && l.row[64].order == 1 && l.row[3].order == 2);
    for (u32 i = 65; i < 104; ++i) CHECK(!l.row[i].enabled && l.row[i].played && l.row[i].order == -1 && l.row[i].order2 == -1);
}

TEST(playlist_fit_fewer_songs) {
    PlayList l = list_of(104, {90, 15, 70, 64, 3});
    l.position = 4;
    l.fit(65);
    CHECK(l.rows == 65 && l.position == 0 && !l.none);
    CHECK(l.row[15].order == 0 && l.row[64].order == 1 && l.row[3].order == 2 && l.row[3].order2 == 2);
    int enabled = 0;
    for (u32 i = 0; i < 65; ++i) enabled += l.row[i].enabled;
    CHECK(enabled == 3 && !l.row[15].played && l.row[0].played);

    PlayList gone = list_of(104, {90});
    gone.fit(65);
    CHECK(gone.none && gone.rows == 65);
    gone.fit(1000); // (never past the saved game's 128 rows)
    CHECK(gone.rows == 128);
}
