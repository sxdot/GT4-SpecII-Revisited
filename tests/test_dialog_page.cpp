// The app's questions in the game's dialog box (menu/dialog_page.h). The box itself is the disc's: how it looks and answers is checked
// with a disc (docs/PLAYING.md); here, what is asked of it, and that a disc without one is told.

#include "test_framework.h"

#include "base/sha256.h"
#include "gt4r/menu/dialog_page.h"
#include "gt4r/menu/runtime_internal.h"
#include "gt4r/save/host_files.h"

#include <cstring>
#include <string>

using namespace gt4r;
using menu::DialogPage;
using menu::DialogText;

TEST(dialog_page_kinds) {
    DialogText t;
    CHECK(DialogPage::kind(t) == 0);
    t.warning = true;
    CHECK(DialogPage::kind(t) == 2);
    t.no = "Cancel"; // (a question has no warning bar)
    CHECK(DialogPage::kind(t) == 3);
    t.yes_first = true;
    CHECK(DialogPage::kind(t) == 1);
}

TEST(dialog_page_without_the_discs_box) {
    DialogText t;
    t.title = "Title", t.message = "100% of it?", t.no = "No", t.other = "Other";
    DialogPage page(t);
    menu::Runtime rt(DialogPage::reader([](const std::string& path) -> std::optional<Bytes> {
                         if (path.size() < 4 || path.substr(path.size() - 4) != ".gpb") return std::nullopt;
                         Bytes pack(16, 0);
                         std::memcpy(pack.data(), "gpb1", 4);
                         return pack;
                     }),
                     menu::RuntimeConfig{});
    rt.boot();
    page.install(rt);
    rt.start_project(DialogPage::kProject);
    for (int i = 0; i < 30; ++i) rt.update();
    CHECK(!page.answer);
    CHECK(!page.failure.empty());
}

// dialog.adc is dialog.ad's (tools/build-menu-projects.sh after a change).
TEST(dialog_page_script_is_compiled) {
    const std::string folder = std::string(GT4R_SOURCE_DIR) + "/src/gt4r/menu/projects/dialog/";
    const auto source = host::read_text(folder + "dialog.ad"), hash = host::read_text(folder + "dialog.sha256");
    CHECK(source && hash);
    std::string hex;
    for (u8 b : gt3r::sha256(ByteSpan(reinterpret_cast<const u8*>(source->data()), source->size()))) hex += "0123456789abcdef"[b >> 4], hex += "0123456789abcdef"[b & 15];
    CHECK(hash->substr(0, 64) == hex); // (else: tools/build-menu-projects.sh)
}
